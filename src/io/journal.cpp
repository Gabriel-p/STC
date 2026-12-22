#include "journal.hpp"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cinttypes>
#include <cstring>
#include <fcntl.h>
#include <memory>
#include <random>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#include <glib.h>
#include <Scintilla.h>

namespace stc {
namespace {
constexpr std::string_view header = "STCLOG1\n";
// Version of the .meta files. A newer STC that changes the journal raises it,
// and older versions then leave those files alone instead of misreading them.
constexpr int kFormat = 1;

void put64(std::string &out, uint64_t v) {
    for (int i = 0; i < 8; ++i) out += static_cast<char>((v >> (8 * i)) & 0xff);
}

uint64_t get64(const char *p) {
    uint64_t v = 0;
    for (int i = 7; i >= 0; --i) v = (v << 8) | static_cast<unsigned char>(p[i]);
    return v;
}

void seal(std::string &out, size_t start) {
    const auto check = static_cast<uint32_t>(fnv1a(std::string_view(out).substr(start)));
    for (int i = 0; i < 4; ++i) out += static_cast<char>((check >> (8 * i)) & 0xff);
}

uint32_t get32(const char *p) {
    uint32_t v = 0;
    for (int i = 3; i >= 0; --i) v = (v << 8) | static_cast<unsigned char>(p[i]);
    return v;
}

// Gap buffer so that replaying many local edits stays linear.
class Gap {
public:
    explicit Gap(std::string text) : buf(std::move(text)), start(buf.size()), end(buf.size()) {}
    size_t size() const { return buf.size() - (end - start); }
    void insert(size_t pos, const char *text, size_t n) {
        move(pos);
        reserve(n);
        std::memcpy(buf.data() + start, text, n);
        start += n;
    }
    void erase(size_t pos, size_t n) {
        move(pos);
        end += n;
    }
    std::string str() const {
        std::string out;
        out.reserve(size());
        out.append(buf, 0, start);
        out.append(buf, end, std::string::npos);
        return out;
    }

private:
    void move(size_t pos) {
        if (pos < start) {
            const size_t n = start - pos;
            std::memmove(buf.data() + end - n, buf.data() + pos, n);
            start = pos;
            end -= n;
        } else if (pos > start) {
            const size_t n = pos - start;
            std::memmove(buf.data() + start, buf.data() + end, n);
            start += n;
            end += n;
        }
    }
    void reserve(size_t n) {
        if (end - start >= n) return;
        const size_t tail = buf.size() - end;
        buf.resize(buf.size() + std::max(n, buf.size() / 2 + 4096));
        std::memmove(buf.data() + buf.size() - tail, buf.data() + end, tail);
        end = buf.size() - tail;
    }
    std::string buf;
    size_t start, end;
};

bool read_file(const fs::path &path, std::string &out) {
    const int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return false;
    struct stat st;
    if (::fstat(fd, &st)) {
        ::close(fd);
        return false;
    }
    out.resize(st.st_size);
    size_t done = 0;
    while (done < out.size()) {
        const auto count = ::read(fd, out.data() + done, out.size() - done);
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) break;
        done += count;
    }
    ::close(fd);
    out.resize(done);
    return true;
}

bool write_atomic(const fs::path &path, std::string_view data) {
    const fs::path temp = path.string() + ".tmp";
    const int fd = ::open(temp.c_str(), O_CREAT | O_TRUNC | O_WRONLY | O_CLOEXEC, 0600);
    if (fd < 0) return false;
    const bool ok = write_all(fd, data) && ::fdatasync(fd) == 0;
    if (::close(fd) || !ok || ::rename(temp.c_str(), path.c_str())) {
        const int error = errno;
        ::unlink(temp.c_str());
        errno = error;
        return false;
    }
    return true;
}

fs::path file_for(const fs::path &dir, const std::string &id, uint64_t gen, const char *kind) {
    return dir / (id + "." + std::to_string(gen) + kind);
}

fs::path meta_for(const fs::path &dir, const std::string &id) {
    return dir / (id + ".meta");
}

std::string encode(const JournalMeta &m) {
    GKeyFile *key = g_key_file_new();
    g_key_file_set_integer(key, "journal", "format", kFormat);
    g_key_file_set_string(key, "journal", "id", m.id.c_str());
    g_key_file_set_string(key, "journal", "path", m.path.c_str());
    g_key_file_set_integer(key, "journal", "untitled", m.untitled);
    g_key_file_set_boolean(key, "journal", "bom", m.bom);
    g_key_file_set_string(key, "journal", "charset", m.charset.c_str());
    g_key_file_set_integer(key, "journal", "eol", m.eol);
    g_key_file_set_string(key, "journal", "disk", m.disk.encode().c_str());
    g_key_file_set_uint64(key, "journal", "gen", m.gen);
    g_key_file_set_uint64(key, "journal", "base_size", m.base_size);
    g_key_file_set_uint64(key, "journal", "base_hash", m.base_hash);
    gsize length = 0;
    char *data = g_key_file_to_data(key, &length, nullptr);
    std::string text(data, length);
    g_free(data);
    g_key_file_free(key);
    return text;
}

void unlink_prefixed(const fs::path &dir, const std::string &id) {
    std::error_code ec;
    std::vector<fs::path> doomed;
    for (const auto &entry : fs::directory_iterator(dir, ec))
        if (entry.path().filename().string().starts_with(id + "."))
            doomed.push_back(entry.path());
    for (const auto &path : doomed) ::unlink(path.c_str());
}
}  // namespace

