#include "tools/prose.hpp"
#include "editor/highlight.hpp"
#include "tools/tex.hpp"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <unordered_set>

namespace stc::prose {
namespace {

bool ascii_letter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
bool digit(char c) { return c >= '0' && c <= '9'; }
bool name_char(char c) { return ascii_letter(c) || digit(c) || c == '_' || static_cast<unsigned char>(c) >= 0x80; }
bool blank(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }

// Decodes one UTF-8 character at s[i], returning its length (1 for bad bytes).
size_t decode(std::string_view s, size_t i, uint32_t &cp) {
    const auto c = static_cast<unsigned char>(s[i]);
    size_t n = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 1;
    if (i + n > s.size()) n = 1;
    if (n == 1) {
        cp = c < 0x80 ? c : 0xFFFD;
        return 1;
    }
    cp = c & (0x7F >> n);
    for (size_t k = 1; k < n; ++k) {
        const auto d = static_cast<unsigned char>(s[i + k]);
        if ((d >> 6) != 2) {
            cp = 0xFFFD;
            return 1;
        }
        cp = (cp << 6) | (d & 0x3F);
    }
    return n;
}

bool letter(uint32_t cp) {
    if (cp < 0x80) return (cp >= 'a' && cp <= 'z') || (cp >= 'A' && cp <= 'Z');
    if (cp >= 0xC0 && cp <= 0x24F) return cp != 0xD7 && cp != 0xF7;
    return (cp >= 0x370 && cp <= 0x3FF && cp != 0x37E && cp != 0x387) || (cp >= 0x400 && cp <= 0x52F) ||
           (cp >= 0x1E00 && cp <= 0x1EFF);
}

using Mask = std::vector<bool>;

void set(Mask &mask, size_t from, size_t to, bool value) {
    for (size_t i = from; i < to && i < mask.size(); ++i) mask[i] = value;
}

size_t line_end(std::string_view text, size_t at) { return std::min(text.find('\n', at), text.size()); }

std::string_view trimmed(std::string_view s) {
    while (!s.empty() && blank(s.front())) s.remove_prefix(1);
    while (!s.empty() && blank(s.back())) s.remove_suffix(1);
    return s;
}

// Hides `code` within one line, whatever the number of backticks.
void hide_code_spans(std::string_view text, size_t from, size_t to, Mask &hidden) {
    for (size_t i = from; i < to; ++i) {
        if (text[i] != '`') continue;
        size_t n = 1;
        while (i + n < to && text[i + n] == '`') ++n;
        size_t end = i + n;
        for (; end < to; ++end) {
            if (text[end] != '`') continue;
            size_t m = 1;
            while (end + m < to && text[end + m] == '`') ++m;
            if (m == n) break;
            end += m - 1;
        }
        if (end >= to) {
            i += n - 1;
            continue;
        }
        set(hidden, i, end + n, true);
        i = end + n - 1;
    }
}

// Hides addresses, paths, file names, options and assignments.
void hide_tokens(std::string_view text, Mask &hidden, bool code) {
    for (size_t i = 0; i < text.size();) {
        while (i < text.size() && (blank(text[i]) || hidden[i])) ++i;
        size_t from = i;
        while (i < text.size() && !blank(text[i]) && !hidden[i]) ++i;
        size_t to = i;
        while (from < to && std::string_view("([{<\"'*").find(text[from]) != std::string_view::npos) ++from;
        while (to > from && std::string_view(")]}>\"'*.,;:!?").find(text[to - 1]) != std::string_view::npos) --to;
        const std::string_view t = text.substr(from, to - from);
        if (t.size() < 2) continue;
        bool name = t.find("://") != std::string_view::npos || t[0] == '$' || t.find('\\') != std::string_view::npos ||
                    (t[0] == '/' && name_char(t[1])) || t.starts_with("~/") || t.starts_with("./") || t.starts_with("../") ||
                    (t[0] == '-' && (ascii_letter(t[1]) || t[1] == '-') && t.find_first_not_of('-') != std::string_view::npos &&
                     (t.size() < 4 || t.substr(0, 3) != "---"));
        size_t slashes = 0;
        for (size_t k = 1; k + 1 < t.size() && !name; ++k) {
            const bool inside = name_char(t[k - 1]) && name_char(t[k + 1]);
            if (t[k] == '/' && ++slashes > 1) name = true;
            if (inside && (t[k] == '.' || t[k] == '@' || t[k] == '=' || (code && t[k] == '('))) name = true;
        }
        if (name) set(hidden, from, to, true);
        // A call in a comment: the name in front of the parenthesis.
        if (code && !name)
            if (const size_t open = t.find('('); open != std::string_view::npos && open && name_char(t[open - 1]) && t.substr(open) != "(s")
                set(hidden, from, from + open, true);
    }
}

// ── Markdown ────────────────────────────────────────────────────────────

Mask markdown(std::string_view text) {
    Mask hidden(text.size(), false);
    std::string_view fence;   // What closes the block of code this is in.
    bool front = false, math = false, list = false, was_blank = true, indented = false;
    size_t number = 0;
    for (size_t at = 0; at < text.size(); ++number) {
        const size_t end = line_end(text, at), start = at;
        at = end + 1;
        const std::string_view line = text.substr(start, end - start), bare = trimmed(line);
        const size_t indent = std::min(line.find_first_not_of(' '), line.size());
        if (!number && bare == "---") {
            front = true;
            set(hidden, start, end, true);
            continue;
        }
        if (front) {
            set(hidden, start, end, true);
            if (bare == "---" || bare == "...") front = false;
            continue;
        }
        if (!fence.empty()) {
            set(hidden, start, end, true);
            if (bare.starts_with(fence) && bare.find_first_not_of(fence[0]) == std::string_view::npos) fence = {};
            continue;
        }
        if (bare.starts_with("```") || bare.starts_with("~~~")) {
            const size_t n = std::min(bare.find_first_not_of(bare[0]), bare.size());
            if (bare.find('`', n) == std::string_view::npos || bare[0] == '~') {
                fence = bare.substr(0, n);
                set(hidden, start, end, true);
                continue;
            }
        }
        if (bare == "$$" || math) {
            set(hidden, start, end, true);
            if (bare.ends_with("$$")) math = !math;
            continue;
        }
        if (bare.empty()) {
            was_blank = true;
            continue;
        }
        // Indented code, which in a list is a paragraph of an item.
        const bool item = (std::string_view("-*+").find(bare[0]) != std::string_view::npos && bare.size() > 1 && bare[1] == ' ') ||
                          (digit(bare[0]) && bare.find_first_not_of("0123456789") < 4 &&
                           std::string_view(".)").find(bare[bare.find_first_not_of("0123456789")]) != std::string_view::npos);
        if (item) list = true;
        else if (!indent && was_blank) list = false;
        indented = !list && (line[0] == '\t' || indent >= 4) && (was_blank || indented);
        was_blank = false;
        if (indented) {
            set(hidden, start, end, true);
            continue;
        }
        hide_code_spans(text, start, end, hidden);
        for (size_t i = start; i < end; ++i) {
            if (hidden[i]) continue;
            const char c = text[i];
            if (c == '\\') {
                ++i;
            } else if (c == ']' && i + 1 < end && (text[i + 1] == '(' || text[i + 1] == '[')) {
                const char close = text[i + 1] == '(' ? ')' : ']';
                int depth = 0;
                size_t k = i + 1;
                for (; k < end; ++k) {
                    if (text[k] == text[i + 1]) ++depth;
                    if (text[k] == close && !--depth) break;
                }
                if (k < end) {
                    // The title of a link is prose.
                    const size_t title = std::min(text.find(" \"", i), text.size());
                    set(hidden, i, title < k ? title : k + 1, true);
                    i = k;
                }
            } else if (c == '[' && i == start + indent) {
                // [name]: address
                const size_t close = text.find("]:", i);
                if (close < end && text[i + 1] != '^') set(hidden, start, end, true);
            } else if (c == '<' && i + 1 < end && (ascii_letter(text[i + 1]) || text[i + 1] == '/' || text[i + 1] == '!')) {
                const size_t close = text.find('>', i);
                if (close < end) {
                    set(hidden, i, close + 1, true);
                    i = close;
                }
            } else if (c == '&') {
                size_t k = i + 1;
                while (k < end && (ascii_letter(text[k]) || digit(text[k]) || text[k] == '#')) ++k;
                if (k < end && text[k] == ';') set(hidden, i, k + 1, true);
            } else if (c == '$' && i + 1 < end && !blank(text[i + 1])) {
                const size_t from = i + (text[i + 1] == '$' ? 2 : 1);
                const size_t close = text.find('$', from);
                if (close < end && !blank(text[close - 1]) && !(close + 1 < end && digit(text[close + 1]))) {
                    set(hidden, i, close + 1, true);
                    i = close;
                }
            } else if (c == '{' && i + 1 < end && (text[i + 1] == '#' || text[i + 1] == '.' || text[i + 1] == '%' || text[i + 1] == '{')) {
                const size_t close = text.find('}', i);
                if (close < end) {
                    set(hidden, i, close + 1, true);
                    i = close;
                }
            }
        }
    }
    return hidden;
}

// ── reStructuredText ────────────────────────────────────────────────────

// What its highlighter shows as text.
Mask rst(std::string_view text) {
    Mask hidden(text.size(), true);
    std::string style(text.size(), '\0');
    uint32_t state = 0;
    for (size_t at = 0; at < text.size();) {
        const size_t end = std::min(line_end(text, at) + 1, text.size()), below = end < text.size() ? line_end(text, end) : end;
        state = style_rst(text.substr(at, end - at), text.substr(end, below - end), !at, state, &style[at]);
        const std::string_view line = trimmed(text.substr(at, end - at));
        const bool target = line.starts_with(".. ") || line.starts_with("__");
        bool named = false;  // The words of `a link`_ are text, those of link_ a name.
        for (size_t i = at; i < end; ++i) {
            const auto now = static_cast<unsigned char>(style[i]);
            if (now == md_link && (i == at || static_cast<unsigned char>(style[i - 1]) != md_link)) named = i > at && text[i - 1] != '`';
            hidden[i] = !(now == md_text || now == md_heading || now == md_strong || now == md_emphasis || (now == md_link && !target && !named));
        }
        at = end;
    }
    return hidden;
}

// ── Python ──────────────────────────────────────────────────────────────

// Comments that tools read, and code that was commented out.
bool is_code(std::string_view comment) {
    if (for_tools(comment)) return true;
    comment.remove_prefix(std::min(comment.find_first_not_of('#'), comment.size()));
    if (comment.starts_with(":")) return true;
    comment = trimmed(comment);
    for (const char *tool : {"import ", "from __", "def ", "class ", "return ", "print(", "elif ", "else:", "try:", "except:", "@", ">>>"})
        if (comment.starts_with(tool)) return true;
    if (comment.starts_with("from ") && comment.find(" import ") != std::string_view::npos) return true;
    for (const char *block : {"if ", "for ", "while ", "with ", "except "})
        if (comment.starts_with(block) && comment.ends_with(":") && comment.find_first_of("(=_[") != std::string_view::npos) return true;
    // name = value, or a call that is the whole line.
    size_t i = 0;
    while (i < comment.size() && (name_char(comment[i]) || std::string_view(".[], '\"").find(comment[i]) != std::string_view::npos)) {
        if (comment[i] == ' ' && i + 1 < comment.size() && !(comment[i + 1] == '=' || (i && comment[i - 1] == ','))) {
            // Two words in a row are not a name; an operator such as += may follow.
            return i + 2 < comment.size() && comment[i + 2] == '=' && std::string_view("+-*/|&%@:!<>").find(comment[i + 1]) != std::string_view::npos;
        }
        ++i;
    }
    if (i && i < comment.size() && comment[i] == '=') return true;
    return i && i < comment.size() && comment[i] == '(' && (comment.ends_with(")") || comment.ends_with(",") || comment.ends_with("("));
}

// Names of the language that comments use as words.
const std::unordered_set<std::string_view> &python_words() {
    // Never freed: a check may still run as STC ends.
    static const auto &names = *new std::unordered_set<std::string_view>{
        "args", "kwargs", "kwarg", "arg", "bool", "bools", "int", "ints", "str", "strs", "dict", "dicts", "tuple", "tuples", "elif", "init", "repr",
        "len", "enumerate", "iterable", "iterables", "iterator", "iterators", "callable", "callables", "async", "await", "coroutine", "coroutines",
        "awaitable", "boolean", "booleans", "docstring", "docstrings", "stdin", "stdout", "stderr", "namespace", "namespaces", "classmethod",
        "staticmethod", "isinstance", "getattr", "setattr", "hasattr", "bytearray", "frozenset", "asyncio", "numpy", "ndarray", "ndarrays",
        "dtype", "dtypes", "scipy", "matplotlib", "pandas", "dataframe", "dataframes", "pytest", "param", "params", "config", "configs", "subclass",
        "subclasses", "refactor", "todo", "fixme", "regex", "regexes", "filename", "filenames", "timestamp", "timestamps", "etc"};
    return names;
}

std::vector<Span> python(std::string_view text) {
    Mask hidden(text.size(), true);
    std::unordered_set<std::string_view> names;
    int depth = 0;
    bool statement = true;  // Nothing of this line's statement yet.
    auto docstring = [&](size_t from, size_t to) {
        set(hidden, from, to, false);
        for (size_t at = from; at < to;) {
            const size_t end = std::min(line_end(text, at), to);
            const std::string_view bare = trimmed(text.substr(at, end - at));
            if (bare.starts_with(">>>") || bare.starts_with("... ") || bare.starts_with(".. ")) set(hidden, at, end, true);
            else if (bare.starts_with(":")) {  // :param name: text
                const size_t open = text.find(':', at), close = text.find(':', open + 1);
                if (close < end) set(hidden, open, close + 1, true);
            }
            hide_code_spans(text, at, end, hidden);
            at = end + 1;
        }
    };
    for (size_t i = 0; i < text.size();) {
        const char c = text[i];
        if (c == '\n') {
            if (!depth) statement = true;
            ++i;
        } else if (c == '#') {
            const size_t end = line_end(text, i);
            const std::string_view comment = text.substr(i, end - i);
            if (!is_code(comment)) {
                set(hidden, i, end, false);
                hide_code_spans(text, i, end, hidden);
                // "# text  # noqa"
                if (const size_t tool = comment.find('#', 1); tool != std::string_view::npos && is_code(comment.substr(tool)))
                    set(hidden, i + tool, end, true);
            }
            i = end;
        } else if (c == '"' || c == '\'') {
            const bool triple = text.substr(i, 3) == std::string(3, c);
            const size_t from = i + (triple ? 3 : 1);
            size_t to = from;
            while (to < text.size()) {
                if (text[to] == '\\') to += 2;
                else if (triple ? text.substr(to, 3) == std::string(3, c) : text[to] == c || text[to] == '\n') break;
                else ++to;
            }
            to = std::min(to, text.size());
            if (statement && !depth) docstring(from, to);
            statement = false;
            i = to < text.size() && text[to] == '\n' ? to : std::min(text.size(), to + (triple ? 3 : 1));
        } else if (name_char(c)) {
            const size_t from = i;
            while (i < text.size() && name_char(text[i])) ++i;
            // The letters before a string, such as r and f, belong to it.
            const bool prefix = i < text.size() && (text[i] == '"' || text[i] == '\'') && i - from <= 2;
            if (!prefix) {
                statement = false;
                names.insert(text.substr(from, i - from));
            }
        } else {
            if (c == '(' || c == '[' || c == '{') ++depth;
            if ((c == ')' || c == ']' || c == '}') && depth) --depth;
            if (!blank(c)) statement = false;
            ++i;
        }
    }
    // Addresses and calls look the same in comments and code.
    hide_tokens(text, hidden, true);
    std::vector<Span> found;
    collect(text, hidden, 0, found);
    std::erase_if(found, [&](const Span &s) {
        const std::string_view word = text.substr(s.start, s.length);
        return names.count(word) || python_words().count(word);
    });
    return found;
}

}  // namespace

bool for_tools(std::string_view comment) {
    comment.remove_prefix(std::min(comment.find_first_not_of('#'), comment.size()));
    if (comment.starts_with("!")) return true;
    comment = trimmed(comment);
    for (const char *tool : {"noqa", "type:", "pragma:", "fmt:", "ruff:", "pylint:", "isort:", "pyright:", "mypy:", "nosec", "-*-", "vim:", "%%", "In["})
        if (comment.starts_with(tool)) return true;
    return false;
}

void collect(std::string_view text, const std::vector<bool> &hidden, size_t base, std::vector<Span> &out) {
    const size_t n = text.size();
    for (size_t i = 0; i < n;) {
        uint32_t cp = 0;
        size_t len = decode(text, i, cp);
        if (hidden[i] || !letter(cp)) {
            i += len;
            continue;
        }
        const size_t start = i;
        size_t end = i, count = 0;
        bool upper_inside = false, all_upper = true;
        while (i < n && !hidden[i]) {
            len = decode(text, i, cp);
            if (letter(cp)) {
                const bool up = cp >= 'A' && cp <= 'Z';
                if (up && count > 0) upper_inside = true;
                if (!up) all_upper = false;
                ++count;
                i += len;
                end = i;
                continue;
            }
            // An apostrophe between letters: don't, l’homme.
            if ((cp == '\'' || cp == 0x2019) && i + len < n) {
                uint32_t next = 0;
                decode(text, i + len, next);
                if (letter(next) && !hidden[i + len]) {
                    i += len;
                    continue;
                }
            }
            break;
        }
        const char before = start ? text[start - 1] : ' ', after = end < n ? text[end] : ' ';
        const bool tight = digit(before) || digit(after) || before == '_' || before == '@' || after == '_' || after == '@';
        if (count >= 2 && !tight && !all_upper && !upper_inside) out.push_back({base + start, end - start});
        if (i == start) ++i;
    }
}

std::vector<Span> words(std::string_view text, Kind kind) {
    if (kind == Kind::Python) return python(text);
    std::vector<Span> out;
    if (kind == Kind::LaTeX) {
        const Mask hidden = tex::not_prose(text);
        std::vector<bool> skip;
        for (size_t at = 0; at < text.size();) {
            const size_t end = line_end(text, at);
            skip.assign(hidden.begin() + static_cast<std::ptrdiff_t>(at), hidden.begin() + static_cast<std::ptrdiff_t>(end));
            if (end > at)
                for (const Span &s : tex::prose_words(text.substr(at, end - at), skip)) out.push_back({at + s.start, s.length});
            at = end + 1;
        }
        return out;
    }
    Mask hidden;
    if (kind == Kind::Markdown) {
        hidden = markdown(text);
    } else if (kind == Kind::Rst) {
        hidden = rst(text);
    } else {
        hidden.assign(text.size(), false);
        for (size_t at = 0; at < text.size();) {
            const size_t end = line_end(text, at);
            hide_code_spans(text, at, end, hidden);
            at = end + 1;
        }
    }
    hide_tokens(text, hidden, false);
    collect(text, hidden, 0, out);
    return out;
}

Span url_at(std::string_view line, size_t at) {
    static constexpr std::string_view starts[] = {"https://", "http://", "ftp://", "www."};
    const auto word = [](char c) { return g_ascii_isalnum(c) || c == '_'; };
    for (size_t i = 0; i <= at && i < line.size(); ++i) {
        if (i && word(line[i - 1])) continue;
        size_t scheme = 0;
        for (const auto s : starts)
            if (line.size() - i > s.size() && !g_ascii_strncasecmp(line.data() + i, s.data(), s.size())) {
                scheme = s.size();
                break;
            }
        if (!scheme || !g_ascii_isalnum(line[i + scheme])) continue;
        const char before = i ? line[i - 1] : '\0';
        size_t end = i + scheme;
        for (; end < line.size(); ++end) {
            const char c = line[end];
            const std::string_view rest = line.substr(end);
            if (static_cast<unsigned char>(c) <= ' ' || std::strchr("<>\"`{}|^", c) || (c == '\'' && before == '\'')) break;
            // Quotes of a text, and an ellipsis.
            if (rest.starts_with("\u201c") || rest.starts_with("\u201d") || rest.starts_with("\u2019") || rest.starts_with("\u00bb") ||
                rest.starts_with("\u00ab") || rest.starts_with("\u2026"))
                break;
            if (c == '\\') {  // LaTeX and Markdown write some signs with one.
                if (rest.size() < 2 || !std::strchr("%_#&~$", rest[1])) break;
                ++end;
            }
        }
        while (end > i + scheme) {
            const char last = line[end - 1];
            const std::string_view url = line.substr(i, end - i);
            const auto more = [&](char close, char open) {
                return last == close && std::count(url.begin(), url.end(), close) > std::count(url.begin(), url.end(), open);
            };
            if (!std::strchr(".,;:!?'*", last) && !more(')', '(') && !more(']', '[')) break;
            --end;
        }
        if (at < end) return {i, end - i};
        i = end - 1;
    }
    return {};
}

std::string url_target(std::string_view url) {
    std::string out;
    for (const char c : url)
        if (c != '\\') out += c;
    return url.size() > 4 && !g_ascii_strncasecmp(url.data(), "www.", 4) ? "http://" + out : out;
}

}  // namespace stc::prose
