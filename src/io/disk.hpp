#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <sys/stat.h>
#include <ILoader.h>

namespace stc {
namespace fs = std::filesystem;

// Identity of an on-disk version. Two stamps match when the inode, size and
// modification time agree. That does not prove that it is the same file: a new
// one can have all three of a deleted one. holds() looks at the bytes too.
struct Stamp {
    bool exists = false;
    uint64_t dev = 0, ino = 0, size = 0;
    int64_t mtime_ns = 0;
    uint64_t content = 0;  // content_hash of its bytes, or 0 if they were not read.
    int64_t ctime_ns = 0;  // Of its last change of any kind, or 0 if that is not known.

    static Stamp of(const fs::path &path);
    static Stamp of(const struct stat &st);
    bool same(const Stamp &other) const;     // Without the change time, which a new mode or name moves too.
    bool exactly(const Stamp &other) const;  // With it.
    std::string encode() const;
    static Stamp decode(std::string_view text);
};

// Two names of one file, by links or mounts. Hard links are files of their own,
// as saving parts them. A number that a deleted file had says nothing.
bool same_file(const fs::path &a, const fs::path &b);

// Whether that file is this version, with the same bytes.
bool holds(const fs::path &path, const Stamp &version);
// Whether that file, whose stamp is `now`, still is this version. A program can
// write a file and put its time back, but not the change time. If that is another
// one the bytes tell, so this can take a while.
bool unchanged(const fs::path &path, const Stamp &now, const Stamp &version);
// Whether nobody can tell, as the file may not be read any more. Its new mode
// would explain the change time, and hides a new text just as well.
bool unverified(const fs::path &path, const Stamp &now, const Stamp &version);

uint64_t content_hash(std::string_view data);  // Fast, and never 0.
uint64_t fnv1a(std::string_view data, uint64_t hash = 1469598103934665603ull);
bool write_all(int fd, std::string_view data);

// A descriptor that is closed on every way out, exceptions included.
struct Descriptor {
    explicit Descriptor(int number) : fd(number) {}
    ~Descriptor();
    Descriptor(const Descriptor &) = delete;
    operator int() const { return fd; }

private:
    int fd;
};
std::string describe_errno(int error);

struct Indentation {
    int tabs = -1;  // -1 unknown, 0 spaces, 1 tabs
    int width = 0;  // 0 means use the configured width
};
Indentation detect_indentation(std::string_view text);

// Above this size a file opens without highlighting or wrapping.
// Whether there is room for that many bytes more, as far as the system tells.
bool memory_for(uint64_t bytes);

constexpr uint64_t reduced_bytes = 10u << 20;

// Reads a file into a detached Scintilla loader on a worker thread, as UTF-8.
// Ownership of the loader passes to the caller via take().
struct LoadJob {
    fs::path file;
    Scintilla::ILoader *loader = nullptr;
    bool bom = false, reduced = false, preview = false;
    std::string charset;  // Empty for UTF-8 (encoding.hpp).
    int eol = 0;
    Indentation indent;
    Stamp stamp;
    std::string error;

    LoadJob() = default;
    LoadJob(const LoadJob &) = delete;
    ~LoadJob();
    void run();
    void *take();

private:
    void load();
};

// Atomically replaces a file: sibling temporary file, flush, external-change
// check, rename and directory flush. The original is untouched on failure.
struct SaveJob {
    enum Status {
        Ok, Conflict, Exists, HardLinked, Failed,
        Unread,   // Whether it changed is not known, as it may not be read.
        Partial,  // Given by whoever has the text: it lacks the last edits.
    };
    fs::path target;
    std::string bytes;    // UTF-8, with any byte order mark.
    std::string charset;  // What to write them as; cleared when it lacks a character.
    Stamp expected;
    bool overwrite = false, break_links = false;
    Status status = Failed;
    // Called just before a file goes that is not the version seen.
    Stamp seen;
    std::function<void()> changed;
    Stamp result;
    fs::path written;
    std::string error, warning;
    void run();  // Again after a question, with the same bytes.

private:
    void write();
    bool converted = false;
};

// Records the process umask. Call once on the main thread before saving.
void init_umask();

}  // namespace stc
