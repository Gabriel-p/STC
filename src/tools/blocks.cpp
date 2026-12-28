#include "tools/blocks.hpp"

#include <algorithm>
#include <cstdint>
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

// Pairs of brackets and quotes. `inner` are the bytes between the signs and
// `outer` those with them. Two of one family never cross: one holds the other,
// or they are apart.
constexpr size_t kFamilies = 3;
struct Pair {
    Range inner, outer;
    size_t family = 0;  // LaTeX: 1 for maths between dollars, 2 for sections.
};

struct Scan {
    std::vector<Pair> pairs;           // As they end in the text.
    std::vector<bool> within;          // Python: lines that start inside a string or brackets.
};

// Python's strings, comments and brackets.
Scan scan_python(const Rows &rows) {
    const std::string_view t = rows.text;
    Scan out;
    out.within.assign(rows.count(), false);
    std::vector<size_t> open;
    size_t line = 0;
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
            if (closed) out.pairs.push_back({{begin, j}, {head, end}});
            pass(i, closed ? end : j, true);
            i = std::max(end, i + 1);
        } else if (c == '(' || c == '[' || c == '{') {
            open.push_back(i++);
        } else if (c == ')' || c == ']' || c == '}') {
            if (!open.empty()) {
                const size_t a = open.back();
                open.pop_back();
                out.pairs.push_back({{a + 1, i}, {a, i + 1}});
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
Scan scan_latex(const Rows &rows) {
    const std::string_view t = rows.text;
    Scan out;
    const auto offer = [&](size_t a, size_t inner_a, size_t inner_b, size_t b, size_t family = 0) {
        out.pairs.push_back({{inner_a, inner_b}, {a, b}, family});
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
            offer(headings.back().at, rows.next(rows.of(headings.back().at)), at, at, 2);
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
                offer(math, math + math_signs, i, i + signs, 1);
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
Scan scan_other(const Rows &rows) {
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
            out.pairs.push_back({{a + 1, i}, {a, i + 1}});
        } else if (c == '"' || c == '`') {
            const size_t j = t.find_first_of(c == '"' ? "\"\n" : "`\n", i + 1);
            if (j == std::string_view::npos || t[j] == '\n') continue;
            out.pairs.push_back({{i + 1, j}, {i, j + 1}});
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

// The same for all lines at once, for many places in one text. Counts by line.
struct Levels {
    static constexpr size_t kNone = SIZE_MAX;
    explicit Levels(const Statements &s);
    std::vector<bool> silent;
    std::vector<size_t> statement;  // The line where the string or the brackets around it began, or itself.
    std::vector<size_t> code;       // The last line up to it that starts a statement.
    std::vector<size_t> last_line;  // Of what starts there.
    // Of the lines that start a statement: its first decorator, the last line that
    // is further in, and the statement that this one is within.
    std::vector<size_t> top, block_end, head;
};

Levels::Levels(const Statements &s) {
    const size_t count = s.rows.count();
    silent.resize(count);
    for (auto *v : {&statement, &code, &last_line, &top, &block_end, &head}) v->assign(count, kNone);
    std::vector<int> indent(count, 0);
    std::vector<size_t> open;  // The statements around a line.
    size_t begun = 0, before = kNone, said = 0;  // `said`: the last line that is not silent.
    const auto close = [&](int level) {
        for (; !open.empty() && indent[open.back()] >= level; open.pop_back()) block_end[open.back()] = said;
    };
    for (size_t l = 0; l < count; ++l) {
        silent[l] = s.silent(l);
        if (!s.within[l]) begun = l;
        statement[l] = begun;
        if (s.starts(l)) {
            indent[l] = s.indent(l);
            close(indent[l]);
            head[l] = open.empty() ? kNone : open.back();
            open.push_back(l);
            // Decorators are right above it.
            const size_t up = l ? statement[l - 1] : kNone;
            top[l] = up != kNone && up == before && indent[up] == indent[l] && s.code(up)[0] == '@' ? top[up] : l;
            before = l;
        }
        code[l] = before;
        if (!silent[l]) said = l;
    }
    close(-1);
    for (size_t l = count; l-- > 0;) last_line[l] = l + 1 < count && s.within[l + 1] ? last_line[l + 1] : l;
}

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

// What is the same for every place of one text. The pairs are looked for once, and
// each place then climbs from the innermost one that holds it.
struct Expander::Text {
    Text(std::string_view text, Kind kind) : text(text), kind(kind), rows(text) {}

    struct Node {
        Range outer, inside;  // Inside: between the signs, or the lines between those of the two signs.
        size_t order;         // That of the scan, which decides between parts of one length.
        size_t up = kNone;    // The next pair around it, of the same family.
        bool has_inside = true;
    };
    struct Family {
        std::vector<Node> nodes;  // By their start, outer ones first.
        std::vector<size_t> by_end;  // And by their end, inner ones first.
    };
    struct Heading {
        size_t line, end, up = kNone;
        int level;
    };
    static constexpr size_t kNone = SIZE_MAX;

    std::string_view text;
    Kind kind;
    Rows rows;
    Family families[kFamilies];
    std::unique_ptr<const Levels> levels;   // Python.
    std::vector<size_t> above, below;       // Others: the first and the last line of the paragraph.
    std::vector<Heading> headings;          // Markdown.
    bool scanned = false;

    void look();
    void look_at_pairs(const Scan &scan);
    void look_at_headings();
};

void Expander::Text::look_at_pairs(const Scan &scan) {
    for (size_t i = 0; i < scan.pairs.size(); ++i) {
        const Pair &p = scan.pairs[i];
        if (p.outer.from == p.outer.to) continue;
        Node n{p.outer, p.inner, i};
        const size_t first = rows.of(p.inner.from), last = rows.of(p.inner.to);
        if (last > first && text.substr(p.inner.from, rows.end(first) - p.inner.from).find_first_not_of(" \t") == std::string_view::npos) {
            n.has_inside = last > first + 1;
            if (n.has_inside) n.inside = {rows.start[first + 1], rows.start[last]};
        }
        families[p.family].nodes.push_back(n);
    }
    for (Family &f : families) {
        std::sort(f.nodes.begin(), f.nodes.end(), [](const Node &a, const Node &b) {
            return a.outer.from != b.outer.from ? a.outer.from < b.outer.from : a.outer.to > b.outer.to;
        });
        for (size_t i = 1; i < f.nodes.size(); ++i) {
            size_t up = i - 1;
            while (up != kNone && f.nodes[up].outer.to < f.nodes[i].outer.to) up = f.nodes[up].up;
            // One that ends where this one starts is beside it.
            f.nodes[i].up = up;
        }
        f.by_end.resize(f.nodes.size());
        for (size_t i = 0; i < f.by_end.size(); ++i) f.by_end[i] = i;
        std::sort(f.by_end.begin(), f.by_end.end(), [&](size_t a, size_t b) {
            return f.nodes[a].outer.to != f.nodes[b].outer.to ? f.nodes[a].outer.to < f.nodes[b].outer.to : a > b;
        });
    }
}

void Expander::Text::look_at_headings() {
    const auto level = [&](size_t line) {
        const std::string_view r = rows.row(line);
        const size_t n = std::min(r.find_first_not_of('#'), r.size());
        return n && n <= 6 && (n == r.size() || blank(r[n])) ? static_cast<int>(n) : 0;
    };
    std::vector<size_t> open;
    bool in = false;
    for (size_t l = 0; l < rows.count(); ++l) {
        const bool fence = rows.row(l).starts_with("```") || rows.row(l).starts_with("~~~");
        const int n = in || fence ? 0 : level(l);
        if (fence) in = !in;
        if (!n) continue;
        while (!open.empty() && headings[open.back()].level >= n) {
            headings[open.back()].end = l - 1;
            open.pop_back();
        }
        headings.push_back({l, rows.count() - 1, open.empty() ? kNone : open.back(), n});
        open.push_back(headings.size() - 1);
    }
}

void Expander::Text::look() {
    if (scanned) return;
    scanned = true;
    const Scan scan = kind == Kind::Python ? scan_python(rows) : kind == Kind::LaTeX ? scan_latex(rows) : scan_other(rows);
    look_at_pairs(scan);
    if (kind == Kind::Python) {
        levels = std::make_unique<const Levels>(Statements(rows, scan.within));
        return;
    }
    const size_t count = rows.count();
    std::vector<bool> empty(count);
    for (size_t l = 0; l < count; ++l) empty[l] = rows.empty(l);
    above.resize(count);
    below.resize(count);
    for (size_t l = 0; l < count; ++l) above[l] = l && !empty[l - 1] ? above[l - 1] : l;
    for (size_t l = count; l-- > 0;) below[l] = l + 1 < count && !empty[l + 1] ? below[l + 1] : l;
    if (kind == Kind::Markdown) look_at_headings();
}

Expander::Expander(std::string_view text, Kind kind) : text(std::make_unique<Text>(text, kind)) {}
Expander::~Expander() = default;

Range Expander::expand(Range now) {
    Text &all = *this->text;
    const std::string_view text = all.text;
    const Kind kind = all.kind;
    now.to = std::min(now.to, text.size());
    now.from = std::min(now.from, now.to);
    Range best{0, text.size()};
    const auto offer = [&](size_t a, size_t b) {
        if (a > now.from || b < now.to || b - a <= now.to - now.from || b - a >= best.to - best.from) return false;
        best = {a, b};
        return true;
    };
    size_t a = now.from, b = now.to;
    while (a > 0 && word_char(text[a - 1])) --a;
    while (b < text.size() && word_char(text[b])) ++b;
    if (text.substr(now.from, now.to - now.from).find_first_of(" \t\n") == std::string_view::npos) {
        const std::string_view held = text.substr(now.from, now.to - now.from);
        // Nothing is shorter than a word around it. At the edge of one, brackets may be.
        const bool inside = held.empty() ? a < now.from && now.to < b : std::all_of(held.begin(), held.end(), word_char);
        if (offer(a, b) && inside) return best;
        if (kind == Kind::LaTeX && a > 0 && text[a - 1] == '\\' && offer(a - 1, b) && inside) return best;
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
    all.look();
    const Rows &rows = all.rows;
    // The shortest part of the pairs. Of two with one length, that of the scan's first.
    Range pair;
    size_t order = SIZE_MAX;
    const auto take = [&](Range r, size_t at) {
        if (r.from > now.from || r.to < now.to || r.to - r.from <= now.to - now.from) return;
        const size_t length = r.to - r.from, shortest = pair.to - pair.from;
        if (order != SIZE_MAX && (length > shortest || (length == shortest && at >= order))) return;
        pair = r;
        order = at;
    };
    for (const auto &f : all.families) {
        const auto climb = [&](size_t i) {
            for (; i != Text::kNone; i = f.nodes[i].up) {
                const auto &n = f.nodes[i];
                if (n.outer.to < now.to) continue;
                if (n.has_inside) take(n.inside, 2 * n.order);
                take(n.outer, 2 * n.order + 1);
            }
        };
        const auto after = std::upper_bound(f.nodes.begin(), f.nodes.end(), now.from, [](size_t at, const auto &n) { return at < n.outer.from; });
        if (after != f.nodes.begin()) climb(static_cast<size_t>(after - f.nodes.begin()) - 1);
        if (now.from != now.to) continue;
        // A caret is also at the end of what is before it.
        const auto ends = std::lower_bound(f.by_end.begin(), f.by_end.end(), now.to, [&](size_t i, size_t at) { return f.nodes[i].outer.to < at; });
        if (ends != f.by_end.end() && f.nodes[*ends].outer.to == now.to) climb(*ends);
    }
    if (order != SIZE_MAX) offer(pair.from, pair.to);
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
        const Levels &s = *all.levels;
        size_t line = s.statement[first];
        while (line < last && s.silent[line]) ++line;
        if (!s.silent[line]) offer_lines(line, s.last_line[line]);
        // A comment or a blank line belongs to the code above it.
        for (line = s.code[line]; line != Levels::kNone; line = s.head[line]) {
            offer_lines(s.top[line], s.block_end[line]);
            const size_t head = s.head[line];
            if (head == Levels::kNone) break;
            const size_t body = s.last_line[head] + 1;
            if (body <= s.block_end[head]) offer_lines(body, s.block_end[head]);
        }
    } else if (!rows.empty(first)) {
        offer_lines(all.above[first], all.below[last]);  // The paragraph.
    }
    if (kind == Kind::Markdown) {
        const auto next = std::upper_bound(all.headings.begin(), all.headings.end(), first, [](size_t line, const auto &h) { return line < h.line; });
        for (size_t i = next == all.headings.begin() ? Text::kNone : static_cast<size_t>(next - all.headings.begin()) - 1; i != Text::kNone; i = all.headings[i].up)
            offer_lines(all.headings[i].line, all.headings[i].end);
    }
    return best;
}

Range expand(std::string_view text, Range now, Kind kind) { return Expander(text, kind).expand(now); }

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
    const Scan scan = scan_python(rows);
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