bool read_meta(const fs::path &file, JournalMeta &m) {
    GKeyFile *key = g_key_file_new();
    bool ok = g_key_file_load_from_file(key, file.c_str(), G_KEY_FILE_NONE, nullptr);
    if (ok) {
        auto text = [&](const char *name) {
            char *value = g_key_file_get_string(key, "journal", name, nullptr);
            std::string out = value ? value : "";
            g_free(value);
            return out;
        };
        GError *missing = nullptr;
        const int format = g_key_file_get_integer(key, "journal", "format", &missing);
        if (!missing && format > kFormat) ok = false;  // Written by a newer STC.
        g_clear_error(&missing);
        m.id = text("id");
        m.path = text("path");
        m.untitled = g_key_file_get_integer(key, "journal", "untitled", nullptr);
        m.bom = g_key_file_get_boolean(key, "journal", "bom", nullptr);
        m.charset = text("charset");
        m.eol = g_key_file_get_integer(key, "journal", "eol", nullptr);
        m.disk = Stamp::decode(text("disk"));
        m.gen = g_key_file_get_uint64(key, "journal", "gen", nullptr);
        m.base_size = g_key_file_get_uint64(key, "journal", "base_size", nullptr);
        m.base_hash = g_key_file_get_uint64(key, "journal", "base_hash", nullptr);
        ok = ok && !m.id.empty() && m.id.find('/') == std::string::npos && m.gen > 0;
    }
    g_key_file_free(key);
    return ok;
}

void record_insert(std::string &out, uint64_t pos, const char *text, uint64_t length) {
    const size_t start = out.size();
    out += 'I';
    put64(out, pos);
    put64(out, length);
    out.append(text, length);
    seal(out, start);
}

void record_delete(std::string &out, uint64_t pos, uint64_t length) {
    const size_t start = out.size();
    out += 'D';
    put64(out, pos);
    put64(out, length);
    seal(out, start);
}

bool replay(std::string base, std::string_view log, std::string &text, size_t &valid) {
    Gap gap(std::move(base));
    valid = 0;
    if (log.size() >= header.size() && log.starts_with(header)) {
        size_t p = valid = header.size();
        while (p + 17 <= log.size()) {
            const char type = log[p];
            const uint64_t pos = get64(log.data() + p + 1), length = get64(log.data() + p + 9);
            if ((type != 'I' && type != 'D') || length > log.size()) break;
            const size_t body = 17 + (type == 'I' ? length : 0);
            if (p + body + 4 > log.size()) break;
            if (get32(log.data() + p + body) != static_cast<uint32_t>(fnv1a(log.substr(p, body)))) break;
            if (pos > gap.size()) break;
            if (type == 'I') {
                gap.insert(pos, log.data() + p + 17, length);
            } else {
                if (length > gap.size() - pos) break;
                gap.erase(pos, length);
            }
            p += body + 4;
            valid = p;
        }
    }
    text = gap.str();
    return true;
}

std::string Journal::new_id() {
    static std::mt19937_64 rng{std::random_device{}()};
    char text[40];
    std::snprintf(text, sizeof text, "%016" PRIx64 "%08" PRIx64, rng(),
                  static_cast<uint64_t>(g_get_real_time() & 0xffffffffll));
    return text;
}

