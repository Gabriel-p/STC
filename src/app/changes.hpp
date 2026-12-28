#pragma once

#include "io/packed.hpp"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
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
// Both on any thread. opened: the text as it was opened, or null while the text
// in the editor and on the disk is still that.
ChangeBase read_change_base(const std::filesystem::path &path, const std::shared_ptr<const Packed> &opened);
std::optional<std::string> read_opened(const std::filesystem::path &path);  // Nothing when it cannot be compared.

}  // namespace stc
