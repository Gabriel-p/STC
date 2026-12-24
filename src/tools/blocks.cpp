#include "tools/blocks.hpp"

#include <algorithm>
#include <cstring>

namespace stc::blocks {
namespace {

bool word_char(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || (c & 0x80);
}
bool blank(char c) { return c == ' ' || c == '\t'; }
bool letter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }

// Where the lines of a text start.
struct Rows {
    explicit Rows(std::string_view text) : text(text) {
        start.push_back(0);
        for (size_t at = text.find('\n'); at != std::string_view::npos; at = text.find('\n', at + 1)) start.push_back(at + 1);
    }
    size_t count() const { return start.size(); }
    size_t of(size_t pos) const { return static_cast<size_t>(std::upper_bound(start.begin(), start.end(), pos) - start.begin()) - 1; }
    size_t next(size_t line) const { return line + 1 < start.size() ? start[line + 1] : text.size(); }
    size_t end(size_t line) const {  // Without the line end.
        size_t e = next(line);
        if (line + 1 < start.size()) --e;
        if (e > start[line] && text[e - 1] == '\r') --e;
        return e;
    }
    std::string_view row(size_t line) const { return text.substr(start[line], end(line) - start[line]); }
    bool empty(size_t line) const { return row(line).find_first_not_of(" \t\f") == std::string_view::npos; }