Journal::Journal(fs::path folder) : root(std::move(folder)) {
    if (g_mkdir_with_parents(root.c_str(), 0700)) return;
    char name[64];
    std::snprintf(name, sizeof name, "%" PRIx64 "-%d", static_cast<uint64_t>(g_get_real_time()),
                  static_cast<int>(::getpid()));
    own = root / name;
    if (::mkdir(own.c_str(), 0700) && errno != EEXIST) return;
    const int fd = ::open((own / "lock").c_str(), O_CREAT | O_RDWR | O_CLOEXEC, 0600);
    if (fd < 0) return;
    if (::flock(fd, LOCK_EX | LOCK_NB)) {
        ::close(fd);
        return;
    }
    lock_fd = fd;
}

Journal::~Journal() {
    worker.drain();
    for (auto &[id, log] : logs)
        if (log.fd >= 0) ::close(log.fd);
    if (lock_fd >= 0) ::close(lock_fd);
}

bool Journal::relocate(fs::path to) {
    if (!ok() || g_mkdir_with_parents(to.c_str(), 0700)) return false;
    worker.drain();  // Only the worker uses the paths; the open files move along.
    const fs::path target = to / own.filename();
    if (::rename(own.c_str(), target.c_str())) return false;
    root = std::move(to);
    own = target;
    return true;
}

std::vector<Journal::Orphan> Journal::adopt(const std::vector<fs::path> &more) {
    std::vector<Orphan> found;
    if (!ok()) return found;
    std::error_code ec;
    std::vector<fs::path> folders;
    auto add = [&](const fs::path &from) {
        for (const auto &entry : fs::directory_iterator(from, ec))
            if (entry.is_directory(ec) && entry.path() != own) folders.push_back(entry.path());
    };
    add(root);
    for (const auto &from : more) add(from);
    for (const auto &folder : folders) {
        const int fd = ::open((folder / "lock").c_str(), O_RDWR | O_CLOEXEC);
        if (fd >= 0 && ::flock(fd, LOCK_EX | LOCK_NB)) {
            ::close(fd);  // Another STC process still owns this folder.
            continue;
        }
        const bool crashed = !fs::exists(folder / "closed", ec);
        std::vector<fs::path> metas;
        for (const auto &entry : fs::directory_iterator(folder, ec))
            if (entry.path().extension() == ".meta") metas.push_back(entry.path());
        // Unsaved text this version cannot read, such as a newer STC's, stays
        // where it is with its data files. Only the rest of the folder goes.
        std::vector<std::string> unread;
        for (const auto &file : metas) {
            JournalMeta m;
            if (!read_meta(file, m)) {
                unread.push_back(file.stem().string() + ".");
                continue;
            }
            const auto base = file_for(folder, m.id, m.gen, ".base");
            const auto log = file_for(folder, m.id, m.gen, ".log");
            if (!fs::exists(base, ec)) continue;
            if (::rename(base.c_str(), file_for(own, m.id, m.gen, ".base").c_str())) continue;
            if (fs::exists(log, ec)) ::rename(log.c_str(), file_for(own, m.id, m.gen, ".log").c_str());
            ::rename(file.c_str(), meta_for(own, m.id).c_str());
            found.push_back({m, crashed});
        }
        if (unread.empty()) {
            fs::remove_all(folder, ec);
        } else {
            std::vector<fs::path> doomed;
            for (const auto &entry : fs::directory_iterator(folder, ec)) {
                const std::string name = entry.path().filename().string();
                if (name == "lock" || name == "closed") continue;
                if (std::none_of(unread.begin(), unread.end(), [&](const std::string &id) { return name.starts_with(id); }))
                    doomed.push_back(entry.path());
            }
            for (const auto &path : doomed) fs::remove_all(path, ec);
            kept_folders.push_back(folder);
            kept_buffers += unread.size();
        }
        if (fd >= 0) ::close(fd);
    }
    return found;
}

void Journal::fail(const std::string &id, int error) {
    std::lock_guard lock(failures_mutex);
    failures.push_back({id, std::strerror(error ? error : EIO)});
}

std::vector<Journal::Failure> Journal::take_failures() {
    std::lock_guard lock(failures_mutex);
    return std::exchange(failures, {});
}

void Journal::close_log(const std::string &id) {
    auto it = logs.find(id);
    if (it == logs.end()) return;
    if (it->second.fd >= 0) ::close(it->second.fd);
    logs.erase(it);
}

