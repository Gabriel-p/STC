#include "project/hunks.hpp"

#include <algorithm>

namespace stc {

std::vector<std::string_view> text_lines(std::string_view text) {
    std::vector<std::string_view> out;
    for (size_t from = 0;;) {
        const size_t end = std::min(text.find('\n', from), text.size());
        std::string_view row = text.substr(from, end - from);
        if (!row.empty() && row.back() == '\r') row.remove_suffix(1);
        out.push_back(row);
        if (end == text.size()) return out;
        from = end + 1;
    }
}

Splice undo_hunk(std::string_view before, std::string_view after, const Hunk &h, std::string_view eol) {
    const auto old = text_lines(before), now = text_lines(after);
    const auto start = [&](size_t line) { return static_cast<size_t>(now[line].data() - after.data()); };
    const auto end = [&](size_t line) { return start(line) + now[line].size(); };
    Splice s;
    const bool to_end = h.new_at + h.new_count >= now.size();
    for (size_t i = 0; i < h.old_count && h.old_at + i < old.size(); ++i) {
        s.text += old[h.old_at + i];
        if (!to_end || i + 1 < h.old_count) s.text += eol;
    }
    if (!to_end) {
        s.from = start(h.new_at);
        s.length = start(h.new_at + h.new_count) - s.from;
        return s;
    }
    // The last line has no end: what separates it from the one above goes or comes too.
    s.from = h.new_count && h.new_at < now.size() ? start(h.new_at) : after.size();
    if (!h.new_count && h.old_count && !now.empty()) s.text = std::string(eol) + s.text;
    if (h.new_count && !h.old_count && h.new_at > 0) s.from = end(h.new_at - 1);
    s.length = after.size() - s.from;
    return s;
}

}  // namespace stc
