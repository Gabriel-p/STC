#pragma once

#include "io/disk.hpp"

#include <string>
#include <string_view>
#include <vector>

// Copies of files as they were at each save, compressed, in STC's state folder.
// Each file has a folder of its own there, named by a hash of its path. Every
// function may run on any thread, and two STC windows may write at once.
namespace stc::history {

struct Limits {
    int days = 30;                      // Older versions go.
    size_t versions = 200;              // Of one file.
    uint64_t file_bytes = 10u << 20;    // Larger files are not kept.
    uint64_t total_bytes = 500u << 20;  // Of all of them, compressed.
};

struct Version {
    int64_t when_ms = 0;  // Since 1970.
    uint64_t size = 0;    // Of the text.
    uint64_t hash = 0;    // Its fnv1a.
    fs::path file;
    int64_t kept_ms = 0;  // When the copy was made, which its age counts from.
};

// Text equal to the newest version is not kept again. False with the reason in
// errno if it cannot be kept.
bool add(const fs::path &root, const fs::path &path, std::string_view bytes, int64_t when_ms, const Limits &limits = {});
// What is on the disk before a save, unless it is the newest version: the text
// from before the first save, or what another program wrote since the last one.
// False with errno if there is such a text and it cannot be read or kept. No old
// version goes for it, as the save may not come about: the next add() sees to that.
bool keep_present(const fs::path &root, const fs::path &path);
bool any(const fs::path &root, const fs::path &path);
std::vector<Version> list(const fs::path &root, const fs::path &path);  // The newest first.
bool read(const Version &version, std::string &out);
void forget(const fs::path &root, const fs::path &path);
// A file or a folder has another name now.
void moved(const fs::path &root, const fs::path &from, const fs::path &to);
// Removes what is over the limits, also of files that no longer exist.
void prune(const fs::path &root, int64_t now_ms, const Limits &limits = {});

}  // namespace stc::history
