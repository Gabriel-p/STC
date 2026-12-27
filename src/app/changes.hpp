#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace stc {

// The version of a file that its changes are marked against: that in git's
// index, or when git does not know it the file as it was opened.
struct ChangeBase {
    bool found = false, git = false, opened = false;
    std::string text;  // As UTF-8.
    std::vector<uint64_t> lines;
};
// Both on any thread. opened: the text before the first save since the file was
// opened, or null while that is what is on the disk.
ChangeBase read_change_base(const std::filesystem::path &path, const std::shared_ptr<const std::string> &opened);
std::shared_ptr<const std::string> read_opened(const std::filesystem::path &path);  // Null when it cannot be compared.

}  // namespace stc
