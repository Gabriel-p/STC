// Markdown, told apart as the MarkdownEditing package for Sublime Text does:
// headings, emphasis, code, links, lists, quotes, tables, front matter and the
// code inside fences. Lines are styled one at a time from the state the line
// above left, so an edit restyles only what it can change.
#include "markup.hpp"

#include <algorithm>
#include <string_view>

namespace stc {
using namespace markup;
namespace {
enum class Block : unsigned { text, fence, front, comment };

struct State {
    Block block = Block::text;
    bool tilde = false;       // The fence is made of ~.
    unsigned fence = 0;       // How long it is.
    Code code = Code::none;   // What is inside it.
    unsigned triple = 0;      // Inside """ (1) or ''' (2).
    bool empty = false;       // The line above is blank, or there is none.
    bool indented = false;    // It is code by its indentation.
    bool list = false;        // A list goes on.
    bool prose = false;       // It is a paragraph, which === or --- would make a heading.

    static State unpack(uint32_t v) {
        State s;
        s.block = static_cast<Block>(v & 3);
        s.tilde = v >> 2 & 1;
        s.fence = v >> 3 & 63;
        s.code = static_cast<Code>(v >> 9 & 7);
        s.triple = v >> 12 & 3;
        s.empty = v >> 14 & 1;
        s.indented = v >> 15 & 1;
        s.list = v >> 16 & 1;
        s.prose = v >> 17 & 1;
        return s;
    }
    uint32_t pack() const {
        return static_cast<unsigned>(block) | unsigned(tilde) << 2 | std::min(fence, 63u) << 3 | static_cast<unsigned>(code) << 9 |
               triple << 12 | unsigned(empty) << 14 | unsigned(indented) << 15 | unsigned(list) << 16 | unsigned(prose) << 17;
    }
};

// Whether the text is only `c`s, spaces aside, and at least `least` of them.
bool only(std::string_view s, char c, size_t least) {
    size_t n = 0;
    for (char ch : s) {
        if (ch == c) ++n;
        else if (!blank(ch)) return false;
    }
    return n >= least;
}

bool underline(std::string_view next) {
    size_t i = 0;
    while (i < next.size() && next[i] == ' ') ++i;
    if (i > 3 || i >= next.size()) return false;
    const char c = next[i];
    if (c != '=' && c != '-') return false;
    size_t j = i;
    while (j < next.size() && next[j] == c) ++j;
    while (j < next.size() && blank(next[j])) ++j;
    return j == next.size();
}

bool table_rule(std::string_view s) {
    bool dash = false, pipe = false;
    for (char c : s) {
        if (c == '-') dash = true;
        else if (c == '|') pipe = true;
        else if (c != ':' && !blank(c)) return false;
    }
    return dash && pipe;
}

int bolder(int base, bool strong, bool emphasis) {
    if (base == md_heading) return base;
    if (base == md_quote || base == md_quote_strong) return strong ? md_quote_strong : base;
    return strong && emphasis ? md_strong_emphasis : strong ? md_strong : emphasis ? md_emphasis : base;
}

// Text with emphasis, code, links and the like, between two places of a line.
// `base` is the style of its plain words.
void inline_text(const Line &l, size_t from, size_t to, int base, int depth = 0) {
    l.ink(from, to, base);
    if (depth > 8) return;
    auto close = [&](size_t i, std::string_view mark) -> size_t {  // Where a span that `mark` opens at i ends, or npos.
        const size_t start = i + mark.size();
        if (start >= to || blank(l.text[start])) return std::string_view::npos;
        for (size_t j = start + 1; j + mark.size() <= to; ++j) {
            if (l.text[j - 1] == '\\') continue;
            if (l.text[j] == '`') {  // Code hides marks.
                const size_t ticks = l.run(j) - j;
                const size_t end = l.text.find(std::string(ticks, '`'), j + ticks);
                if (end != std::string_view::npos && end < to) j = end + ticks - 1;
                else j += ticks - 1;
                continue;
            }
            if (l.text.substr(j, mark.size()) != mark || blank(l.text[j - 1])) continue;
            // A single mark is not half of a double one.
            if (mark.size() < 3 && l.at(j + mark.size()) == mark[0] && l.text[j - 1] != mark[0]) {
                j = l.run(j) - 1;
                continue;
            }
            if (mark[0] == '_' && j + mark.size() < l.size() && word(l.text[j + mark.size()])) continue;
            return j;
        }
        return std::string_view::npos;
    };
    size_t i = from;
    while (i < to) {
        const char c = l.text[i];
        if (c == '\\' && i + 1 < to && punctuation(l.text[i + 1])) {
            l.ink(i, i + 2, md_escape);
            i += 2;
            continue;
        }
        if (c == '`') {
            const size_t ticks = std::min(l.run(i), to) - i;
            size_t end = i + ticks;
            while (end < to) {
                if (l.text[end] != '`') {
                    ++end;
                    continue;
                }
                const size_t n = l.run(end) - end;
                if (n == ticks) break;
                end += n;
            }
            if (end < to) {
                l.ink(i, end + ticks, md_code);
                l.ink(i, i + ticks, md_code_mark);
                l.ink(end, end + ticks, md_code_mark);
                i = end + ticks;
            } else {
                i += ticks;
            }
            continue;
        }
        if (c == '*' || c == '_') {
            const size_t run = std::min(l.run(i), to) - i;
            const bool inside = c == '_' && i > 0 && word(l.text[i - 1]);  // snake_case is no emphasis.
            size_t end = std::string_view::npos, n = std::min<size_t>(run, 3);
            if (!inside)
                for (; n && end == std::string_view::npos; --n)
                    if ((end = close(i, l.text.substr(i, n))) != std::string_view::npos) break;
            if (end != std::string_view::npos) {
                const bool strong = n >= 2 || base == md_strong || base == md_strong_emphasis;
                const bool emphasis = n != 2 || base == md_emphasis || base == md_strong_emphasis;
                inline_text(l, i + n, end, bolder(base, strong, emphasis), depth + 1);
                l.ink(i, i + n, md_mark);
                l.ink(end, end + n, md_mark);
                i = end + n;
            } else {
                i += run;
            }
            continue;
        }
        if (c == '~' && l.at(i + 1) == '~') {
            const size_t end = close(i, "~~");
            if (end != std::string_view::npos) {
                l.ink(i, end + 2, md_strike);
                i = end + 2;
                continue;
            }
            i += 2;
            continue;
        }
        if (c == '[' || (c == '!' && l.at(i + 1) == '[')) {
            const size_t open = c == '!' ? i + 1 : i;
            size_t end = open + 1;
            for (int level = 1; end < to; ++end) {
                if (l.text[end] == '\\') ++end;
                else if (l.text[end] == '[') ++level;
                else if (l.text[end] == ']' && !--level) break;
            }
            if (end < to) {
                const char after = l.at(end + 1);
                const char shut = after == '(' ? ')' : after == '[' ? ']' : '\0';
                size_t last = std::string_view::npos;
                if (shut) {
                    int level = 0;
                    for (size_t j = end + 1; j < to; ++j) {
                        if (l.text[j] == '\\') ++j;
                        else if (l.text[j] == after) ++level;
                        else if (l.text[j] == shut && !--level) {
                            last = j;
                            break;
                        }
                    }
                }
                if (last != std::string_view::npos) {
                    inline_text(l, open + 1, end, base == md_heading ? base : md_link, depth + 1);
                    l.ink(i, open + 1, md_mark);
                    l.ink(end, end + 2, md_mark);
                    size_t title = l.text.find_first_of("\"'", end + 2);
                    title = title == std::string_view::npos || title > last || !blank(l.text[title - 1]) ? last : title;
                    l.ink(end + 2, title, md_url);
                    l.ink(title, last, md_code_string_plain);
                    l.ink(last, last + 1, md_mark);
                    i = last + 1;
                    continue;
                }
                if (l.at(open + 1) == '^') {  // A footnote.
                    l.ink(i, end + 1, md_mark);
                    l.ink(open + 2, end, md_url);
                    i = end + 1;
                    continue;
                }
            }
            ++i;
            continue;
        }
        if (c == '<') {
            const size_t end = l.text.find('>', i);
            const char next = l.at(i + 1);
            if (end != std::string_view::npos && end < to && (letter(next) || next == '/' || next == '!')) {
                const std::string_view in = l.text.substr(i + 1, end - i - 1);
                if (in.find("://") != std::string_view::npos || (in.find('@') != std::string_view::npos && in.find(' ') == std::string_view::npos)) {
                    l.ink(i, end + 1, md_mark);
                    l.ink(i + 1, end, md_plain_link);
                } else if (in.starts_with("!--")) {
                    l.ink(i, end + 1, md_comment);
                } else {
                    l.ink(i, end + 1, md_tag);
                    size_t quote = i;
                    while ((quote = l.text.find('"', quote)) != std::string_view::npos && quote < end) {
                        const size_t shut = std::min(l.text.find('"', quote + 1), end);
                        l.ink(quote, shut + (shut < end), md_entity);
                        quote = shut + 1;
                    }
                }
                i = end + 1;
                continue;
            }
            ++i;
            continue;
        }
        if (c == '&') {
            size_t end = i + 1;
            while (end < to && (letter(l.text[end]) || digit(l.text[end]) || l.text[end] == '#')) ++end;
            if (end < to && l.text[end] == ';' && end > i + 1) {
                l.ink(i, end + 1, md_entity);
                i = end + 1;
                continue;
            }
            ++i;
            continue;
        }
        if (c == 'h' && (!i || !word(l.text[i - 1])) &&
            (l.text.substr(i).starts_with("http://") || l.text.substr(i).starts_with("https://"))) {
            size_t end = i;
            while (end < to && !blank(l.text[end]) && l.text[end] != '<' && l.text[end] != ')' && l.text[end] != '|') ++end;
            while (end > i && std::string_view(".,;:!?*_'\"").find(l.text[end - 1]) != std::string_view::npos) --end;
            l.ink(i, end, md_plain_link);
            i = std::max(end, i + 1);
            continue;
        }
        ++i;
    }
}

// A line of the text itself. Returns the style of its end, which fills the
// rest of the row for some.
int text_line(const Line &l, std::string_view next, State &s) {
    size_t i = l.skip(0);
    const bool was_empty = s.empty, was_prose = s.prose;
    s.empty = s.prose = false;
    if (i == l.size()) {
        s.empty = true;
        return was_empty || !s.indented ? md_text : md_block;
    }
    size_t columns = 0;
    for (size_t j = 0; j < i; ++j) columns += l.text[j] == '\t' ? 4 - columns % 4 : 1;
    if (columns >= 4 && !s.list && (was_empty || s.indented)) {
        s.indented = true;
        l.ink(0, l.size(), md_block);
        return md_block;
    }
    s.indented = false;
    const std::string_view rest = l.text.substr(i);
    // A fence.
    if (const char c = l.text[i]; (c == '`' || c == '~') && l.run(i) - i >= 3) {
        const size_t end = l.run(i);
        if (c == '~' || l.text.find('`', end) == std::string_view::npos) {
            s.block = Block::fence;
            s.tilde = c == '~';
            s.fence = static_cast<unsigned>(end - i);
            s.triple = 0;
            if (!columns) s.list = false;
            size_t a = l.skip(end);
            if (l.at(a) == '{') ++a;
            if (l.at(a) == '.') ++a;
            size_t b = a;
            while (b < l.size() && !blank(l.text[b]) && l.text[b] != '}' && l.text[b] != ',' && l.text[b] != '{') ++b;
            s.code = code_of(l.text.substr(a, b - a));
            l.ink(i, end, md_mark);
            l.ink(end, l.size(), md_language);
            return md_text;
        }
    }
    if (rest.starts_with("<!--") && rest.find("-->") == std::string_view::npos) {
        s.block = Block::comment;
        l.ink(i, l.size(), md_comment);
        return md_text;
    }
    // The line under a heading.
    if (was_prose && underline(l.text)) {
        l.ink(i, l.size(), md_heading_mark);
        return md_text;
    }
    if (only(rest, '-', 3) || only(rest, '*', 3) || only(rest, '_', 3)) {
        l.ink(0, l.size(), md_rule);
        s.list = false;
        return md_rule;
    }
    if (l.text[i] == '#' && columns < 4) {
        const size_t end = l.run(i);
        if (end - i <= 6 && (end == l.size() || blank(l.text[end]))) {
            size_t last = l.size();
            while (last > end && blank(l.text[last - 1])) --last;
            size_t tail = last;
            while (tail > end && l.text[tail - 1] == '#') --tail;
            if (tail == last || !blank(l.text[tail - 1])) tail = last;
            inline_text(l, end, tail, md_heading);
            l.ink(i, end, md_heading_mark);
            l.ink(tail, last, md_heading_mark);
            s.list = false;
            return md_text;
        }
    }
    // Quote marks, any number of them.
    int base = md_text;
    while (l.at(i) == '>') {
        base = md_quote;
        l.ink(i, i + 1, md_quote_mark);
        i = l.skip(i + 1);
    }
    // A list's mark, with a task's box.
    size_t mark = i;
    if (const char c = l.at(i); (c == '-' || c == '*' || c == '+') && (blank(l.at(i + 1)) || i + 1 == l.size())) mark = i + 1;
    else if (digit(c)) {
        while (digit(l.at(mark))) ++mark;
        mark = (l.at(mark) == '.' || l.at(mark) == ')') && mark - i < 10 && (blank(l.at(mark + 1)) || mark + 1 == l.size()) ? mark + 1 : i;
    }
    if (mark > i) {
        s.list = true;
        l.ink(i, mark, md_bullet);
        i = l.skip(mark);
        if (l.at(i) == '[' && l.at(i + 2) == ']' && (l.at(i + 1) == ' ' || l.at(i + 1) == 'x' || l.at(i + 1) == 'X')) {
            l.ink(i, i + 3, md_bullet);
            i += 3;
        }
    } else if (was_empty && !columns) {
        s.list = false;  // A paragraph at the margin ends the list.
    }
    if (base == md_text && s.list) base = md_list;
    // [name]: address "title", and [^note]: text.
    if (l.at(i) == '[') {
        const size_t end = l.text.find("]:", i);
        if (end != std::string_view::npos && end > i + 1 && l.text.substr(i, end - i).find("](") == std::string_view::npos) {
            const bool note = l.at(i + 1) == '^';
            l.ink(i, end + 2, md_mark);
            l.ink(i + 1 + note, end, md_link);
            if (note) {
                inline_text(l, end + 2, l.size(), base);
            } else {
                size_t title = l.text.find_first_of("\"'", end + 2);
                title = std::min(title, l.size());
                l.ink(end + 2, title, md_url);
                l.ink(title, l.size(), md_code_string_plain);
            }
            return md_text;
        }
    }
    // Two spaces at the end break the line.
    size_t last = l.size();
    while (last > i && blank(l.text[last - 1])) --last;
    const bool breaks = l.text.substr(last).starts_with("  ") && next.find_first_not_of(" \t\r\n") != std::string_view::npos;
    const bool heading = base == md_text && !l.text.starts_with("|") && underline(next);
    inline_text(l, i, last, heading ? md_heading : base);
    if (breaks) l.ink(last, l.size(), md_break);
    s.prose = heading;
    // The bars of a table.
    if (table_rule(rest)) {
        l.ink(0, l.size(), md_mark);
    } else if (l.text.find('|') != std::string_view::npos && (rest.front() == '|' || table_rule(next))) {
        for (size_t j = i; j < l.size(); ++j)
            if (l.text[j] == '|' && l.style[j] == static_cast<char>(base)) l.style[j] = static_cast<char>(md_mark);
    }
    return md_text;
}

// "key: value" of the front matter.
void front_line(const Line &l) {
    const size_t colon = l.text.find(':');
    const size_t start = l.skip(0);
    if (l.at(start) == '#') return l.ink(start, l.size(), md_code_comment_plain);
    if (colon == std::string_view::npos || (l.at(start) == '-' && blank(l.at(start + 1)))) {
        l.ink(start, l.size(), md_code_string_plain);
        return;
    }
    l.ink(start, colon, md_key);
    l.ink(colon, colon + 1, md_mark);
    l.ink(colon + 1, l.size(), md_code_string_plain);
}
}  // namespace

uint32_t style_markdown(std::string_view line, std::string_view next, bool first, uint32_t before, char *style) {
    State s = State::unpack(before);
    if (first) {
        s = {};
        s.empty = true;
    }
    const Line l{line_end_cut(line), style};
    next = line_end_cut(next);
    std::fill(style, style + line.size(), static_cast<char>(md_text));
    int end = md_text;
    switch (s.block) {
    case Block::text:
        if (first && only(l.text, '-', 3) && l.text.starts_with("---") && next.find(':') != std::string_view::npos) {
            s.block = Block::front;
            l.ink(0, l.size(), md_mark);
        } else {
            end = text_line(l, next, s);
        }
        break;
    case Block::fence: {
        const size_t i = l.skip(0);
        const char c = s.tilde ? '~' : '`';
        if (l.at(i) == c && l.run(i) - i >= s.fence && l.skip(l.run(i)) == l.size()) {
            l.ink(i, l.size(), md_mark);
            s.block = Block::text;
            s.fence = 0;
            s.triple = 0;
            s.code = Code::none;
            s.tilde = false;
            s.empty = true;  // Text may start anew under it.
        } else {
            code_line(l, s.code, s.triple);
            end = md_block;
        }
        break;
    }
    case Block::front:
        if (l.text.starts_with("---") || l.text.starts_with("...")) {
            l.ink(0, l.size(), md_mark);
            s.block = Block::text;
            s.empty = true;
        } else {
            front_line(l);
        }
        break;
    case Block::comment: {
        const size_t shut = l.text.find("-->");
        l.ink(0, shut == std::string_view::npos ? l.size() : shut + 3, md_comment);
        if (shut != std::string_view::npos) s.block = Block::text;
        break;
    }
    }
    for (size_t i = l.size(); i < line.size(); ++i) style[i] = static_cast<char>(end);
    return s.pack();
}

}  // namespace stc