void Journal::checkpoint(JournalMeta meta, std::string text) {
    if (!ok()) return;
    worker.post([this, meta = std::move(meta), text = std::move(text)]() mutable {
        meta.base_size = text.size();
        meta.base_hash = fnv1a(text);
        if (!write_atomic(file_for(own, meta.id, meta.gen, ".base"), text)) {
            fail(meta.id, errno);
            return;
        }
        const auto log = file_for(own, meta.id, meta.gen, ".log");
        const int fd = ::open(log.c_str(), O_CREAT | O_TRUNC | O_WRONLY | O_APPEND | O_CLOEXEC, 0600);
        if (fd < 0 || !write_all(fd, header) || !write_atomic(meta_for(own, meta.id), encode(meta))) {
            fail(meta.id, errno);
            if (fd >= 0) ::close(fd);
            return;
        }
        close_log(meta.id);
        // Remove every other generation, including any adopted but never loaded.
        std::error_code ec;
        std::vector<fs::path> doomed;
        for (const auto &entry : fs::directory_iterator(own, ec)) {
            const auto name = entry.path().filename().string();
            if (name.starts_with(meta.id + ".") && name != meta.id + ".meta"
                && !name.starts_with(meta.id + "." + std::to_string(meta.gen) + "."))
                doomed.push_back(entry.path());
        }
        for (const auto &path : doomed) ::unlink(path.c_str());
        logs[meta.id] = {meta.gen, fd, 0};
    });
}

void Journal::append(const std::string &id, uint64_t gen, std::string records) {
    if (!ok()) return;
    worker.post([this, id, gen, records = std::move(records)] {
        auto it = logs.find(id);
        if (it == logs.end() || it->second.gen != gen || it->second.fd < 0) return;
        if (!write_all(it->second.fd, records) || ::fdatasync(it->second.fd)) {
            fail(id, errno);
            close_log(id);  // Later appends would leave a gap; the next checkpoint starts over.
        }
    });
}

void Journal::remove(const std::string &id) {
    if (!ok()) return;
    worker.post([this, id] {
        close_log(id);
        ::unlink(meta_for(own, id).c_str());
        unlink_prefixed(own, id);
    });
}

void Journal::recover(const JournalMeta &meta, Scintilla::ILoader *loader,
                      std::function<void(std::string error)> done) {
    auto error = std::make_shared<std::string>();
    worker.post([this, meta, loader, error] {
        std::string base, log, text;
        if (!read_file(file_for(own, meta.id, meta.gen, ".base"), base)) {
            *error = "The recovery data is missing.";
            return;
        }
        if (base.size() != meta.base_size || fnv1a(base) != meta.base_hash) {
            *error = "The recovery data is damaged.";
            return;
        }
        const auto path = file_for(own, meta.id, meta.gen, ".log");
        read_file(path, log);
        if (log.size() >= header.size() && !log.starts_with(header)) {
            // Another journal format: leave the files for the STC that wrote them.
            *error = "The recovery data was written by a different STC version and is kept in " + own.string() + ".";
            return;
        }
        size_t valid = 0;
        replay(std::move(base), log, text, valid);
        close_log(meta.id);
        const int fd = ::open(path.c_str(), O_CREAT | O_WRONLY | O_APPEND | O_CLOEXEC, 0600);
        if (fd >= 0) {
            // Drop a torn tail so that later appends stay readable.
            if (valid < header.size()) {
                if (::ftruncate(fd, 0) == 0) write_all(fd, header);
            } else if (valid < log.size()) {
                if (::ftruncate(fd, valid)) {}
            }
            logs[meta.id] = {meta.gen, fd, 0};
        }
        if (!text.empty() && loader->AddData(text.data(), text.size()) != SC_STATUS_OK)
            *error = "The editor could not allocate the recovered text.";
    }, [error, done = std::move(done)] { done(*error); });
}

void Journal::write_file(fs::path path, std::string data) {
    if (!ok()) return;
    worker.post([path = std::move(path), data = std::move(data)] { write_atomic(path, data); });
}

void Journal::remove_file(fs::path path) {
    if (!ok()) return;
    worker.post([path = std::move(path)] { ::unlink(path.c_str()); });
}

void Journal::mark_closed() {
    if (!ok()) return;
    worker.post([this] {
        std::error_code ec;
        bool any = false;
        for (const auto &entry : fs::directory_iterator(own, ec))
            any = any || entry.path().extension() == ".meta";
        if (any) write_atomic(own / "closed", "");
        else fs::remove_all(own, ec);
    });
}

}  // namespace stc