    std::string_view text;
    std::vector<size_t> start;
};

// Pairs that hold the range, of brackets and quotes. `inner` are the bytes
// between the signs and `outer` those with them.
struct Pair {
    Range inner, outer;
};

struct Scan {
    std::vector<Pair> pairs;           // Those that hold the range.
    std::vector<bool> within;          // Python: lines that start inside a string or brackets.
};

// Python's strings, comments and brackets.
Scan scan_python(const Rows &rows, Range now) {
    const std::string_view t = rows.text;
    Scan out;
    out.within.assign(rows.count(), false);
    std::vector<size_t> open;
    size_t line = 0;
    const auto holds = [&](size_t a, size_t b) { return a <= now.from && b >= now.to; };
    const auto pass = [&](size_t from, size_t to, bool inside) {  // Lines that start in (from, to].
        while (line + 1 < rows.count() && rows.start[line + 1] <= to) {
            ++line;
            if (rows.start[line] > from) out.within[line] = inside;
        }
    };
    for (size_t i = 0; i < t.size();) {
        const char c = t[i];
        if (c == '\n') {
            const bool joined = i && (t[i - 1] == '\\' || (t[i - 1] == '\r' && i > 1 && t[i - 2] == '\\'));
            pass(i, i + 1, !open.empty() || joined);
            ++i;
        } else if (c == '#') {
            i = std::min(t.find('\n', i), t.size());
        } else if (c == '\\') {
            i += i + 1 < t.size() && t[i + 1] != '\n' && t[i + 1] != '\r' ? 2 : 1;
        } else if (c == '"' || c == '\'') {
            size_t head = i;  // With the letters before it: rb"…".
            while (head > 0 && i - head < 3 && std::strchr("rRbBfFuUtT", t[head - 1])) --head;
            if (head > 0 && word_char(t[head - 1])) head = i;
            const bool triple = i + 2 < t.size() && t[i + 1] == c && t[i + 2] == c;
            const size_t signs = triple ? 3 : 1, begin = i + signs;
            size_t j = begin;
            for (; j < t.size(); ++j) {
                if (t[j] == '\\') {  // Also in a raw string it keeps a quote from ending it.
                    ++j;
                    if (j < t.size() && t[j] == '\r' && j + 1 < t.size() && t[j + 1] == '\n') ++j;
                } else if (!triple && t[j] == '\n') {
                    break;
                } else if (t[j] == c && (!triple || (j + 2 < t.size() && t[j + 1] == c && t[j + 2] == c))) {
                    break;
                }
            }
            j = std::min(j, t.size());
            const bool closed = j < t.size() && t[j] == c;
            const size_t end = closed ? j + signs : j;
            if (closed && holds(head, end)) out.pairs.push_back({{begin, j}, {head, end}});
            pass(i, closed ? end : j, true);
            i = std::max(end, i + 1);
        } else if (c == '(' || c == '[' || c == '{') {
            open.push_back(i++);
        } else if (c == ')' || c == ']' || c == '}') {
            if (!open.empty()) {
                const size_t a = open.back();
                open.pop_back();
                if (holds(a, i + 1)) out.pairs.push_back({{a + 1, i}, {a, i + 1}});
            }
            ++i;
        } else {
            ++i;
        }
    }
    return out;
}

int section_level(std::string_view name) {
    static constexpr std::string_view names[] = {"part", "chapter", "section", "subsection", "subsubsection", "paragraph", "subparagraph"};
    for (size_t i = 0; i < std::size(names); ++i)
        if (name == names[i]) return static_cast<int>(i);
    return -1;
}

// LaTeX: braces, brackets, maths and environments, and the sections.
Scan scan_latex(const Rows &rows, Range now) {
    const std::string_view t = rows.text;
    Scan out;
    const auto offer = [&](size_t a, size_t inner_a, size_t inner_b, size_t b) {
        if (a <= now.from && b >= now.to) out.pairs.push_back({{inner_a, inner_b}, {a, b}});
    };
    struct Open {
        char sign;
        size_t from, inner;
        std::string_view name;
    };
    std::vector<Open> open;
    struct Heading {
        int level;
        size_t at;
    };
    std::vector<Heading> headings;
    const auto end_sections = [&](int level, size_t at) {
        while (!headings.empty() && headings.back().level >= level) {
            offer(headings.back().at, rows.next(rows.of(headings.back().at)), at, at);
            headings.pop_back();
        }
    };
    size_t math = std::string_view::npos, math_signs = 0;
    for (size_t i = 0; i < t.size();) {
        const char c = t[i];
        if (c == '%') {
            i = std::min(t.find('\n', i), t.size());
        } else if (c == '\\') {
            size_t j = i + 1;
            while (j < t.size() && letter(t[j])) ++j;
            const std::string_view name = t.substr(i + 1, j - i - 1);
            if (name.empty()) {
                const char n = j < t.size() ? t[j] : '\0';
                if (n == '(' || n == '[') open.push_back({n == '(' ? 'p' : 'b', i, i + 2, {}});
                else if (n == ')' || n == ']') {
                    const char want = n == ')' ? 'p' : 'b';
                    if (!open.empty() && open.back().sign == want) {
                        offer(open.back().from, open.back().inner, i, i + 2);
                        open.pop_back();
                    }
                }
                i = std::min(j + 1, t.size());
                continue;
            }
            if (name == "begin" || name == "end") {
                const size_t a = t.find_first_not_of(" \t", j);
                const size_t z = a != std::string_view::npos && t[a] == '{' ? t.find_first_of("}\n", a) : std::string_view::npos;
                if (z != std::string_view::npos && t[z] == '}') {
                    const std::string_view env = t.substr(a + 1, z - a - 1);
                    if (name == "begin") {
                        open.push_back({'e', i, z + 1, env});
                        if (env.starts_with("verbatim") || env.starts_with("lstlisting") || env.starts_with("minted")) {
                            const size_t stop = t.find("\\end{" + std::string(env) + "}", z);
                            i = stop == std::string_view::npos ? t.size() : stop;
                            continue;
                        }
                    } else {
                        if (env == "document") end_sections(0, rows.start[rows.of(i)]);
                        size_t k = open.size();
                        while (k && !(open[k - 1].sign == 'e' && open[k - 1].name == env)) --k;
                        if (k) {
                            offer(open[k - 1].from, open[k - 1].inner, i, z + 1);
                            open.resize(k - 1);
                        }
                    }
                    i = z + 1;
                    continue;
                }
            }
            if (const int level = section_level(name); level >= 0) {
                const size_t at = rows.start[rows.of(i)];
                end_sections(level, at);
                headings.push_back({level, at});
            }
            i = std::max(j, i + 1);
        } else if (c == '{' || c == '[') {
            open.push_back({c, i, i + 1, {}});
            ++i;
        } else if (c == '}' || c == ']') {
            const char want = c == '}' ? '{' : '[';
            size_t k = open.size();
            // A bracket may stand alone, as in [0, 1).
            while (k && open[k - 1].sign == '[' && want == '{') --k;
            if (k && open[k - 1].sign == want) {
                offer(open[k - 1].from, open[k - 1].inner, i, i + 1);
                open.resize(k - 1);
            }
            ++i;
        } else if (c == '$') {
            const size_t signs = i + 1 < t.size() && t[i + 1] == '$' && (math == std::string_view::npos || math_signs == 2) ? 2 : 1;
            if (math == std::string_view::npos) {
                math = i;
                math_signs = signs;
            } else {
                offer(math, math + math_signs, i, i + signs);
                math = std::string_view::npos;
            }
            i += signs;
        } else if (c == '\n') {
            // Inline maths does not go past a blank line: the sign was a stray one.
            if (math != std::string_view::npos && i + 1 < t.size() && (t[i + 1] == '\n' || t[i + 1] == '\r')) math = std::string_view::npos;
            ++i;
        } else {
            ++i;
        }
    }
    end_sections(0, t.size());
    return out;
}

// Other texts: brackets, and quotes that close on their line.
Scan scan_other(const Rows &rows, Range now) {
    const std::string_view t = rows.text;
    Scan out;
    std::vector<size_t> open;
    for (size_t i = 0; i < t.size(); ++i) {
        const char c = t[i];
        if (c == '(' || c == '[' || c == '{') open.push_back(i);
        else if ((c == ')' || c == ']' || c == '}') && !open.empty()) {
            const char want = c == ')' ? '(' : c == ']' ? '[' : '{';
            size_t k = open.size();
            while (k && t[open[k - 1]] != want) --k;
            if (!k) continue;
            const size_t a = open[k - 1];
            open.resize(k - 1);
            if (a <= now.from && i + 1 >= now.to) out.pairs.push_back({{a + 1, i}, {a, i + 1}});
        } else if (c == '"' || c == '`') {
            const size_t j = t.find_first_of(c == '"' ? "\"\n" : "`\n", i + 1);
            if (j == std::string_view::npos || t[j] == '\n') continue;
            if (i <= now.from && j + 1 >= now.to) out.pairs.push_back({{i + 1, j}, {i, j + 1}});
            i = j;
        }
    }
    return out;
}

// The statements of a Python text: one line each, except for those that go on.
struct Statements {
    Statements(const Rows &rows, const std::vector<bool> &within) : rows(rows), within(within) {}
    const Rows &rows;
    const std::vector<bool> &within;

