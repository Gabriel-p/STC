#include "tools/hardwrap.hpp"

#include "tools/prose.hpp"

#include <glib.h>

#include <algorithm>
#include <optional>

namespace stc::hardwrap {
namespace {
constexpr size_t npos = std::string_view::npos;

bool blank(char c) { return c == ' ' || c == '\t'; }
bool digit(char c) { return c >= '0' && c <= '9'; }
bool letter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
bool name_char(char c) { return letter(c) || digit(c) || c == '_' || static_cast<unsigned char>(c) >= 0x80; }
bool any_of(std::string_view s, std::initializer_list<std::string_view> list) { return std::find(list.begin(), list.end(), s) != list.end(); }

size_t indent_of(std::string_view s) { return std::min(s.find_first_not_of(" \t"), s.size()); }

std::string_view trimmed(std::string_view s) {
    s.remove_prefix(indent_of(s));
    while (!s.empty() && (blank(s.back()) || s.back() == '\r')) s.remove_suffix(1);
    return s;
}

// The column after the character at s[i], which moves past it.
size_t step(std::string_view s, size_t &i, size_t column, size_t tab) {
    const auto c = static_cast<unsigned char>(s[i]);
    if (c == '\t') return ++i, (column / tab + 1) * tab;
    if (c < 0x80) return ++i, column + 1;
    const gunichar u = g_utf8_get_char_validated(s.data() + i, static_cast<gssize>(s.size() - i));
    if (u >= 0x110000) return ++i, column + 1;  // A byte that is not UTF-8.
    i += static_cast<size_t>(g_unichar_to_utf8(u, nullptr));
    return column + (g_unichar_iszerowidth(u) ? 0 : g_unichar_iswide(u) ? 2 : 1);
}

// The sign of a list item at the start of s with the blanks after it, or 0.
size_t list_mark(std::string_view s) {
    size_t n = 0;
    if (!s.empty() && (s[0] == '-' || s[0] == '*' || s[0] == '+')) n = 1;
    else {
        while (n < s.size() && n < 4 && digit(s[n])) ++n;
        n = n && n < 4 && n < s.size() && (s[n] == '.' || s[n] == ')') ? n + 1 : 0;
    }
    if (!n || n >= s.size() || !blank(s[n])) return 0;
    return n + indent_of(s.substr(n));
}

// A line that starts with s would be a list item, a heading, a quotation or
// the like, and not go on with the paragraph.
bool starts_block(std::string_view s) {
    if (list_mark(s) || s.empty()) return true;
    if (s[0] == '>' || s[0] == '|' || s.starts_with("```") || s.starts_with("~~~") || s.starts_with(".. ")) return true;
    if (s[0] == '#') {
        const size_t n = std::min(s.find_first_not_of('#'), s.size());
        return n == s.size() || blank(s[n]);
    }
    return std::string_view("-=~*+").find(s[0]) != npos && s.find_first_not_of(s[0]) == npos;
}

bool rule(std::string_view bare) {
    return bare.size() > 2 && std::string_view("=-~^\"'`#*+:._<>").find(bare[0]) != npos && bare.find_first_not_of(bare[0]) == npos;
}

// How one line may be broken.
struct Shape {
    bool keep = false;    // Not at all.
    bool strict = false;  // Only where the part before the break fits.
    bool plain = false;   // The new line may start with any word.
    size_t words = 0;     // Where its text begins.
    size_t end = npos;    // No break from here on.
    std::string prefix;
    size_t comment = npos;  // From here on `comment_prefix` is meant.
    std::string comment_prefix;
    std::vector<Range> whole;  // Parts to keep in one line.
};

// What the lines after the first one of an item, a quotation or a paragraph start with.
void hang(std::string_view line, Shape &s, bool quotes, bool lists = true) {
    while (s.words < line.size()) {
        const char c = line[s.words];
        if (blank(c) || (quotes && c == '>')) {
            s.prefix += c;
            ++s.words;
        } else if (const size_t n = lists ? list_mark(line.substr(s.words)) : 0) {
            for (size_t i = 0; i < n; ++i) s.prefix += line[s.words + i] == '\t' ? '\t' : ' ';
            s.words += n;
        } else {
            break;
        }
    }
}

// Of a comment whose signs begin at `at`, after `before`.
void comment(std::string_view line, size_t at, std::string_view signs, Shape &s) {
    size_t n = at;
    while (n < line.size() && signs.find(line[n]) != npos) ++n;
    s.prefix += line.substr(at, n - at);
    s.words = n;
    if (n < line.size() && !blank(line[n])) return;
    hang(line, s, false);
}

class Markdown {
public:
    Shape next(std::string_view line, std::string_view below) {
        const std::string_view bare = trimmed(line);
        const size_t indent = indent_of(line);
        const bool first = !lines++;
        Shape keep;
        keep.keep = true;
        if (first && bare == "---") return front = true, keep;
        if (front) {
            if (bare == "---" || bare == "...") front = false;
            return keep;
        }
        std::string_view inner = bare;
        while (!inner.empty() && inner[0] == '>') inner = trimmed(inner.substr(1));
        if (!fence.empty()) {
            if (inner.starts_with(fence) && inner.find_first_not_of(fence[0]) == npos) fence.clear();
            return keep;
        }
        if (inner.starts_with("```") || inner.starts_with("~~~")) {
            const size_t n = std::min(inner.find_first_not_of(inner[0]), inner.size());
            if (inner[0] == '~' || inner.find('`', n) == npos) return fence = std::string(n, inner[0]), keep;
        }
        if (bare == "$$" || math) {
            if (bare.ends_with("$$")) math = !math;
            return keep;
        }
        if (bare.empty()) {
            was_blank = true;
            table = false;
            return keep;
        }
        const bool item = list_mark(bare);
        if (item) list = true;
        else if (!indent && was_blank) list = false;
        code = !list && (line[0] == '\t' || indent >= 4) && (was_blank || code);
        was_blank = false;
        table = table || delimiter(bare) || (bare.find('|') != npos && delimiter(trimmed(below)));
        if (code || table || inner.starts_with("|") || heading(inner) || (bare[0] == '[' && bare.find("]:") != npos)) return keep;
        Shape s;
        hang(line, s, true);
        return s;
    }

private:
    static bool heading(std::string_view bare) {
        const size_t n = std::min(bare.find_first_not_of('#'), bare.size());
        return n && n <= 6 && n < bare.size() && blank(bare[n]);
    }
    static bool delimiter(std::string_view bare) {
        return bare.find('|') != npos && bare.find('-') != npos && bare.find_first_not_of("|-: \t") == npos;
    }
    std::string fence;
    size_t lines = 0;
    bool front = false, math = false, list = false, was_blank = true, code = false, table = false;
};

// reStructuredText, also for docstrings.
class Rst {
public:
    explicit Rst(bool docstring = false) : docstring(docstring) {}

