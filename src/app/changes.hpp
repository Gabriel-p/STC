#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace stc {

// The version of a file that its changes are marked against: that in git's
// index, or the file on disk when git does not know it.
struct ChangeBase {
    bool found = false, git = false;
    std::string text;  // As UTF-8.
    std::vector<uint64_t> lines;
};
ChangeBase read_change_base(const std::filesystem::path &path);  // Any thread.

}  // namespace stc