    int indent(size_t line) const {
        int n = 0;
        for (char c : rows.row(line)) {
            if (c == '\t') n = n / 8 * 8 + 8;
            else if (c == ' ') ++n;
            else break;
        }
        return n;
    }
    std::string_view code(size_t line) const {
        std::string_view r = rows.row(line);
        r.remove_prefix(std::min(r.find_first_not_of(" \t\f"), r.size()));
        return r;
    }
    // Lines that say nothing about the level: blank ones and comments.
    bool silent(size_t line) const { return !within[line] && (code(line).empty() || code(line)[0] == '#'); }
    bool starts(size_t line) const { return !within[line] && !silent(line); }
    size_t last_line(size_t line) const {  // Of the statement that starts there.
        while (line + 1 < rows.count() && within[line + 1]) ++line;
        return line;
    }
    size_t block_end(size_t line) const {  // With the lines that are further in.
        const int level = indent(line);
        size_t end = last_line(line);
        for (size_t l = end + 1; l < rows.count(); ++l) {
            if (silent(l)) continue;
            if (!within[l] && indent(l) <= level) break;
            end = l;
        }
        return end;
    }
    size_t with_decorators(size_t line) const {
        size_t top = line;
        for (size_t l = line; l-- > 0;) {
            if (within[l]) continue;
            if (silent(l) || indent(l) != indent(line) || code(l)[0] != '@') break;
            top = l;
        }
        return top;
    }
};

bool clause(std::string_view code) {
    for (std::string_view word : {"else", "elif", "except", "finally"})
        if (code.starts_with(word) && (code.size() == word.size() || !word_char(code[word.size()]))) return true;
    return false;
}

}  // namespace

std::string_view lines_of(std::string_view text, Lines lines) {
    const Rows rows(text);
    if (lines.first >= rows.count()) return {};
    return text.substr(rows.start[lines.first], rows.end(std::min(lines.last, rows.count() - 1)) - rows.start[lines.first]);
}