    Shape next(std::string_view line, std::string_view below) {
        const std::string_view bare = trimmed(line);
        const size_t indent = indent_of(line);
        Shape keep;
        keep.keep = true;
        if (bare.empty()) {
            example = false;
            if (borders > 1) borders = 0;
            return keep;
        }
        if (literal) {
            if (indent > *literal) return keep;
            literal.reset();
        }
        if (bare.starts_with(">>> ") || example) return example = true, keep;
        if (bare.starts_with("=") && bare.find(' ') != npos && bare.find_first_not_of("= ") == npos) return ++borders, keep;
        if (borders || bare.starts_with("+-") || bare.starts_with("+=") || (bare[0] == '|' && bare.back() == '|')) return keep;
        if (bare.ends_with("::")) literal = indent;
        if (bare.starts_with(".. ")) {
            if (const size_t at = bare.find("::"); at != npos) {
                const std::string_view name = trimmed(bare.substr(3, at - 3));
                if (any_of(name,
                           {"code-block", "code", "sourcecode", "math", "raw", "table", "csv-table", "list-table", "parsed-literal", "highlight",
                            "doctest", "testcode", "testoutput", "testsetup", "plot", "ipython", "jupyter-execute", "toctree", "graphviz",
                            "autosummary", "literalinclude", "productionlist"}))
                    literal = indent;
                else if (bare.ends_with("::")) literal.reset();
                if (!any_of(name, {"note", "warning", "tip", "hint", "important", "caution", "danger", "error", "attention", "seealso", "todo",
                                   "versionadded", "versionchanged", "deprecated"}))
                    return keep;
            }
            if (bare[3] == '_' || bare[3] == '|') return keep;
        }
        if (rule(trimmed(below)) && indent_of(below) == indent) return keep;
        if (docstring && fields && indent <= *fields) fields.reset();

        Shape s;
        hang(line, s, false);
        const std::string_view text = trimmed(line.substr(s.words));
        if (text.starts_with(".. ")) s.prefix += "   ";
        else if (text.starts_with("| ")) s.prefix += "  ";
        else if (text.size() > 1 && text[0] == ':' && name_char(text[1]) && field(text)) s.prefix += "    ";
        else if (docstring && fields) {
            // name (type): what it is. Google's style tells the next name by its indentation.
            if (!argument) argument = indent;
            if (indent == *argument && text.find(':') != npos) s.prefix += "    ";
        }
        if (docstring && any_of(bare, {"Args:", "Arguments:", "Attributes:", "Keyword Args:", "Keyword Arguments:", "Other Parameters:", "Parameters:",
                                       "Raises:", "Warns:", "Methods:"})) {
            fields = indent;
            argument.reset();
        }
        return s;
    }

private:
    static bool field(std::string_view text) {  // ":name: text", not ":role:`text`".
        const size_t close = text.find(':', 1);
        return close != npos && (close + 1 == text.size() || blank(text[close + 1]));
    }
    bool docstring, example = false;
    int borders = 0;
    std::optional<size_t> literal, fields, argument;  // The indentation of what they are under.
};

class Latex {
public:
    Shape next(std::string_view line) {
        Shape s;
        s.plain = true;
        if (!verbatim.empty()) {
            if (line.find("\\end{" + verbatim + "}") != npos) verbatim.clear();
            s.keep = true;
            return s;
        }
        hang(line, s, false, false);
        for (size_t i = 0; i < line.size(); ++i) {
            if (line[i] == '%') {
                std::string_view text = line.substr(i);
                text = trimmed(text.substr(std::min(text.find_first_not_of('%'), text.size())));
                if (text.starts_with("!T") || text.starts_with("!B")) s.keep = true;  // % !TEX program = …
                Shape rest;
                rest.prefix = s.prefix;
                size_t n = i;
                while (n < line.size() && line[n] == '%') ++n;
                rest.prefix += line.substr(i, n - i);
                while (n < line.size() && blank(line[n])) rest.prefix += line[n++];
                if (i == s.words) {
                    s.prefix = rest.prefix;
                    s.words = n;
                } else {
                    s.comment = i;
                    s.comment_prefix = rest.prefix;
                    s.whole.push_back({i, n});  // "% " is not a line of its own.
                }
                break;
            }
            if (line[i] != '\\' || i + 1 == line.size()) continue;
            const std::string_view rest = line.substr(i + 1);
            if (rest.starts_with("verb") && rest.size() > 5) {
                const size_t open = rest[4] == '*' ? 5 : 4;
                if (open < rest.size() && !letter(rest[open]) && !blank(rest[open])) {
                    const size_t close = std::min(rest.find(rest[open], open + 1), rest.size() - 1);
                    s.whole.push_back({i, i + 1 + close});
                    i += close + 1;
                    continue;
                }
            }
            if (rest.starts_with("begin{")) {
                const std::string_view name = rest.substr(6, rest.find('}') == npos ? npos : rest.find('}') - 6);
                if (any_of(name, {"verbatim", "verbatim*", "Verbatim", "Verbatim*", "BVerbatim", "LVerbatim", "lstlisting", "minted", "alltt",
                                  "comment", "filecontents", "filecontents*", "pycode", "sageblock", "asy"})) {
                    s.keep = true;
                    if (rest.find("\\end{" + std::string(name) + "}") == npos) verbatim = name;
                    return s;
                }
            }
            ++i;  // What is escaped, such as \%.
        }
        return s;
    }

private:
    std::string verbatim;  // The environment this is in.
};

class Splitter {
public:
    Splitter(std::string_view text, int limit, int tab, std::vector<Break> &out)
        : text(text), limit(static_cast<size_t>(std::max(limit, 1))), tab(static_cast<size_t>(std::max(tab, 1))), out(out) {}

