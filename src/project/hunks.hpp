#pragma once

#include "project/linediff.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace stc {

// The lines of a text, without their ends, as line_hashes counts them.
std::vector<std::string_view> text_lines(std::string_view text);

// Puts the lines of `before` back in place of those that a hunk has in `after`:
// the bytes to replace there and what comes instead, with that line end.
struct Splice {
    size_t from = 0, length = 0;
    std::string text;
};
Splice undo_hunk(std::string_view before, std::string_view after, const Hunk &hunk, std::string_view eol);

}  // namespace stc