Range expand(std::string_view text, Range now, Kind kind) {
    now.to = std::min(now.to, text.size());
    now.from = std::min(now.from, now.to);
    Range best{0, text.size()};
    const auto offer = [&](size_t a, size_t b) {
        if (a <= now.from && b >= now.to && b - a > now.to - now.from && b - a < best.to - best.from) best = {a, b};
    };
    const Rows rows(text);
    size_t a = now.from, b = now.to;
    while (a > 0 && word_char(text[a - 1])) --a;
    while (b < text.size() && word_char(text[b])) ++b;
    if (text.substr(now.from, now.to - now.from).find_first_of(" \t\n") == std::string_view::npos) {
        offer(a, b);
        if (kind == Kind::LaTeX && a > 0 && text[a - 1] == '\\') offer(a - 1, b);
        // A name with its dots: self.model.fit.
        if (kind == Kind::Python && b > a) {
            size_t p = a, q = b;
            while (p > 1 && text[p - 1] == '.' && word_char(text[p - 2]))
                for (--p; p > 0 && word_char(text[p - 1]);) --p;
            while (q + 1 < text.size() && text[q] == '.' && word_char(text[q + 1]))
                for (++q; q < text.size() && word_char(text[q]);) ++q;
            offer(p, q);
        }
    }
    const Scan scan = kind == Kind::Python ? scan_python(rows, now) : kind == Kind::LaTeX ? scan_latex(rows, now) : scan_other(rows, now);
    for (const Pair &p : scan.pairs) {
        // Of a pair over several lines, the lines between those of the two signs.
        const size_t first = rows.of(p.inner.from), last = rows.of(p.inner.to);
        const bool lines = last > first && text.substr(p.inner.from, rows.end(first) - p.inner.from).find_first_not_of(" \t") == std::string_view::npos;
        if (lines && last > first + 1) offer(rows.start[first + 1], rows.start[last]);
        if (!lines) offer(p.inner.from, p.inner.to);
        offer(p.outer.from, p.outer.to);
    }
    // The line without its indentation, and then all of it.
    const size_t first = rows.of(now.from);
    size_t last = rows.of(now.to);
    if (last > first && now.to == rows.start[last]) --last;
    size_t code = rows.start[first];
    while (code < rows.end(first) && blank(text[code])) ++code;
    offer(code, rows.end(last));
    offer(rows.start[first], rows.next(last));
    const auto offer_lines = [&](size_t from, size_t to) { offer(rows.start[from], rows.next(to)); };
    if (kind == Kind::Python) {
        const Statements s(rows, scan.within);
        size_t line = first;
        while (line > 0 && scan.within[line]) --line;
        while (line < last && s.silent(line)) ++line;
        if (!s.silent(line)) offer_lines(line, s.last_line(line));
        // A comment or a blank line belongs to the code above it.
        while (line > 0 && !s.starts(line)) --line;
        if (s.starts(line)) offer_lines(s.with_decorators(line), s.block_end(line));
        for (int level = s.starts(line) ? s.indent(line) : 0; level > 0;) {
            size_t head = line;
            while (head > 0 && (!s.starts(head) || s.indent(head) >= level)) --head;
            if (!s.starts(head) || s.indent(head) >= level) break;
            const size_t end = s.block_end(head), body = s.last_line(head) + 1;
            if (body <= end) offer_lines(body, end);
            offer_lines(s.with_decorators(head), end);
            level = s.indent(head);
            line = head;
        }
    } else if (!rows.empty(first)) {
        size_t top = first, bottom = last;  // The paragraph.
        while (top > 0 && !rows.empty(top - 1)) --top;
        while (bottom + 1 < rows.count() && !rows.empty(bottom + 1)) ++bottom;
        offer_lines(top, bottom);
    }
    if (kind == Kind::Markdown) {
        const auto level = [&](size_t line) {
            const std::string_view r = rows.row(line);
            const size_t n = std::min(r.find_first_not_of('#'), r.size());
            return n && n <= 6 && (n == r.size() || blank(r[n])) ? static_cast<int>(n) : 0;
        };
        std::vector<bool> fenced(rows.count(), false);
        for (size_t l = 0, in = 0; l < rows.count(); ++l) {
            const bool fence = rows.row(l).starts_with("```") || rows.row(l).starts_with("~~~");
            fenced[l] = in || fence;
            if (fence) in = !in;
        }
        int below = 7;
        for (size_t l = first + 1; l-- > 0;) {
            const int n = fenced[l] ? 0 : level(l);
            if (!n || n >= below) continue;
            below = n;
            size_t end = l;
            while (end + 1 < rows.count() && (fenced[end + 1] || !level(end + 1) || level(end + 1) > n)) ++end;
            offer_lines(l, end);
        }
    }
    return best;
}

