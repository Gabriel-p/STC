#pragma once

#include "project/ignore.hpp"

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace stc {
namespace fs = std::filesystem;

// A batch of indexed files. Paths are relative to the project root.
struct FileChunk {
    std::string text;              // Paths, each followed by a NUL.
    std::vector<uint32_t> start;   // Offset of each path in text.
    std::vector<uint16_t> name;    // Offset of the file name within its path.
    std::vector<uint64_t> mask;    // Characters present, for quick rejection.
    // For a folder added to the project: the paths start with that folder's
    // name and count from here. Empty for the project's own folder.
    std::string base;

    size_t size() const { return start.size(); }
    std::string_view path(size_t i) const {
        const uint32_t end = i + 1 < start.size() ? start[i + 1] - 1 : static_cast<uint32_t>(text.size() - 1);
        return {text.data() + start[i], end - start[i]};
    }
    void add(std::string_view rel);
};

uint64_t char_mask(std::string_view text);

// The file a chunk's path names, for a project in `root`.
inline fs::path chunk_file(const fs::path &root, const FileChunk &c, std::string_view path) {
    return (c.base.empty() ? root : fs::path(c.base)) / path;
}

// An immutable view of the index. Scans publish new snapshots in batches;
// readers keep whichever snapshot they started with.
struct Snapshot {
    fs::path root;
    std::vector<std::shared_ptr<const FileChunk>> chunks;
    size_t files = 0;
    bool complete = false;   // The scan finished; chunks hold one sorted chunk.
    bool truncated = false;  // The file limit was reached.
    bool starved = false;    // There was no memory for all of it.
    uint64_t version = 0;
    double seconds = 0;      // Scan duration, once complete.
};
using SnapshotPtr = std::shared_ptr<const Snapshot>;

// Scans a project folder on background threads. Directory symlinks are
// followed once: a directory already visited (same device and inode) is
// skipped, which also breaks symlink loops.
class ProjectIndex {
public:
    using Listener = std::function<void(const SnapshotPtr &)>;  // Main loop.
    // delay_us slows each folder read, for tests of work during indexing.
    ProjectIndex(fs::path root, ProjectFilter filter, Listener listener, size_t limit = 2000000, int delay_us = 0);
    ~ProjectIndex();
    ProjectIndex(const ProjectIndex &) = delete;

    SnapshotPtr snapshot() const;
    // Starts a new scan unless one is running. The previous snapshot stays
    // current until the new scan completes.
    void rescan();
    bool scanning() const;
    const fs::path &root() const { return root_; }
    int64_t finished_us() const;  // Monotonic time of the last completed scan.

    struct Shared;

private:
    fs::path root_;
    std::shared_ptr<Shared> shared;
};

}  // namespace stc
