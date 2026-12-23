#pragma once

// What the highlighters of Markdown and reStructuredText share: a line with
// the styles written to it, and the code inside their blocks.
#include "highlight.hpp"

#include <algorithm>
#include <string_view>

namespace stc::markup {

constexpr bool letter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
constexpr bool digit(char c) { return c >= '0' && c <= '9'; }
constexpr bool word(char c) { return letter(c) || digit(c) || c == '_' || (c & 0x80); }
constexpr bool blank(char c) { return c == ' ' || c == '\t' || c == '\r'; }
constexpr bool punctuation(char c) { return c > ' ' && c < 127 && !letter(c) && !digit(c); }

struct Line {
    std::string_view text;  // Without its end.
    char *style;
    char at(size_t i) const { return i < text.size() ? text[i] : '\0'; }
    size_t size() const { return text.size(); }
    void ink(size_t from, size_t to, int value) const {
        for (size_t i = from; i < std::min(to, text.size()); ++i) style[i] = static_cast<char>(value);
    }
    size_t skip(size_t i) const {
        while (i < size() && blank(text[i])) ++i;
        return i;
    }
    size_t run(size_t i) const {  // One past the last character like i's.
        size_t j = i;
        while (j < size() && text[j] == text[i]) ++j;
        return j;
    }
};

inline std::string_view line_end_cut(std::string_view s) {
    while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) s.remove_suffix(1);
    return s;
}

// Code in a block: its kind, by the name beside the block, and whether a line
// starts inside """ (1) or ''' (2).
enum class Code : unsigned { none, python, hash, slash, percent };
Code code_of(std::string_view name);
void code_line(const Line &l, Code code, unsigned &triple);

}  // namespace stc::markup
