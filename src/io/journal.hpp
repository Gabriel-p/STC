#pragma once

#include "disk.hpp"
#include "worker.hpp"

#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace stc {

// Describes one unsaved buffer. The text is the base snapshot of generation
// `gen` followed by the edits in that generation's log.
struct JournalMeta {
    std::string id;
    fs::path path;
    int untitled = 0;
    bool bom = false;
    std::string charset;
    int eol = 0;
    Stamp disk;  // Disk version the unsaved text started from.
    std::string partial;  // Why its last edits were lost at an earlier start, until you decide on it.
    uint64_t gen = 0;
    uint64_t base_size = 0, base_hash = 0;
};

void record_insert(std::string &out, uint64_t pos, const char *text, uint64_t length);
void record_delete(std::string &out, uint64_t pos, uint64_t length);

// Rebuilds text from a base snapshot and an edit log. Stops at the first
// damaged or incomplete record and reports how many log bytes were valid.
void replay(std::string base, std::string_view log, std::string &text, size_t &valid);
// Whether what replay() left out is more than a last write that a stop cut short.
bool log_damaged(std::string_view log, size_t valid);

// Owns this process's private recovery folder. All disk work runs on one
// ordered worker thread, so checkpoints, appends and removals never reorder.
class Journal {
public:
    explicit Journal(fs::path root);
    ~Journal();
    Journal(const Journal &) = delete;

    bool ok() const { return lock_fd >= 0; }
    const fs::path &dir() const { return own; }
    // Why it is not ok().
    const std::string &problem() const { return problem_; }

    struct Orphan {
        JournalMeta meta;
        bool crashed = false;
    };
    // Moves unsaved buffers left by exited instances into this folder. A stop or
    // a failure on the way leaves every buffer whole, in one folder or both.
    // Buffers it cannot read stay in their folders, listed in kept_folders,
    // and so do those whose files cannot be moved, with stuck_folder.
    // Looks in the recovery folders in `more` too.
    std::vector<Orphan> adopt(const std::vector<fs::path> &more = {});
    // Moves this process's folder, with its unsaved text, below another root.
    bool relocate(fs::path to);
    std::vector<fs::path> kept_folders;
    size_t kept_buffers = 0, stuck_buffers = 0;
    fs::path stuck_folder;
    std::string stuck_reason;

    void checkpoint(JournalMeta meta, std::string text);
    void append(const std::string &id, uint64_t gen, std::string records);
    void remove(const std::string &id);
    struct Recovery {
        std::string error;     // Nothing was loaded, and all the files stay as they were.
        std::string lost;      // Why the last edits are not in the text.
        bool follows = false;  // Its log takes more edits. If not, they need a new
                               // checkpoint, and until then the old files stay.
    };
    // Replays a journal into a loader on the worker and reopens its log.
    void recover(const JournalMeta &meta, Scintilla::ILoader *loader, std::function<void(const Recovery &)> done);
    // Replaces a small file atomically, ordered after earlier journal work.
    void write_file(fs::path path, std::string data);
    // Removes a small file, ordered after earlier journal work.
    void remove_file(fs::path path);
    void mark_closed();
    // Writes that failed since the last call, such as on a full disk.
    struct Failure {
        std::string id, error;
    };
    std::vector<Failure> take_failures();
    // Runs other work in the same order.
    void run(Task work, Task done = {}) { worker.post(std::move(work), std::move(done)); }
    // Runs done on the main thread once earlier journal writes are durable.
    void then(Task done) { worker.post([] {}, std::move(done)); }
    void drain() { worker.drain(); }

    static std::string new_id();

private:
    fs::path root, own;
    std::string problem_;
    int lock_fd = -1;
    struct Log {
        uint64_t gen = 0;
        int fd = -1;
    };
    std::map<std::string, Log> logs;  // Journal thread only.
    Serial worker;  // Declared last: joins before the members above are destroyed.

    void open();
    void close_log(const std::string &id);
    void fail(const std::string &id, int error);
    // Work that writes a buffer; what it throws counts as a failed write.
    void write(const std::string &id, Task work);
    std::mutex failures_mutex;
    std::vector<Failure> failures;
};

bool read_meta(const fs::path &file, JournalMeta &meta);

}  // namespace stc
