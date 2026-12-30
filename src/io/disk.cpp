#include "disk.hpp"
#include "encoding.hpp"

#include <algorithm>
#include <cerrno>
#include <cinttypes>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <dirent.h>
#include <fstream>
#include <utility>
#include <fcntl.h>
#include <new>
#include <sys/file.h>
#include <random>
#include <sys/stat.h>
#include <unistd.h>
#include <glib.h>
#include <Scintilla.h>

namespace stc {
namespace {
constexpr size_t MiB = 1024 * 1024;
constexpr std::string_view signature = "\xef\xbb\xbf";
// Scintilla counts lines in 32 bits unless told otherwise, and so do searches.
constexpr off_t kMostBytes = off_t(2047) * MiB;
mode_t creation_mask = 022;
constexpr size_t kSuffix = 12;  // Letters of a temporary name's random end.

// Removes temporary files left by saves that were killed before the rename.
// A live save holds an exclusive lock on its temporary file, and the lock
// disappears with the process, so a lockable file is abandoned. The age check
// covers the moment between creating the file and locking it.
// Only the names that suffix() makes: another program may use the same prefix.
void remove_abandoned(const fs::path &dir, const std::string &prefix) {
    DIR *d = ::opendir(dir.c_str());
    if (!d) return;
    const time_t cutoff = ::time(nullptr) - 2;
    while (const dirent *e = ::readdir(d)) {
        const std::string_view name = e->d_name;
        if (!name.starts_with(prefix) || name.size() != prefix.size() + kSuffix ||
            name.find_first_not_of("0123456789abcdef", prefix.size()) != name.npos)
            continue;
        const fs::path file = dir / e->d_name;
        const int fd = ::open(file.c_str(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK);
        if (fd < 0) continue;
        struct stat st;
        if (::fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_uid == ::geteuid()
            && st.st_mtime < cutoff && ::flock(fd, LOCK_EX | LOCK_NB) == 0)
            ::unlink(file.c_str());
        ::close(fd);
    }
    ::closedir(d);
}

std::string suffix() {
    static thread_local std::mt19937_64 rng{std::random_device{}()};
    char text[24];
    std::snprintf(text, sizeof text, "%012" PRIx64, static_cast<uint64_t>(rng() & 0xffffffffffffull));
    return text;
}

// The start of the names of a file's temporary ones: its own name, or a part of
// it and a hash when the whole would be too long for the file system.
std::string temporary_prefix(const fs::path &dir, const std::string &name) {
    static constexpr std::string_view mark = ".stc-";
    const long most = ::pathconf(dir.c_str(), _PC_NAME_MAX);
    const size_t room = static_cast<size_t>(most > 0 ? most : 255), more = 1 + mark.size() + kSuffix;
    if (name.size() + more <= room) return "." + name + std::string(mark);
    char hash[20];
    std::snprintf(hash, sizeof hash, "~%016" PRIx64, fnv1a(name));
    size_t keep = room > more + 17 ? std::min(name.size(), room - more - 17) : 0;
    while (keep && keep < name.size() && (name[keep] & 0xc0) == 0x80) --keep;
    return "." + name.substr(0, keep) + hash + std::string(mark);
}

// Bytes the system can still give without swapping, or 0 when unknown.
uint64_t available_memory() {
    std::ifstream in("/proc/meminfo");
    std::string line;
    unsigned long long kib = 0;
    while (std::getline(in, line))
        if (std::sscanf(line.c_str(), "MemAvailable: %llu", &kib) == 1) return kib * 1024;
    return 0;
}

bool oversized_line(std::string_view text) {
    while (!text.empty()) {
        const auto end = text.find_first_of("\r\n");
        if (std::min(end, text.size()) > 256 * 1024) return true;
        if (end == text.npos) break;
        text.remove_prefix(end + 1);
    }
    return false;
}

std::string preview_text(std::string_view text) {
    std::string result;
    while (!text.empty()) {
        const auto end = text.find_first_of("\r\n");
        const auto length = std::min(end, text.size());
        size_t keep = std::min<size_t>(length, 4096);
        while (keep < length && (text[keep] & 0xc0) == 0x80) --keep;
        result.append(text.substr(0, keep));
        if (keep < length) result.append("  … [line clipped]");
        if (end == text.npos) break;
        result += text[end];
        text.remove_prefix(end + 1);
    }
    return result;
}
}  // namespace

bool memory_for(uint64_t bytes) {
    if (const uint64_t have = available_memory(); have && have < bytes) return false;
    void *room = std::malloc(bytes);  // The limit may also be of this process.
    if (!room) return false;
    // Else a compiler may leave both out.
    asm volatile("" : : "r"(room) : "memory");
    std::free(room);
    return true;
}

void init_umask() {
    creation_mask = ::umask(0);
    ::umask(creation_mask);
}

std::string describe_errno(int error) {
    switch (error) {
    case ENOSPC: return "the disk is full";
    case EDQUOT: return "the disk quota is exceeded";
    case EACCES:
    case EPERM: return "permission denied";
    case EROFS: return "the file system is read-only";
    case ENOENT: return "the folder no longer exists";
    default: return std::strerror(error);
    }
}

Descriptor::~Descriptor() {
    if (fd < 0) return;
    const int kept = errno;
    ::close(fd);
    errno = kept;
}

bool write_all(int fd, std::string_view data) {
    while (!data.empty()) {
        const auto count = ::write(fd, data.data(), data.size());
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) {
            if (count == 0) errno = EIO;
            return false;
        }
        data.remove_prefix(count);
    }
    return true;
}

uint64_t fnv1a(std::string_view data, uint64_t hash) {
    for (unsigned char c : data) {
        hash ^= c;
        hash *= 1099511628211ull;
    }
    return hash;
}

uint64_t content_hash(std::string_view data) {
    uint64_t hash = 0x9e3779b97f4a7c15ull ^ data.size();
    const auto mix = [&](uint64_t word) {
        hash = (hash ^ word) * 0xff51afd7ed558ccdull;
        hash ^= hash >> 32;
    };
    uint64_t word = 0;
    for (; data.size() >= sizeof word; data.remove_prefix(sizeof word)) {
        std::memcpy(&word, data.data(), sizeof word);
        mix(word);
    }
    word = 0;
    std::memcpy(&word, data.data(), data.size());
    mix(word);
    return hash ? hash : 1;
}

Stamp Stamp::of(const struct stat &st) {
    Stamp s;
    s.exists = true;
    s.dev = st.st_dev;
    s.ino = st.st_ino;
    s.size = st.st_size;
    s.mtime_ns = int64_t(st.st_mtim.tv_sec) * 1000000000 + st.st_mtim.tv_nsec;
    s.ctime_ns = int64_t(st.st_ctim.tv_sec) * 1000000000 + st.st_ctim.tv_nsec;
    return s;
}

Stamp Stamp::of(const fs::path &path) {
    struct stat st;
    if (::stat(path.c_str(), &st)) return {};
    return Stamp::of(st);
}

bool same_file(const fs::path &a, const fs::path &b) {
    if (a == b) return true;
    struct stat x, y;
    if (::stat(a.c_str(), &x) || ::stat(b.c_str(), &y) || x.st_dev != y.st_dev || x.st_ino != y.st_ino) return false;
    if (x.st_nlink == 1) return true;
    std::error_code ec;
    const fs::path real = fs::canonical(a, ec);
    return !ec && real == fs::canonical(b, ec) && !ec;
}

namespace {
enum class Held { no, yes, unread };

Held look(const fs::path &path, const Stamp &version) {
    if (!version.exists || !version.content) return Held::no;
    try {
        const Descriptor fd(::open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NONBLOCK));
        if (fd < 0 && (errno == EACCES || errno == EPERM)) return Held::unread;
        struct stat st;
        if (fd < 0 || ::fstat(fd, &st) || !S_ISREG(st.st_mode) || !Stamp::of(st).same(version)) return Held::no;
        std::string data(static_cast<size_t>(st.st_size), '\0');
        size_t done = 0;
        while (done < data.size()) {
            const auto count = ::read(fd, data.data() + done, data.size() - done);
            if (count < 0 && errno == EINTR) continue;
            if (count <= 0) return Held::no;
            done += count;
        }
        return content_hash(data) == version.content ? Held::yes : Held::no;
    } catch (const std::bad_alloc &) {
        return Held::no;
    }
}
}  // namespace

