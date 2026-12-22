#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

namespace stc {

// One hash per line, without its end, so CRLF and LF files compare as equal.
// The text after the last line end is a line too, as in the editor.
std::vector<uint64_t> line_hashes(std::string_view text);

// Lines [old_at, old_at + old_count) were replaced by [new_at, new_at + new_count).
struct Hunk {
    size_t old_at = 0, old_count = 0, new_at = 0, new_count = 0;
    bool operator==(const Hunk &) const = default;
};

// What changed between two texts, first to last. The work is bounded: parts
// that differ almost everywhere come out as one hunk.
std::vector<Hunk> diff_lines(const std::vector<uint64_t> &before, const std::vector<uint64_t> &after);

}  // namespace stc