    void split(size_t start, size_t end, const Shape &s) {
        if (s.keep) return;
        const std::string_view line = text.substr(start, end - start);
        size_t last = line.size();
        while (last && blank(line[last - 1])) --last;
        size_t from = 0, words = s.words, column = 0;
        bool strict = s.strict;
        while (from < last) {
            size_t best = npos, best_end = 0, i = from, at = column;
            bool over = false;
            while (i < last) {
                if (!blank(line[i])) {
                    at = step(line, i, at, tab);
                    if (at > limit) over = true;
                    if (over && best != npos) break;
                    continue;
                }
                const size_t gap = i;
                while (i < last && blank(line[i])) at = step(line, i, at, tab);
                if (gap <= words || i > std::min(s.end, last) || (over && strict) || !allowed(line.substr(0, last), gap, i, s)) continue;
                best = gap;
                best_end = i;
                if (over) break;
            }
            if (!over || best == npos) return;
            const std::string &prefix = best > s.comment ? s.comment_prefix : s.prefix;
            out.push_back({start + best, start + best_end, prefix});
            from = words = best_end;
            strict = false;
            column = columns(prefix, static_cast<int>(tab));
        }
    }

private:
    static bool allowed(std::string_view line, size_t gap, size_t next, const Shape &s) {
        size_t slashes = 0;
        while (slashes < gap && line[gap - 1 - slashes] == '\\') ++slashes;
        if (slashes % 2) return false;
        for (const Range &r : s.whole)
            if (gap > r.from && gap < r.to) return false;
        return s.plain || !starts_block(line.substr(next));
    }