std::optional<Lines> cell_at(std::string_view python, size_t line) {
    const Rows rows(python);
    const auto opens = [&](size_t l) {
        std::string_view r = rows.row(l);
        r.remove_prefix(std::min(r.find_first_not_of(" \t"), r.size()));
        if (!r.starts_with('#')) return false;
        r.remove_prefix(1);
        r.remove_prefix(std::min(r.find_first_not_of(" \t"), r.size()));
        return r.starts_with("%%") || r.starts_with("In[");
    };
    std::vector<size_t> marks;
    for (size_t l = 0; l < rows.count(); ++l)
        if (opens(l)) marks.push_back(l);
    if (marks.empty()) return {};
    line = std::min(line, rows.count() - 1);
    const auto after = std::upper_bound(marks.begin(), marks.end(), line);
    return Lines{after == marks.begin() ? 0 : *(after - 1), after == marks.end() ? rows.count() - 1 : *after - 1};
}

std::optional<Lines> statement_at(std::string_view python, size_t line) {
    const Rows rows(python);
    const Scan scan = scan_python(rows, {0, 0});
    const Statements s(rows, scan.within);
    const auto outer = [&](size_t l) { return s.starts(l) && s.indent(l) == 0; };
    line = std::min(line, rows.count() - 1);
    // From a blank line or a comment, the code below it, unless it is within a block.
    size_t from = line;
    while (from + 1 < rows.count() && s.silent(from)) ++from;
    if (s.silent(from)) return {};
    size_t top = from;
    while (top > 0 && (!outer(top) || clause(s.code(top)))) --top;
    if (!outer(top)) return {};
    size_t def = top;
    while (def + 1 < rows.count() && s.code(def).starts_with('@')) {
        def = s.last_line(def) + 1;
        while (def + 1 < rows.count() && s.silent(def)) ++def;
    }
    size_t end = s.block_end(std::min(def, rows.count() - 1));
    for (size_t l = end + 1; l < rows.count(); ++l) {
        if (s.silent(l)) continue;
        if (!outer(l) || !clause(s.code(l))) break;
        end = s.block_end(l);
        l = end;
    }
    return Lines{s.with_decorators(top), end};
}

std::string reindent(std::string_view text, const Indent &in) {
    const Rows rows(text);
    const int tab = std::max(1, in.tab);
    const auto columns = [&](std::string_view r, size_t &code) {
        int n = 0;
        for (code = 0; code < r.size() && blank(r[code]); ++code) n = r[code] == '\t' ? n / tab * tab + tab : n + 1;
        return n;
    };
    size_t code = 0, first = 0;
    while (first + 1 < rows.count() && rows.empty(first)) ++first;  // Blank lines above it go.
    int own = columns(rows.row(first), code), least = -1;
    for (size_t l = first + 1; l < rows.count(); ++l) {
        if (rows.empty(l)) continue;
        const int n = columns(rows.row(l), code);
        least = least < 0 ? n : std::min(least, n);
    }
    // Copied from its first letter on, a first line has lost its indentation: the
    // rest tells where it was.
    int base = own;
    if (least >= 0 && own == 0 && least > 0) {
        std::string_view head = rows.row(first);
        head = head.substr(0, std::min(head.find('#'), head.size()));
        while (!head.empty() && blank(head.back())) head.remove_suffix(1);
        const bool deeper = !head.empty() && std::strchr(":([{", head.back());
        base = deeper ? std::max(0, least - std::max(1, in.width)) : least;
    }
    const auto indentation = [&](int n) {
        n = std::max(0, n);
        return in.tabs ? std::string(static_cast<size_t>(n / tab), '\t') + std::string(static_cast<size_t>(n % tab), ' ')
                       : std::string(static_cast<size_t>(n), ' ');
    };
    std::string out;
    for (size_t l = first; l < rows.count(); ++l) {
        const std::string_view r = rows.row(l);
        const int n = columns(r, code);
        if (l > first && code < r.size()) out += indentation(in.target + n - base);
        out += r.substr(code);
        if (l + 1 < rows.count()) out += text.substr(rows.end(l), rows.next(l) - rows.end(l));
    }
    return out;
}

}  // namespace stc::blocks
