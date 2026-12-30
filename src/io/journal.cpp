#include "journal.hpp"

#include <algorithm>
#include <cerrno>
#include <cinttypes>
#include <cstring>
#include <fcntl.h>
#include <memory>
#include <new>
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

// All of a file, or false with errno.
bool read_file(const fs::path &path, std::string &out) {
    const Descriptor fd(::open(path.c_str(), O_RDONLY | O_CLOEXEC));
    struct stat st;
    if (fd < 0 || ::fstat(fd, &st)) return false;
    out.resize(st.st_size);
    size_t done = 0;
    while (done < out.size()) {
        const auto count = ::read(fd, out.data() + done, out.size() - done);
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) {
            if (count == 0) errno = EIO;
            return false;
        }
        done += count;
    }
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
    if (!m.partial.empty()) g_key_file_set_string(key, "journal", "partial", m.partial.c_str());
    gsize length = 0;
    char *data = g_key_file_to_data(key, &length, nullptr);
    std::string text(data, length);
    g_free(data);
    g_key_file_free(key);
    return text;
}

// Gives a file a second name in another folder, or copies it where the file
// system has no hard links. False with errno, and then nothing is left there.
bool place(const fs::path &from, const fs::path &to) {
    if (!::link(from.c_str(), to.c_str())) return true;
    if (errno != EPERM && errno != EOPNOTSUPP && errno != ENOSYS && errno != EXDEV && errno != EMLINK) return false;
    try {
        std::string data;
        return read_file(from, data) && write_atomic(to, data);
    } catch (const std::bad_alloc &) {
        errno = ENOMEM;
        return false;
    }
}