    std::string_view text;
    size_t limit, tab;
    std::vector<Break> &out;
};

struct Line {
    size_t start, end;  // Without its line end.
};

Line line_at(std::string_view text, size_t start) {
    Line l{start, std::min(text.find_first_of("\r\n", start), text.size())};
    return l;
}
size_t after(std::string_view text, const Line &l) {
    return std::min(text.size(), l.end + (text.substr(l.end, 2) == "\r\n" ? 2 : 1));
}

// Calls f(line, the line below) for each line that touches from..to.
template <class F>
void each_line(std::string_view text, size_t from, size_t to, F f) {
    for (size_t at = from; at < text.size();) {
        const Line l = line_at(text, at);
        at = after(text, l);
        const Line below = at < text.size() ? line_at(text, at) : Line{text.size(), text.size()};
        f(l, text.substr(below.start, below.end - below.start));
        if (at >= to || at <= l.start) break;
    }
}

// Only its comments and docstrings, whose lines from `begin` to `end` go to f
// with how to break them.
template <class F>
void python(std::string_view text, size_t begin, size_t end, F f) {
    int depth = 0;
    bool statement = true;  // Nothing of this line's statement yet.
    size_t line = 0;        // Where it starts.
    auto docstring = [&](size_t from, size_t to, size_t close) {
        const std::string_view rest = trimmed(text.substr(close, line_at(text, close).end - close));
        const bool told = rest.starts_with("#") && prose::for_tools(rest);  // """Long text."""  # noqa
        Rst rst(true);
        for (size_t at = line, first = 1; at <= to; first = 0) {
            const Line l = line_at(text, at);
            const size_t next = after(text, l);
            const std::string_view whole = text.substr(l.start, l.end - l.start);
            const Line b = line_at(text, next);
            const std::string_view below = next > to || next == l.end ? std::string_view() : text.substr(b.start, std::min(b.end, to) - b.start);
            Shape s;
            if (first) {
                // The quotes are not part of the text.
                const std::string indent(whole.substr(0, indent_of(whole)));
                s.keep = rst.next(indent + std::string(text.substr(from, l.end - from)), below).keep;
                s.prefix = indent;
                s.words = from - line;
            } else {
                s = rst.next(whole, below);
            }
            s.end = to - l.start;
            s.keep |= told;
            if (l.start < end) f(l, s);
            if (next <= l.start || next > to) break;
            at = next;
        }
    };
    for (size_t i = 0; i < end;) {
        const char c = text[i];
        if (c == '\n' || c == '\r') {
            // A backslash goes on with the statement.
            if (!depth && !(i && (text[i - 1] == '\\' || (c == '\n' && text[i - 1] == '\r')))) statement = true;
            line = ++i;
        } else if (c == '#') {
            const Line l{line, line_at(text, i).end};
            if (l.end < begin) {
                i = l.end;
                continue;
            }
            const std::string_view whole = text.substr(l.start, l.end - l.start), words = text.substr(i, l.end - i);
            Shape s;
            const size_t indent = indent_of(whole), at = i - line;
            // One that a tool reads, or that ends with such a one.
            for (size_t sign = 0; sign != npos && !s.keep; sign = words.find('#', sign + 1)) s.keep = prose::for_tools(words.substr(sign));
            s.prefix = whole.substr(0, indent);
            comment(whole, at, "#:", s);
            s.strict = at > indent;  // Beside code, which may be too long itself.
            f(l, s);
            i = l.end;
        } else if (c == '"' || c == '\'') {
            const bool triple = text.substr(i, 3) == std::string(3, c);
            const size_t from = i + (triple ? 3 : 1);
            size_t to = from;
            while (to < text.size()) {
                if (text[to] == '\\') to += 2;
                else if (triple ? text.substr(to, 3) == std::string(3, c) : text[to] == c || text[to] == '\n' || text[to] == '\r') break;
                else ++to;
            }
            to = std::min(to, text.size());
            const size_t close = triple ? std::min(text.size(), to + 3) : to < text.size() && text[to] == c ? to + 1 : to;
            if (triple && statement && !depth && close >= begin) docstring(from, to, close);
            if (triple)
                for (size_t k = i; k < close; ++k)
                    if (text[k] == '\n' || (text[k] == '\r' && text.substr(k, 2) != "\r\n")) line = k + 1;
            statement = false;
            i = close;
        } else if (name_char(c)) {
            const size_t from = i;
            while (i < text.size() && name_char(text[i])) ++i;
            // The letters before a string, such as r, belong to it.
            const bool prefix = i < text.size() && (text[i] == '"' || text[i] == '\'') && i - from <= 2;
            if (!prefix) statement = false;
        } else {
            if (c == '(' || c == '[' || c == '{') ++depth;
            if ((c == ')' || c == ']' || c == '}') && depth) --depth;
            if (!blank(c) && c != '\\') statement = false;
            ++i;
        }
    }
}
}  // namespace

size_t columns(std::string_view line, int tab, size_t start) {
    for (size_t i = 0; i < line.size();) start = step(line, i, start, static_cast<size_t>(std::max(tab, 1)));
    return start;
}

std::vector<Break> breaks(std::string_view text, const std::vector<Range> &ranges, Kind kind, int limit, int tab) {
    std::vector<Break> out;
    if (limit <= 0 || ranges.empty()) return out;
    Splitter splitter(text, limit, tab, out);
    size_t range = 0;
    auto wanted = [&](const Line &l) {
        while (range < ranges.size() && ranges[range].to < l.start) ++range;
        return range < ranges.size() && ranges[range].from <= l.end;
    };
    // In the order of the lines.
    auto use = [&](const Line &l, const Shape &s) {
        if (wanted(l)) splitter.split(l.start, l.end, s);
    };
    const size_t end = std::min(ranges.back().to, text.size());
    if (kind == Kind::Python) {
        python(text, ranges.front().from, line_at(text, end).end, use);
        return out;
    }
    Markdown markdown;
    Rst rst;
    Latex latex;
    // What the lines before mean only matters where there is code or the like.
    const bool all = kind == Kind::Markdown || kind == Kind::Rst || kind == Kind::LaTeX;
    size_t from = 0;
    if (!all && ranges.front().from) {
        from = text.find_last_of("\r\n", ranges.front().from - 1);
        from = from == npos ? 0 : from + 1;
    }
    each_line(text, from, end + 1, [&](const Line &l, std::string_view below) {
        const std::string_view line = text.substr(l.start, l.end - l.start), bare = trimmed(line);
        Shape s;
        switch (kind) {
        case Kind::Markdown: s = markdown.next(line, below); break;
        case Kind::Rst: s = rst.next(line, below); break;
        case Kind::LaTeX: s = latex.next(line); break;
        case Kind::BibTeX:
            s.plain = true;
            hang(line, s, false, false);
            break;
        case Kind::Code:
            if (!bare.starts_with("// ")) return;
            s.prefix = line.substr(0, indent_of(line));
            comment(line, indent_of(line), "/", s);
            break;
        case Kind::Ini:
            if (bare.empty() || (bare[0] != '#' && bare[0] != ';')) return;
            [[fallthrough]];
        default:
            // The comments of the many kinds of file that have no colours here.
            if (const size_t at = indent_of(line); bare.starts_with("# ") || bare.starts_with("// ") || kind == Kind::Ini) {
                s.prefix = line.substr(0, at);
                comment(line, at, bare[0] == '/' ? "/" : bare[0] == ';' ? ";" : "#", s);
            } else if (bare.starts_with("|") || bare.starts_with("#!")) {
                return;
            } else {
                hang(line, s, true);
            }
        }
        use(l, s);
    });
    return out;
}

}  // namespace stc::hardwrap