bool holds(const fs::path &path, const Stamp &version) { return look(path, version) == Held::yes; }

bool unchanged(const fs::path &path, const Stamp &now, const Stamp &version) {
    return now.exactly(version) || (now.same(version) && (!version.content || look(path, version) == Held::yes));
}

bool unverified(const fs::path &path, const Stamp &now, const Stamp &version) {
    return now.same(version) && !now.exactly(version) && version.content && look(path, version) == Held::unread;
}

bool Stamp::exactly(const Stamp &o) const { return same(o) && (!exists || ctime_ns == o.ctime_ns); }

bool Stamp::same(const Stamp &o) const {
    if (exists != o.exists) return false;
    return !exists || (dev == o.dev && ino == o.ino && size == o.size && mtime_ns == o.mtime_ns);
}

std::string Stamp::encode() const {
    if (!exists) return "none";
    char text[160];
    std::snprintf(text, sizeof text, "%" PRIu64 ":%" PRIu64 ":%" PRIu64 ":%" PRId64 ":%" PRIu64 ":%" PRId64,
                  dev, ino, size, mtime_ns, content, ctime_ns);
    return text;
}

Stamp Stamp::decode(std::string_view text) {
    Stamp s;
    std::string copy(text);
    if (std::sscanf(copy.c_str(), "%" SCNu64 ":%" SCNu64 ":%" SCNu64 ":%" SCNd64 ":%" SCNu64 ":%" SCNd64,
                    &s.dev, &s.ino, &s.size, &s.mtime_ns, &s.content, &s.ctime_ns) >= 4)  // The last two came with 0.9.11 and 0.9.13.
        s.exists = true;
    return s;
}

