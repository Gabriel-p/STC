// reStructuredText: titles with their lines, directives with their options and
// contents, code, roles, links, targets, footnotes, substitutions, lists,
// fields, tables and comments. Styled a line at a time, like Markdown.
#include "markup.hpp"

#include <algorithm>
#include <string>
#include <string_view>
#include <utility>

namespace stc {
using namespace markup;
namespace {
constexpr size_t npos = std::string_view::npos;

enum class Block : unsigned { text, code, comment };
// Markup that goes on in the next line of its paragraph.
enum class Open : unsigned { none, literal, strong, emphasis, quoted, content };

struct State {
    Block block = Block::text;
    unsigned indent = 0;     // Of what the block belongs to: its lines are deeper.
    Code code = Code::none;  // What is in it.
    unsigned triple = 0;     // Inside """ (1) or ''' (2).
    Open open = Open::none;
    bool empty = false;      // The line above is blank, or there is none.
    bool over = false;       // It is the line over a title.
    bool title = false;      // It is a title.
    bool options = false;    // Options of the directive may follow.
    bool prompt = false;     // An interactive session goes on.

    static State unpack(uint32_t v) {
        State s;
        s.block = static_cast<Block>(v & 3);
        s.indent = v >> 2 & 127;
        s.code = static_cast<Code>(v >> 9 & 7);
        s.triple = v >> 12 & 3;
        s.open = static_cast<Open>(v >> 14 & 7);
        s.empty = v >> 17 & 1;
        s.over = v >> 18 & 1;
        s.title = v >> 19 & 1;
        s.options = v >> 20 & 1;
        s.prompt = v >> 21 & 1;
        return s;
    }
    uint32_t pack() const {
        return static_cast<unsigned>(block) | std::min(indent, 127u) << 2 | static_cast<unsigned>(code) << 9 | triple << 12 |
               static_cast<unsigned>(open) << 14 | unsigned(empty) << 17 | unsigned(over) << 18 | unsigned(title) << 19 |
               unsigned(options) << 20 | unsigned(prompt) << 21;
    }
};

std::string_view trimmed(std::string_view s) {
    while (!s.empty() && blank(s.back())) s.remove_suffix(1);
    while (!s.empty() && blank(s.front())) s.remove_prefix(1);
    return s;
}

unsigned columns(std::string_view s, size_t to) {
    unsigned n = 0;
    for (size_t i = 0; i < to; ++i) n += s[i] == '\t' ? 8 - n % 8 : 1;
    return n;
}

size_t characters(std::string_view s) {
    return static_cast<size_t>(std::count_if(s.begin(), s.end(), [](char c) { return (c & 0xc0) != 0x80; }));
}

// How long a line of one repeated sign is, or 0.
size_t ruled(std::string_view s) {
    while (!s.empty() && blank(s.back())) s.remove_suffix(1);
    if (s.size() < 2 || !punctuation(s[0]) || s.find_first_not_of(s[0]) != npos) return 0;
    return s.size() < 4 && (s[0] == '.' || s[0] == ':') ? 0 : s.size();
}

bool lines_title(std::string_view line, std::string_view text) {
    const size_t n = ruled(line);
    return n && n >= std::min<size_t>(4, characters(trimmed(text)));
}

// === ===== of a simple table, or +---+---+ of a grid.
bool table_line(std::string_view s) {
    s = trimmed(s);
    if (s.size() < 3) return false;
    if (s[0] == '+') return s.back() == '+' && s.find_first_not_of("+-=") == npos;
    return (s[0] == '=' || s[0] == '-') && s.find(' ') != npos && s.find_first_not_of(s[0] == '=' ? "= " : "- ") == npos &&
           s.starts_with(std::string(2, s[0]));
}

bool may_start(const Line &l, size_t i) {
    return !i || blank(l.text[i - 1]) || std::string_view("'\"([{<-/:|").find(l.text[i - 1]) != npos || (l.text[i - 1] & 0x80);
}
bool may_end(const Line &l, size_t i) {  // i is one past it.
    return i >= l.size() || blank(l.text[i]) || (punctuation(l.text[i]) && l.text[i] != '_' && l.text[i] != '`' && l.text[i] != '*') || (l.text[i] & 0x80);
}

// One past a name such as code-block, py:class or a.b, or `i` when there is none.
size_t name_end(const Line &l, size_t i) {
    size_t j = i;
    while (j < l.size() && (word(l.text[j]) || (j > i && std::string_view("-.:+").find(l.text[j]) != npos && word(l.at(j + 1))))) ++j;
    return j;
}

// Where `mark` closes what opened before `from`, or npos.
size_t closes(std::string_view text, size_t from, std::string_view mark, bool fresh) {
    for (size_t j = from + fresh; j + mark.size() <= text.size(); ++j) {
        if (text.compare(j, mark.size(), mark) != 0 || (j && blank(text[j - 1]))) continue;
        if (mark == "*" && j + 1 < text.size() && text[j + 1] == '*') {
            ++j;
            continue;
        }
        if (mark != "``" && j && text[j - 1] == '\\') continue;
        return j;
    }
    return npos;
}

// What is inside `…`_: the text and, between < and >, the address.
void link_text(const Line &l, size_t from, size_t to) {
    l.ink(from, to, md_link);
    const size_t shut = to > from && l.text[to - 1] == '>' ? to - 1 : npos;
    const size_t open = shut == npos ? npos : l.text.rfind('<', shut);
    if (open == npos || open < from) return;
    l.ink(open, to, md_mark);
    l.ink(open + 1, shut, md_url);
}

// Styles from `i`, inside what is open, to its end. Returns where that is.
size_t inside(const Line &l, size_t i, State &s, bool fresh) {
    const std::string_view mark = s.open == Open::literal ? "``" : s.open == Open::strong ? "**" : s.open == Open::emphasis ? "*" : "`";
    const size_t end = closes(l.text, i, mark, fresh), to = std::min(end, l.size());
    const Open kind = s.open;
    if (kind == Open::literal || kind == Open::content) {
        l.ink(i, to, md_code);
        // The address of a role such as :ref:.
        if (kind == Open::content && to > i && l.text[to - 1] == '>')
            if (const size_t open = l.text.rfind('<', to); open != npos && open >= i) {
                l.ink(open, to, md_mark);
                l.ink(open + 1, to - 1, md_url);
            }
    } else if (kind == Open::quoted) {
        const size_t after = end == npos ? npos : end + 1;
        const bool link = end == npos || l.at(after) == '_';
        if (link) link_text(l, i, to);
        else l.ink(i, to, md_code);
        if (end != npos && l.at(after) == '_') {
            const size_t stop = after + 1 + (l.at(after + 1) == '_');
            l.ink(end, stop, md_mark);
            s.open = Open::none;
            return stop;
        }
        if (end != npos && l.at(after) == ':') {  // `text`:role:
            const size_t name = name_end(l, after + 1);
            if (name > after + 1 && l.at(name) == ':') {
                l.ink(end, after, md_mark);
                l.ink(after, name + 1, md_entity);
                s.open = Open::none;
                return name + 1;
            }
        }
    } else {
        l.ink(i, to, kind == Open::strong ? md_strong : md_emphasis);
    }
    if (end == npos) return l.size();
    l.ink(end, end + mark.size(), md_mark);
    s.open = Open::none;
    return end + mark.size();
}

// The text of a paragraph. `next` is the line below, where markup may close.
void inline_text(const Line &l, size_t i, std::string_view next, int base, State &s) {
    if (base != md_text) l.ink(i, l.size(), base);
    const bool ends = trimmed(next).empty();  // The paragraph does, so nothing goes on.
    auto finish = [&] {
        if (ends) s.open = Open::none;
        else if ((s.open == Open::strong || s.open == Open::emphasis) &&
                 closes(next, 0, s.open == Open::strong ? "**" : "*", false) == npos)
            s.open = Open::none;
    };
    if (s.open != Open::none) i = inside(l, i, s, false);
    while (i < l.size()) {
        const char c = l.text[i];
        const bool start = may_start(l, i);
        auto opens = [&](Open what, size_t length) {  // Whether markup starts here, and closes in this line or the next.
            const size_t from = i + length;
            if (!start || (from < l.size() ? blank(l.text[from]) : true)) return false;
            const std::string_view mark = what == Open::quoted || what == Open::content ? "`" : l.text.substr(i, length);
            if (closes(l.text, from, mark, true) != npos) return true;
            if (what == Open::literal || what == Open::quoted || what == Open::content) return !ends;
            return !ends && closes(next, 0, mark, false) != npos;
        };
        if (c == '\\' && i + 1 < l.size()) {
            l.ink(i, i + 2, md_escape);
            i += 2;
        } else if (c == '`' || c == '*') {
            const bool twice = l.at(i + 1) == c;
            const size_t length = twice ? 2 : 1;
            const Open what = c == '`' ? twice ? Open::literal : Open::quoted : twice ? Open::strong : Open::emphasis;
            if (opens(what, length)) {
                l.ink(i, i + length, md_mark);
                s.open = what;
                i = inside(l, i + length, s, true);
            } else {
                i = l.run(i);
            }
        } else if (c == ':' && start) {  // :role:`text`
            const size_t end = name_end(l, i + 1);
            if (end > i + 1 && l.at(end) == ':' && l.at(end + 1) == '`' && l.at(end + 2) != '`') {
                l.ink(i, end + 1, md_entity);
                l.ink(end + 1, end + 2, md_mark);
                s.open = Open::content;
                i = inside(l, end + 2, s, true);
            } else {
                ++i;
            }
        } else if (c == '|' && start && i + 1 < l.size() && !blank(l.text[i + 1]) && l.text[i + 1] != '|') {
            size_t end = closes(l.text, i + 1, "|", true);
            if (end == npos) {
                ++i;
                continue;
            }
            ++end;
            while (l.at(end) == '_') ++end;
            l.ink(i, end, md_break);
            i = end;
        } else if (c == '[' && start) {  // [1]_
            const size_t end = l.text.find(']', i);
            if (end != npos && end > i + 1 && l.at(end + 1) == '_' && may_end(l, end + 2)) {
                l.ink(i, end + 2, md_mark);
                l.ink(i + 1, end, md_link);
                i = end + 2;
            } else {
                ++i;
            }
        } else if (c == '_' && l.at(i + 1) == '`' && start) {  // _`a place in the text`
            const size_t end = closes(l.text, i + 2, "`", true);
            if (end == npos) {
                i += 2;
                continue;
            }
            l.ink(i, end + 1, md_mark);
            l.ink(i + 2, end, md_link);
            i = end + 1;
        } else if (word(c)) {
            const std::string_view rest = l.text.substr(i);
            if (rest.starts_with("http://") || rest.starts_with("https://") || rest.starts_with("mailto:") || rest.starts_with("ftp://")) {
                size_t end = i;
                while (end < l.size() && !blank(l.text[end]) && std::string_view("<>`|\"").find(l.text[end]) == npos) ++end;
                while (end > i && std::string_view(".,;:!?*'").find(l.text[end - 1]) != npos) --end;
                if (l.text[end - 1] == ')' && l.text.substr(i, end - i).find('(') == npos) --end;
                l.ink(i, end, md_plain_link);
                i = end;
                continue;
            }
            size_t end = name_end(l, i);
            // name_ and name__, where a name does not start or end with _.
            const std::string_view name = l.text.substr(i, end - i);
            const size_t tail = name.size() - std::min(name.find_last_not_of('_') + 1, name.size());
            if (start && c != '_' && (tail == 1 || tail == 2) && tail < name.size() && may_end(l, end)) {
                l.ink(i, end - tail, md_link);
                l.ink(end - tail, end, md_mark);
            }
            i = std::max(end, i + 1);
        } else {
            ++i;
        }
    }
    finish();
}

// Directives whose text beside the name is prose, and those that hold code.
bool prose_directive(std::string_view name) {
    static constexpr std::string_view list =
        " note warning tip important hint danger caution attention error seealso admonition topic sidebar rubric replace "
        "deprecated versionadded versionchanged versionremoved todo centered epigraph title table list-table csv-table "
        "container compound line-block parsed-literal ";
    return list.find(" " + std::string(name) + " ") != npos;
}

bool code_directive(std::string_view name, Code &code) {
    auto among = [&](std::string_view list) { return list.find(" " + std::string(name) + " ") != npos; };
    code = Code::none;
    if (among(" code-block code sourcecode raw ")) return true;  // As its argument says.
    if (among(" math ")) code = Code::percent;
    else if (among(" doctest testcode testsetup testcleanup ipython ipython3 plot jupyter-execute ")) code = Code::python;
    else return among(" testoutput parsed-literal graphviz mermaid digraph graph uml productionlist highlight ");
    return true;
}

// "Text::", which announces a block of literal text.
bool announces(std::string_view s) { return trimmed(s).ends_with("::"); }

void literal(State &s, unsigned indent, Code code) {
    s.block = Block::code;
    s.indent = indent;
    s.code = code;
    s.triple = 0;
    s.open = Open::none;
}

// name:: argument, from `i`. False when it is no directive.
bool directive(const Line &l, size_t i, unsigned indent, std::string_view next, State &s) {
    const size_t end = name_end(l, i);
    if (end == i || l.at(end) != ':' || l.at(end + 1) != ':' || (end + 2 < l.size() && !blank(l.text[end + 2]))) return false;
    const std::string_view name = l.text.substr(i, end - i);
    l.ink(i, end, md_tag);
    l.ink(end, end + 2, md_mark);
    const size_t from = l.skip(end + 2);
    s.options = true;
    Code code;
    if (code_directive(name, code)) {
        const std::string_view argument = trimmed(l.text.substr(from));
        if (code == Code::none) code = code_of(argument);
        // Math may begin beside the name.
        if (name == "math") code_line({l.text.substr(from), l.style + from}, code, s.triple);
        else l.ink(from, l.size(), md_language);
        literal(s, indent, code);
        s.options = true;
    } else if (prose_directive(name)) {
        inline_text(l, from, next, md_text, s);
    } else {
        l.ink(from, l.size(), md_language);
    }
    return true;
}

// ".. " and what it starts, at `i`.
void explicit_markup(const Line &l, size_t i, unsigned indent, std::string_view next, State &s) {
    l.ink(i, i + 2, md_mark);
    const size_t a = l.skip(i + 2);
    const char c = l.at(a);
    if (c == '_') {  // .. _name: address
        size_t end = a + 1;
        if (l.at(end) == '`') end = std::min(l.text.find('`', end + 1), l.size());
        while (end < l.size() && (l.text[end] != ':' || l.text[end - 1] == '\\' || (end + 1 < l.size() && !blank(l.text[end + 1])))) ++end;
        if (end < l.size()) {
            l.ink(a, end + 1, md_mark);
            l.ink(a + 1, end, md_link);
            l.ink(l.skip(end + 1), l.size(), md_url);
            s.empty = true;  // A title may follow at once.
            return;
        }
    } else if (c == '[') {  // .. [1] text
        const size_t end = l.text.find(']', a);
        if (end != npos && end > a + 1 && (end + 1 == l.size() || blank(l.text[end + 1]))) {
            l.ink(a, end + 1, md_mark);
            l.ink(a + 1, end, md_link);
            return inline_text(l, l.skip(end + 1), next, md_text, s);
        }
    } else if (c == '|') {  // .. |name| replace:: text
        const size_t end = l.text.find('|', a + 1);
        if (end != npos && blank(l.at(end + 1))) {
            l.ink(a, end + 1, md_break);
            if (directive(l, l.skip(end + 1), indent, next, s)) return;
        }
    } else if (directive(l, a, indent, next, s)) {
        return;
    }
    l.ink(i, l.size(), md_comment);
    s.block = Block::comment;
    s.indent = indent;
}

// :name: at `i`. One past it, or `i`.
size_t field(const Line &l, size_t i) {
    if (l.at(i) != ':' || i + 1 >= l.size() || blank(l.text[i + 1]) || l.text[i + 1] == ':') return i;
    for (size_t end = i + 2; end < l.size(); ++end) {
        if (l.text[end] == '`' && l.text[end - 1] == ':') return i;
        if (l.text[end] == ':' && l.text[end - 1] != '\\' && (end + 1 == l.size() || blank(l.text[end + 1]))) return end + 1;
    }
    return i;
}

void text_line(const Line &l, size_t i, std::string_view next, bool under_title, bool under_line, State &s) {
    const std::string_view rest = l.text.substr(i);
    unsigned indent = columns(l.text, i);
    const bool was_empty = s.empty;
    s.empty = false;
    // Titles, and the lines under and over them.
    if (under_title && ruled(rest) && !indent) {
        l.ink(0, l.size(), md_heading_mark);
        s.empty = true;
        return;
    }
    if ((under_line || (was_empty && !indent)) && lines_title(next, rest) && !ruled(rest)) {
        const size_t end = i + trimmed(rest).size();
        l.ink(i, end, md_heading);
        s.title = true;
        s.open = Open::none;
        return;
    }
    if (s.open == Open::none && !indent && was_empty && ruled(rest) >= 3) {
        const bool alone = trimmed(next).empty();  // A line between parts of the text.
        l.ink(0, l.size(), alone ? md_rule : md_heading_mark);
        s.over = !alone;
        return;
    }
    if (table_line(rest)) return l.ink(i, l.size(), md_rule);
    if (rest.starts_with(">>>") && (rest.size() == 3 || blank(rest[3]))) s.prompt = true;
    if (s.prompt) {
        if (rest.starts_with(">>>") || rest.starts_with("...")) {
            code_line({rest.substr(3), l.style + i + 3}, Code::python, s.triple);
            l.ink(i, i + 3, md_bullet);
        } else {
            l.ink(i, l.size(), md_block);
        }
        return;
    }
    if (s.open == Open::none) {
        // The marks of a list, which can follow one another.
        while (true) {
            size_t mark = i;
            const char c = l.at(i);
            if (c == '-' || c == '*' || c == '+') mark = i + 1;
            else if (l.text.substr(i).starts_with("•")) mark = i + std::string_view("•").size();
            else if (digit(c) || c == '#' || c == '(') {
                mark += c == '(';
                const size_t from = mark;
                if (l.at(mark) == '#') ++mark;
                else while (digit(l.at(mark))) ++mark;
                const char shut = l.at(mark);
                mark = mark > from && (shut == ')' || (shut == '.' && c != '(')) ? mark + 1 : i;
            }
            if (mark == i || (mark < l.size() && !blank(l.text[mark]))) break;
            l.ink(i, mark, md_bullet);
            i = l.skip(mark);
            if (i == l.size()) return;
            indent = columns(l.text, i);
        }
        if (l.at(i) == '.' && l.at(i + 1) == '.' && (i + 2 == l.size() || blank(l.text[i + 2]))) return explicit_markup(l, i, indent, next, s);
        if (l.at(i) == '_' && l.at(i + 1) == '_' && blank(l.at(i + 2))) {  // __ address
            l.ink(i, i + 2, md_mark);
            return l.ink(l.skip(i + 2), l.size(), md_url);
        }
        if (const size_t end = field(l, i); end > i) {
            l.ink(i, end, md_mark);
            l.ink(i + 1, end - 1, md_key);
            i = l.skip(end);
        }
        // Rows of a grid and lines of a block of verse.
        if (l.at(i) == '|' && (i + 1 == l.size() || blank(l.text[i + 1])))
            for (size_t j = i; j < l.size(); ++j)
                if (l.text[j] == '|' && (j == i || blank(l.text[j - 1])) && (j + 1 == l.size() || blank(l.text[j + 1]) || l.text[j + 1] == '|')) l.ink(j, j + 1, md_rule);
    }
    inline_text(l, i, next, md_text, s);
    if (s.open == Open::none && announces(l.text) && trimmed(next).empty()) {
        const size_t end = l.text.rfind("::");
        l.ink(end, end + 2, md_mark);
        literal(s, indent, Code::none);
    }
}
}  // namespace

uint32_t style_rst(std::string_view line, std::string_view next, bool first, uint32_t before, char *style) {
    State s = State::unpack(before);
    if (first) {
        s = {};
        s.empty = true;
    }
    const Line l{line_end_cut(line), style};
    next = line_end_cut(next);
    std::fill(style, style + line.size(), static_cast<char>(md_text));
    const bool under_title = std::exchange(s.title, false), under_line = std::exchange(s.over, false);
    const size_t i = l.skip(0);
    if (i == l.size()) {
        s.empty = true;
        s.open = Open::none;
        s.options = s.prompt = false;
        return s.pack();
    }
    if (s.block != Block::text && columns(l.text, i) <= s.indent) {
        s.block = Block::text;
        s.code = Code::none;
        s.triple = 0;
        s.options = false;
        s.empty = true;
    }
    if (s.block == Block::comment) {
        l.ink(i, l.size(), md_comment);
    } else if (s.block == Block::code) {
        if (const size_t end = s.options ? field(l, i) : i; end > i) {
            l.ink(i, end, md_mark);
            l.ink(i + 1, end - 1, md_key);
            l.ink(end, l.size(), md_language);
        } else {
            s.options = false;
            if (s.code == Code::none) l.ink(i, l.size(), md_code);
            else code_line(l, s.code, s.triple);
        }
        s.empty = false;
    } else if (const size_t end = s.options ? field(l, i) : i; end > i) {
        l.ink(i, end, md_mark);
        l.ink(i + 1, end - 1, md_key);
        l.ink(end, l.size(), md_language);
    } else {
        s.options = false;
        text_line(l, i, next, under_title, under_line, s);
    }
    return s.pack();
}

}  // namespace stc