// The size of the sound record at p, or 0.
size_t record_at(std::string_view log, size_t p) {
    if (p > log.size() || log.size() - p < 21 || (log[p] != 'I' && log[p] != 'D')) return 0;
    const uint64_t length = log[p] == 'I' ? get64(log.data() + p + 9) : 0;
    if (length > log.size() - p - 21) return 0;
    return get32(log.data() + p + 17 + length) == static_cast<uint32_t>(fnv1a(log.substr(p, 17 + length))) ? 21 + length : 0;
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
        m.partial = text("partial");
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

void replay(std::string base, std::string_view log, std::string &text, size_t &valid) {
    Gap gap(std::move(base));
    valid = 0;
    if (log.size() >= header.size() && log.starts_with(header)) {
        size_t p = valid = header.size();
        while (p + 17 <= log.size()) {
            const char type = log[p];
            const uint64_t pos = get64(log.data() + p + 1), length = get64(log.data() + p + 9);
            const size_t size = record_at(log, p);
            if (!size || pos > gap.size()) break;
            if (type == 'I') {
                gap.insert(pos, log.data() + p + 17, length);
            } else {
                if (length > gap.size() - pos) break;
                gap.erase(pos, length);
            }
            p += size;
            valid = p;
        }
    }
    text = gap.str();
}

bool log_damaged(std::string_view log, size_t valid) {
    if (valid >= log.size()) return false;
    const std::string_view rest = log.substr(valid);
    // A stop leaves the start of a record, or room the disk never filled.
    if (rest.find_first_not_of('\0') == rest.npos) return false;
    if (rest.size() >= 21) {
        const uint64_t length = rest[0] == 'I' ? get64(rest.data() + 9) : 0;
        if ((rest[0] != 'I' && rest[0] != 'D') || length <= rest.size() - 21) return true;
    }
    for (size_t p = valid + 1; p < log.size(); ++p)
        if (record_at(log, p)) return true;  // Later edits are there, but not where to put them.
    return false;
}

std::string Journal::new_id() {
    static std::mt19937_64 rng{std::random_device{}()};
    char text[40];
    std::snprintf(text, sizeof text, "%016" PRIx64 "%08" PRIx64, rng(),
                  static_cast<uint64_t>(g_get_real_time() & 0xffffffffll));
    return text;
}

Journal::Journal(fs::path folder) : root(std::move(folder)) {
    if (g_mkdir_with_parents(root.c_str(), 0700)) problem_ = describe_errno(errno);
    else open();
}

void Journal::open() {
    char name[64];
    std::snprintf(name, sizeof name, "%" PRIx64 "-%d", static_cast<uint64_t>(g_get_real_time()),
                  static_cast<int>(::getpid()));
    own = root / name;
    if (::mkdir(own.c_str(), 0700) && errno != EEXIST) {
        problem_ = describe_errno(errno);
        return;
    }
    const int fd = ::open((own / "lock").c_str(), O_CREAT | O_RDWR | O_CLOEXEC, 0600);
    if (fd < 0 || ::flock(fd, LOCK_EX | LOCK_NB)) {
        problem_ = describe_errno(errno);
        if (fd >= 0) ::close(fd);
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
        const auto lock = folder / "lock";
        int number = ::open(lock.c_str(), O_RDWR | O_CLOEXEC);
        if (number < 0 && errno != ENOENT) number = ::open(lock.c_str(), O_RDONLY | O_CLOEXEC);
        const bool free = number < 0 ? errno == ENOENT : !::flock(number, LOCK_EX | LOCK_NB);
        const int error = errno;
        const Descriptor held(number);
        if (!free) {
            if (number >= 0 && error == EWOULDBLOCK) continue;  // Another STC process still owns this folder.
            // Who owns it cannot be told, so it stays as it is.
            size_t there = 0;
            for (const auto &entry : fs::directory_iterator(folder, ec)) there += entry.path().extension() == ".meta";
            if (!there) continue;
            stuck_buffers += there;
            stuck_folder = folder;
            stuck_reason = describe_errno(error);
            continue;
        }
        const bool crashed = !fs::exists(folder / "closed", ec);
        std::vector<fs::path> metas;
        fs::directory_iterator entries(folder, ec);
        if (ec) {  // Not an empty folder: it may hold text, one buffer at least.
            ++stuck_buffers;
            stuck_folder = folder;
            stuck_reason = describe_errno(ec.value());
            continue;
        }
        for (const auto &entry : entries)
            if (entry.path().extension() == ".meta") metas.push_back(entry.path());
        // Unsaved text this version cannot read, such as a newer STC's, stays
        // where it is with its data files, and so does what cannot be moved, as
        // on a full disk. Only the rest of the folder goes.
        std::vector<std::string> unread;
        size_t stuck = 0;
        for (const auto &file : metas) {
            JournalMeta m;
            if (!read_meta(file, m)) {
                unread.push_back(file.stem().string() + ".");
                continue;
            }
            const auto base = file_for(folder, m.id, m.gen, ".base");
            const auto log = file_for(folder, m.id, m.gen, ".log");
            struct stat st;
            if (::stat(base.c_str(), &st) && errno == ENOENT) continue;  // Nothing to recover.
            // All of its files, or none.
            std::vector<std::pair<fs::path, fs::path>> moves{{base, file_for(own, m.id, m.gen, ".base")}};
            if (!(::stat(log.c_str(), &st) && errno == ENOENT)) moves.emplace_back(log, file_for(own, m.id, m.gen, ".log"));
            moves.emplace_back(file, meta_for(own, m.id));
            // Both folders have it if a stop came between the two steps below.
            const auto twin = std::find_if(found.begin(), found.end(), [&](const Orphan &o) { return o.meta.id == m.id; });
            if (twin != found.end()) {
                if (twin->meta.gen >= m.gen) continue;
                unlink_prefixed(own, m.id);
                found.erase(twin);
            }
            // First everything gets its place in the new folder, the description
            // last. The old one then goes first: without it the rest is not offered.
            size_t made = 0;
            while (made < moves.size() && place(moves[made].first, moves[made].second)) ++made;
            if (made < moves.size() || ::unlink(file.c_str())) {
                stuck_reason = describe_errno(errno);
                while (made-- > 0) ::unlink(moves[made].second.c_str());
                unread.push_back(m.id + ".");
                ++stuck;
                continue;
            }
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
            if (stuck) stuck_folder = folder;
            stuck_buffers += stuck;
            if (unread.size() > stuck) kept_folders.push_back(folder);
            kept_buffers += unread.size() - stuck;
        }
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

void Journal::write(const std::string &id, Task work) {
    worker.post([this, id, work = std::move(work)] {
        try {
            work();
        } catch (const std::bad_alloc &) {
            fail(id, ENOMEM);
        } catch (...) {
            fail(id, EIO);
        }
    });
}

void Journal::close_log(const std::string &id) {
    auto it = logs.find(id);
    if (it == logs.end()) return;
    if (it->second.fd >= 0) ::close(it->second.fd);
    logs.erase(it);
}

void Journal::checkpoint(JournalMeta meta, std::string text) {
    if (!ok()) return;
    const std::string id = meta.id;
    write(id, [this, meta = std::move(meta), text = std::move(text)]() mutable {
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
        logs[meta.id] = {meta.gen, fd};
        // The whole text is safe again, whatever failed before.
        std::lock_guard lock(failures_mutex);
        std::erase_if(failures, [&](const Failure &f) { return f.id == meta.id; });
    });
}

void Journal::append(const std::string &id, uint64_t gen, std::string records) {
    if (!ok()) return;
    write(id, [this, id, gen, records = std::move(records)] {
        auto it = logs.find(id);
        // Without its log these edits would be lost; the failure asks for a checkpoint.
        if (it == logs.end() || it->second.gen != gen || it->second.fd < 0) return fail(id, EIO);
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
                      std::function<void(const Recovery &)> done) {
    auto result = std::make_shared<Recovery>();
    result->error = "There is not enough memory for the recovered text. It is kept in " + own.string() + ".";
    worker.post([this, meta, loader, result] {
        std::string *error = &result->error;
        std::string base, log, text;
        if (!read_file(file_for(own, meta.id, meta.gen, ".base"), base)) {
            *error = errno == ENOENT ? "The recovery data is missing."
                                     : "The recovery data cannot be read (" + describe_errno(errno) + "). It is kept in " + own.string() + ".";
            return;
        }
        if (base.size() != meta.base_size || fnv1a(base) != meta.base_hash) {
            *error = "The recovery data is damaged.";
            return;
        }
        const auto path = file_for(own, meta.id, meta.gen, ".log");
        if (!read_file(path, log)) {
            if (errno != ENOENT) {
                // Without its last edits it would look like all there was.
                *error = "The last edits cannot be read (" + describe_errno(errno) + "). All of it is kept in " + own.string() + ".";
                return;
            }
            result->lost = "the file with them is gone";
        }
        if (log.size() >= header.size() && !log.starts_with(header)) {
            // Another journal format: leave the files for the STC that wrote them.
            *error = "The recovery data was written by a different STC version and is kept in " + own.string() + ".";
            return;
        }
        size_t valid = 0;
        replay(std::move(base), log, text, valid);
        if (log_damaged(log, valid)) {
            result->lost = "the file with them is damaged";
            const fs::path folder = own.parent_path().parent_path() / "damaged";
            const fs::path copy = folder / (meta.id + "." + std::to_string(meta.gen) + ".log");
            if (!g_mkdir_with_parents(folder.c_str(), 0700) && write_atomic(copy, log)) result->lost += " and kept as " + copy.string();
        }
        close_log(meta.id);
        const int fd = ::open(path.c_str(), O_CREAT | O_WRONLY | O_APPEND | O_CLOEXEC, 0600);
        if (fd >= 0) {
            // Drop a torn tail so that later appends stay readable.
            bool sound = true;
            if (valid < header.size()) sound = ::ftruncate(fd, 0) == 0 && write_all(fd, header);
            else if (valid < log.size()) sound = ::ftruncate(fd, valid) == 0;
            if (sound) logs[meta.id] = {meta.gen, fd};
            else ::close(fd);
            result->follows = sound;
        }
        if (!text.empty() && loader->AddData(text.data(), text.size()) != SC_STATUS_OK)
            *error = "The editor could not allocate the recovered text.";
        else
            error->clear();  // What it said until here holds if something was thrown.
    }, [result, done = std::move(done)] { done(*result); });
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