Indentation detect_indentation(std::string_view text) {
    Indentation result;
    size_t tabs = 0, spaces = 0, lines = 0;
    int histogram[9] = {};
    int previous = -1;
    while (!text.empty() && lines < 4000) {
        const auto end = text.find('\n');
        const auto line = text.substr(0, end);
        ++lines;
        if (line.find_first_not_of(" \t\r") != line.npos) {
            if (line[0] == '\t') {
                ++tabs;
                previous = -1;
            } else {
                const int width = static_cast<int>(line.find_first_not_of(' '));
                if (width > 0) ++spaces;
                if (previous >= 0) {
                    const int delta = std::abs(width - previous);
                    if (delta >= 2 && delta <= 8) ++histogram[delta];
                }
                previous = width;
            }
        }
        if (end == text.npos) break;
        text.remove_prefix(end + 1);
    }
    if (tabs >= 2 && tabs > spaces) {
        result.tabs = 1;
    } else if (spaces >= 2) {
        result.tabs = 0;
        int best = 0;
        for (int d = 2; d <= 8; ++d)
            if (histogram[d] > histogram[best]) best = d;
        result.width = best;
    }
    return result;
}

LoadJob::~LoadJob() {
    if (loader) loader->Release();
}

void *LoadJob::take() {
    void *doc = loader->ConvertToDocument();
    loader = nullptr;  // The loader's reference now belongs to the document.
    return doc;
}

void LoadJob::run() {
    // Without this a file there is no memory for would open as an empty one.
    try {
        load();
    } catch (const std::bad_alloc &) {
        error = "There is not enough memory to open it.";
    } catch (const std::exception &e) {
        error = std::string("It could not be read: ") + e.what() + ".";
    }
}

void LoadJob::load() {
    // Opening a named pipe would else wait until something writes to it.
    const Descriptor fd(::open(file.c_str(), O_RDONLY | O_CLOEXEC | O_NONBLOCK));
    if (fd < 0) {
        error = errno == ENOENT ? "File not found." : "Cannot read this file: " + describe_errno(errno) + ".";
        return;
    }
    struct stat before;
    if (::fstat(fd, &before) || !S_ISREG(before.st_mode)) {
        error = "Select a readable, regular file.";
        return;
    }
    if (before.st_size > kMostBytes) {
        error = "STC opens files up to 2 GiB.";
        return;
    }
    // The file's bytes and the document exist side by side while it loads.
    if (before.st_size > static_cast<off_t>(128 * MiB)) {
        const uint64_t need = static_cast<uint64_t>(before.st_size) * 5 / 2, have = available_memory();
        if (have && have < need) {
            error = "Opening it needs about " + std::to_string(need / MiB) + " MiB of memory, and " +
                std::to_string(have / MiB) + " MiB are free.";
            return;
        }
    }
    std::string data(static_cast<size_t>(before.st_size) + 1, '\0');
    size_t done = 0;
    while (done < data.size()) {
        const auto count = ::read(fd, data.data() + done, data.size() - done);
        if (count < 0 && errno == EINTR) continue;
        if (count < 0) {
            error = "Read failed: " + describe_errno(errno) + ".";
            return;
        }
        if (count == 0) break;
        done += count;
    }
    struct stat after;
    const bool changed = ::fstat(fd, &after) || done != static_cast<size_t>(before.st_size)
        || after.st_size != before.st_size || after.st_mtim.tv_sec != before.st_mtim.tv_sec
        || after.st_mtim.tv_nsec != before.st_mtim.tv_nsec;
    if (changed) {
        error = "The file changed while loading. Try again.";
        return;
    }
    data.resize(done);
    stamp = Stamp::of(after);
    stamp.ctime_ns = Stamp::of(before).ctime_ns;  // If it changed meanwhile, the bytes are looked at again.
    stamp.content = content_hash(data);
    auto found = to_utf8(data);
    if (!found) {
        error = "This is a binary file, not text.";
        return;
    }
    charset = std::move(*found);
    std::string_view text(data);
    bom = text.starts_with(signature);
    if (bom) text.remove_prefix(signature.size());
    const auto first = text.find_first_of("\r\n");
    eol = SC_EOL_LF;
    if (first != text.npos && text[first] == '\r')
        eol = text.substr(first, 2) == "\r\n" ? SC_EOL_CRLF : SC_EOL_CR;
    preview = oversized_line(text);
    reduced = preview || std::max<uint64_t>(stamp.size, data.size()) > reduced_bytes;
    if (preview) {
        data = preview_text(text);
        text = data;
    } else {
        indent = detect_indentation(text.substr(0, std::min<size_t>(text.size(), 512 * 1024)));
    }
    if (!text.empty() && loader->AddData(text.data(), text.size()) != SC_STATUS_OK)
        error = "The editor could not allocate this document.";
}

void SaveJob::run() {
    try {
        write();
    } catch (const std::exception &e) {
        if (status != Ok) {  // Else the file was replaced already.
            status = Failed;
            error = dynamic_cast<const std::bad_alloc *>(&e) ? "There is not enough memory to save it." : std::string(e.what()) + ".";
        }
    }
}

// Gives the file a name that nothing has yet. False with errno, EEXIST when something has it.
static bool rename_new(const fs::path &from, const fs::path &to) {
    if (!::renameat2(AT_FDCWD, from.c_str(), AT_FDCWD, to.c_str(), RENAME_NOREPLACE)) return true;
    if (errno != EINVAL && errno != ENOSYS && errno != EOPNOTSUPP) return false;
    // Not every file system can. A second name does the same, where there are any.
    if (!::link(from.c_str(), to.c_str())) {
        ::unlink(from.c_str());
        return true;
    }
    if (errno == EEXIST) return false;
    struct stat st;
    if (!::lstat(to.c_str(), &st)) {
        errno = EEXIST;
        return false;
    }
    return !::rename(from.c_str(), to.c_str());
}

void SaveJob::write() {
    if (!std::exchange(converted, true) && !from_utf8(bytes, charset)) charset.clear();
    fs::path real = target;
    struct stat st;
    if (::lstat(target.c_str(), &st) == 0 && S_ISLNK(st.st_mode)) {
        char *resolved = ::realpath(target.c_str(), nullptr);
        if (!resolved) {
            error = "The symbolic link points to a missing location.";
            return;
        }
        real = resolved;
        std::free(resolved);
    }
    const bool exists = ::stat(real.c_str(), &st) == 0;
    if (!exists && errno != ENOENT) {
        error = "Cannot inspect the file: " + describe_errno(errno) + ".";
        return;
    }
    if (exists && !S_ISREG(st.st_mode)) {
        error = "Only regular files can be saved.";
        return;
    }
    const Stamp now = exists ? Stamp::of(st) : Stamp{};
    result = now;
    if (!overwrite && now.exists) {
        if (!expected.exists) {
            status = Exists;
            return;
        }
        if (!unchanged(real, now, expected)) {
            status = unverified(real, now, expected) ? Unread : Conflict;
            return;
        }
    }
    if (exists && st.st_nlink > 1 && !break_links) {
        status = HardLinked;
        return;
    }
    const fs::path dir = real.has_parent_path() ? real.parent_path() : fs::path(".");
    fs::path temp;
    int fd = -1;
    const std::string prefix = temporary_prefix(dir, real.filename().string());
    remove_abandoned(dir, prefix);
    for (int attempt = 0; attempt < 8 && fd < 0; ++attempt) {
        temp = dir / (prefix + suffix());
        fd = ::open(temp.c_str(), O_CREAT | O_EXCL | O_WRONLY | O_CLOEXEC, 0600);
        if (fd < 0 && errno != EEXIST) break;
    }
    if (fd >= 0) ::flock(fd, LOCK_EX | LOCK_NB);
    if (fd < 0) {
        error = "Cannot create a temporary file in the folder: " + describe_errno(errno)
            + ". The original is unchanged. Try Save As.";
        return;
    }
    auto abandon = [&](const std::string &why) {
        const int saved = errno;
        ::close(fd);
        ::unlink(temp.c_str());
        error = why + describe_errno(saved) + ". The original is unchanged.";
    };
    if (!write_all(fd, bytes)) return abandon("Write failed: ");
    const mode_t mode = exists ? (st.st_mode & 07777) : (0666 & ~creation_mask);
    if (::fchmod(fd, mode)) warning = "Permissions could not be preserved.";
    if (exists && (st.st_uid != ::geteuid() || st.st_gid != ::getegid())
        && ::fchown(fd, st.st_uid, st.st_gid))
        warning = "The owner or group could not be preserved.";
    if (::fsync(fd)) return abandon("Could not flush the file: ");
    if (::close(fd)) {
        const int saved = errno;
        ::unlink(temp.c_str());
        error = "Could not close the file: " + describe_errno(saved) + ". The original is unchanged.";
        return;
    }
    // Looked at again, as writing can take long.
    Stamp then = now;
    then.content = expected.content;
    const Stamp last = Stamp::of(real);
    if (exists && !overwrite && !unchanged(real, last, then)) {
        ::unlink(temp.c_str());
        status = unverified(real, last, then) ? Unread : Conflict;
        return;
    }
    if (changed && last.exists && !last.exactly(seen)) changed();
    if (exists || overwrite ? ::rename(temp.c_str(), real.c_str()) != 0 : !rename_new(temp, real)) {
        const int saved = errno;
        ::unlink(temp.c_str());
        if (saved == EEXIST && !exists && !overwrite) {  // Made by another program meanwhile.
            result = Stamp::of(real);
            status = expected.exists ? Conflict : Exists;
            return;
        }
        error = "Could not replace the file: " + describe_errno(saved) + ". The original is unchanged.";
        return;
    }
    status = Ok;
    result = Stamp::of(real);
    result.content = content_hash(bytes);
    const int dfd = ::open(dir.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (dfd >= 0) {
        ::fsync(dfd);
        ::close(dfd);
    }
    written = real;
}

}  // namespace stc
