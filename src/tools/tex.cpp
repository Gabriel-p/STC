#include "tools/tex.hpp"
#include "tools/prose.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <set>

namespace stc::tex {

namespace {

bool is_letter(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

std::string_view trim(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.remove_suffix(1);
    return s;
}

bool starts_with(std::string_view s, std::string_view prefix) {
    return s.substr(0, prefix.size()) == prefix;
}

std::string lower(std::string_view s) {
    std::string out(s);
    for (auto &c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

// Reads a balanced group opening at text[i] (a `{` or `[`), returning its contents
// and moving i past it. Returns false if the group does not close on this line.
bool group(std::string_view text, size_t &i, char open, char close, std::string &out) {
    if (i >= text.size() || text[i] != open) return false;
    int depth = 0;
    for (size_t j = i; j < text.size(); ++j) {
        if (text[j] == '\\') {
            ++j;
            continue;
        }
        if (text[j] == open) ++depth;
        else if (text[j] == close && --depth == 0) {
            out.assign(text.substr(i + 1, j - i - 1));
            i = j + 1;
            return true;
        }
    }
    return false;
}

void skip_spaces(std::string_view text, size_t &i) {
    while (i < text.size() && (text[i] == ' ' || text[i] == '\t')) ++i;
}

std::vector<std::string> split_list(const std::string &s) {
    std::vector<std::string> out;
    size_t start = 0;
    while (start <= s.size()) {
        size_t comma = s.find(',', start);
        if (comma == std::string::npos) comma = s.size();
        const auto item = trim(std::string_view(s).substr(start, comma - start));
        if (!item.empty()) out.emplace_back(item);
        start = comma + 1;
    }
    return out;
}

std::string unquote(std::string s) {
    s = std::string(trim(s));
    if (s.size() >= 2 && s.front() == '"' && s.back() == '"') s = s.substr(1, s.size() - 2);
    return s;
}

}  // namespace

std::string_view strip_comment(std::string_view line) {
    for (size_t i = 0; i < line.size(); ++i) {
        if (line[i] == '\\') {
            ++i;  // \% is a literal percent sign.
        } else if (line[i] == '%') {
            return line.substr(0, i);
        }
    }
    return line;
}

FileFacts scan(std::string_view text) {
    FileFacts facts;
    size_t line_no = 0;
    size_t pos = 0;
    while (pos <= text.size()) {
        size_t end = text.find('\n', pos);
        if (end == std::string_view::npos) end = text.size();
        const std::string_view raw = text.substr(pos, end - pos);
        // Magic comments: % !TEX root = main.tex
        if (line_no < 50) {
            std::string_view t = trim(raw);
            if (!t.empty() && t[0] == '%') {
                t.remove_prefix(1);
                t = trim(t);
                if (!t.empty() && t[0] == '!') {
                    t.remove_prefix(1);
                    t = trim(t);
                    const std::string head = lower(t.substr(0, std::min<size_t>(t.size(), 16)));
                    if (starts_with(head, "tex ")) {
                        t.remove_prefix(4);
                        t = trim(t);
                        const auto eq = t.find('=');
                        if (eq != std::string_view::npos) {
                            const std::string key = lower(trim(t.substr(0, eq)));
                            const std::string value(trim(t.substr(eq + 1)));
                            if (key == "root") facts.magic_root = value;
                            else if (key == "program" || key == "ts-program") facts.magic_program = lower(value);
                        }
                    }
                }
            }
        }
        const std::string_view code = strip_comment(raw);
        for (size_t i = 0; i < code.size(); ++i) {
            if (code[i] != '\\') continue;
            size_t j = i + 1;
            while (j < code.size() && is_letter(code[j])) ++j;
            if (j == i + 1) {
                ++i;  // A control symbol such as \\ or \%.
                continue;
            }
            const std::string_view name = code.substr(i + 1, j - i - 1);
            size_t k = j;
            if (k < code.size() && code[k] == '*') ++k;
            std::string option, arg, arg2;
            skip_spaces(code, k);
            if (k < code.size() && code[k] == '[') group(code, k, '[', ']', option);
            skip_spaces(code, k);
            const bool braced = group(code, k, '{', '}', arg);
            auto add_include = [&](IncludeKind kind, std::string n) {
                n = unquote(n);
                if (!n.empty()) facts.includes.push_back({kind, n, line_no});
            };
            if (name == "documentclass") {
                facts.document = true;
            } else if (name == "input" || name == "include" || name == "subfile") {
                const IncludeKind kind = name == "input" ? IncludeKind::Input
                                         : name == "include" ? IncludeKind::Include : IncludeKind::Subfile;
                if (braced) {
                    add_include(kind, arg);
                } else if (name == "input" && j < code.size() && code[j] == ' ') {
                    // \input file, without braces: the name runs to the next space.
                    size_t s = j;
                    skip_spaces(code, s);
                    size_t e = s;
                    while (e < code.size() && code[e] != ' ' && code[e] != '\t' && code[e] != '\\' && code[e] != '}') ++e;
                    add_include(kind, std::string(code.substr(s, e - s)));
                }
            } else if (name == "import" || name == "subimport" || name == "inputfrom" || name == "subinputfrom" ||
                       name == "includefrom" || name == "subincludefrom") {
                skip_spaces(code, k);
                if (braced && group(code, k, '{', '}', arg2)) {
                    std::string dir = unquote(arg);
                    if (!dir.empty() && dir.back() != '/') dir += '/';
                    add_include(IncludeKind::Import, dir + unquote(arg2));
                }
            } else if (name == "bibliography" && braced) {
                for (auto &b : split_list(arg)) facts.bibliographies.push_back(b);
            } else if (name == "addbibresource" && braced) {
                facts.bibliographies.push_back(unquote(arg));
            } else if (name == "usepackage" && braced) {
                for (const auto &package : split_list(arg)) {
                    if (package != "biblatex") continue;
                    facts.biblatex = true;
                    facts.bib_backend = "biber";
                    for (const auto &o : split_list(option)) {
                        const auto eq = o.find('=');
                        if (eq != std::string::npos && trim(std::string_view(o).substr(0, eq)) == "backend")
                            facts.bib_backend = std::string(trim(std::string_view(o).substr(eq + 1)));
                    }
                }
            } else if (name == "label" && braced) {
                std::string context(trim(raw));
                if (context.size() > 80) context = context.substr(0, 80) + "…";
                facts.labels.push_back({std::string(trim(arg)), line_no, context});
            } else if ((name == "newenvironment" || name == "renewenvironment" || name == "newtheorem") && braced) {
                facts.environments.emplace_back(trim(arg));
            }
            i = j - 1;
        }
        ++line_no;
        pos = end + 1;
    }
    return facts;
}

std::vector<std::string> loaded_packages(std::string_view text) {
    static constexpr std::pair<std::string_view, const char *> commands[] = {
        {"usepackage", ".sty"}, {"RequirePackage", ".sty"}, {"RequirePackageWithOptions", ".sty"},
        {"documentclass", ".cls"}, {"LoadClass", ".cls"}, {"LoadClassWithOptions", ".cls"}};
    std::string code;  // Their arguments may go on in the next lines.
    for (size_t pos = 0; pos < text.size();) {
        const size_t end = std::min(text.find('\n', pos), text.size());
        code += strip_comment(text.substr(pos, end - pos));
        code += ' ';
        pos = end + 1;
    }
    std::vector<std::string> out;
    for (size_t at = 0; (at = code.find('\\', at)) != std::string::npos;) {
        size_t end = ++at;
        while (end < code.size() && is_letter(code[end])) ++end;
        const std::string_view name = std::string_view(code).substr(at, end - at);
        if (name.empty()) ++at;  // "\\\\" is a control symbol.
        const auto *command = std::find_if(std::begin(commands), std::end(commands), [&](const auto &c) { return c.first == name; });
        if (command == std::end(commands)) continue;
        std::string option, names;
        skip_spaces(code, end);
        if (end < code.size() && code[end] == '[') group(code, end, '[', ']', option);
        skip_spaces(code, end);
        if (!group(code, end, '{', '}', names)) continue;
        for (const auto &n : split_list(names)) out.push_back(n + command->second);
        at = end;
    }
    return out;
}

std::vector<BibEntry> scan_bib(std::string_view text) {
    std::vector<BibEntry> out;
    size_t line = 0, counted = 0;
    size_t i = 0;
    auto line_at = [&](size_t at) {
        line += static_cast<size_t>(std::count(text.begin() + counted, text.begin() + at, '\n'));
        counted = at;
        return line;
    };
    while ((i = text.find('@', i)) != std::string_view::npos) {
        size_t j = i + 1;
        while (j < text.size() && (is_letter(text[j]))) ++j;
        const std::string type = lower(text.substr(i + 1, j - i - 1));
        size_t k = j;
        while (k < text.size() && std::isspace(static_cast<unsigned char>(text[k]))) ++k;
        if (type.empty() || k >= text.size() || (text[k] != '{' && text[k] != '(')) {
            i = j;
            continue;
        }
        const char close = text[k] == '{' ? '}' : ')';
        if (type == "comment" || type == "preamble" || type == "string") {
            i = k + 1;
            continue;
        }
        size_t key_start = k + 1;
        while (key_start < text.size() && std::isspace(static_cast<unsigned char>(text[key_start]))) ++key_start;
        size_t key_end = key_start;
        while (key_end < text.size() && text[key_end] != ',' && text[key_end] != close &&
               !std::isspace(static_cast<unsigned char>(text[key_end])))
            ++key_end;
        BibEntry e;
        e.type = type;
        e.key = std::string(text.substr(key_start, key_end - key_start));
        e.line = line_at(i);
        // Fields up to the matching close.
        int depth = 1;
        size_t end = k + 1;
        for (; end < text.size() && depth > 0; ++end) {
            if (text[end] == '{' || (close == ')' && text[end] == '(')) ++depth;
            else if (text[end] == '}' || (close == ')' && text[end] == ')')) --depth;
        }
        const std::string_view body = text.substr(key_end, end - key_end);
        auto field = [&](const char *want) -> std::string {
            // name = {value} or "value" or bare value.
            size_t p = 0;
            while (p < body.size()) {
                size_t q = body.find_first_of("=", p);
                if (q == std::string_view::npos) break;
                size_t s = q;
                while (s > 0 && std::isspace(static_cast<unsigned char>(body[s - 1]))) --s;
                size_t b = s;
                while (b > 0 && (std::isalnum(static_cast<unsigned char>(body[b - 1])) || body[b - 1] == '_' || body[b - 1] == '-')) --b;
                const std::string fname = lower(body.substr(b, s - b));
                size_t v = q + 1;
                while (v < body.size() && std::isspace(static_cast<unsigned char>(body[v]))) ++v;
                std::string value;
                size_t next = v;
                if (v < body.size() && (body[v] == '{' || body[v] == '"')) {
                    const char open = body[v];
                    int d = 0;
                    size_t w = v;
                    for (; w < body.size(); ++w) {
                        if (open == '{') {
                            if (body[w] == '{') ++d;
                            else if (body[w] == '}' && --d == 0) break;
                        } else if (w > v && body[w] == '"' && body[w - 1] != '\\') {
                            break;
                        }
                    }
                    value = std::string(body.substr(v + 1, w > v ? w - v - 1 : 0));
                    next = w + 1;
                } else {
                    size_t w = v;
                    while (w < body.size() && body[w] != ',' && body[w] != '\n') ++w;
                    value = std::string(trim(body.substr(v, w - v)));
                    next = w;
                }
                if (fname == want) {
                    // Readable text: drop braces and squeeze spaces.
                    std::string clean;
                    for (char c : value) {
                        if (c == '{' || c == '}') continue;
                        if (c == '\n' || c == '\t' || c == '\r') c = ' ';
                        if (c == ' ' && !clean.empty() && clean.back() == ' ') continue;
                        clean += c;
                    }
                    return std::string(trim(clean));
                }
                p = next;
            }
            return {};
        };
        e.author = field("author");
        e.title = field("title");
        e.year = field("year");
        if (e.year.empty()) e.year = field("date").substr(0, 4);
        if (!e.key.empty()) out.push_back(std::move(e));
        i = end;
    }
    return out;
}

std::vector<fs::path> include_candidates(const Include &inc, const fs::path &including_dir, const fs::path &root_dir) {
    std::vector<fs::path> names;
    const fs::path name = inc.name;
    const std::string ext = name.extension().string();
    if (ext != ".tex" && ext != ".ltx") names.push_back(fs::path(inc.name + ".tex"));
    names.push_back(name);
    std::vector<fs::path> dirs;
    switch (inc.kind) {
    case IncludeKind::Input:
    case IncludeKind::Include:
        dirs = {root_dir, including_dir};
        break;
    case IncludeKind::Subfile:
        dirs = {including_dir};
        break;
    case IncludeKind::Import:
        dirs = {including_dir, root_dir};
        break;
    }
    std::vector<fs::path> out;
    for (const auto &n : names) {
        if (n.is_absolute()) {
            out.push_back(n.lexically_normal());
            continue;
        }
        for (const auto &d : dirs) {
            fs::path p = (d / n).lexically_normal();
            if (std::find(out.begin(), out.end(), p) == out.end()) out.push_back(p);
        }
    }
    return out;
}

Graph include_graph(const fs::path &root, const std::function<std::optional<std::string>(const fs::path &)> &read) {
    Graph graph;
    const fs::path root_dir = root.parent_path();
    std::set<fs::path> seen, stack;
    std::function<void(const fs::path &, const std::string &)> visit = [&](const fs::path &file, const std::string &text) {
        if (graph.files.size() >= 5000) return;
        seen.insert(file);
        stack.insert(file);
        graph.files.push_back(file);
        for (const auto &inc : scan(text).includes) {
            bool found = false;
            for (const auto &candidate : include_candidates(inc, file.parent_path(), root_dir)) {
                if (stack.count(candidate)) {
                    graph.cycle = true;
                    found = true;
                    break;
                }
                if (seen.count(candidate)) {
                    found = true;
                    break;
                }
                if (auto t = read(candidate)) {
                    found = true;
                    visit(candidate, *t);
                    break;
                }
            }
            if (!found) graph.missing.push_back(inc.name);
        }
        stack.erase(file);
    };
    const fs::path start = root.lexically_normal();
    if (auto text = read(start)) visit(start, *text);
    return graph;
}

// ── Logs ────────────────────────────────────────────────────────────────

namespace {

const char *kExtensions[] = {".tex", ".sty", ".cls", ".cfg", ".def", ".clo", ".fd", ".aux", ".bbl", ".ltx",
                             ".toc", ".lof", ".lot", ".out", ".nav", ".snm", ".bcf", ".ind", ".gls", ".lbx",
                             ".cbx", ".bbx", ".dbx", ".ldf", ".dict", ".mkii", ".code.tex", ".fdd", ".map"};

bool delimiter(char c) {
    return c == ' ' || c == ')' || c == '(' || c == '[' || c == '{' || c == '<' || c == '\n' || c == '\r';
}

// A file name right after "(" in a TeX log, or empty. Names may contain spaces,
// so the shortest prefix that ends in a known extension and a delimiter wins.
std::string file_after_paren(std::string_view s, size_t start, size_t &end) {
    if (start < s.size() && s[start] == '"') {
        const auto q = s.find('"', start + 1);
        if (q == std::string_view::npos) return {};
        end = q + 1;
        return std::string(s.substr(start + 1, q - start - 1));
    }
    if (start >= s.size()) return {};
    const char first = s[start];
    if (!(first == '.' || first == '/' || std::isalnum(static_cast<unsigned char>(first)) || first == '_')) return {};
    for (size_t i = start; i < s.size(); ++i) {
        if (s[i] == '(' || s[i] == ')') return {};
        for (const char *ext : kExtensions) {
            const size_t n = std::char_traits<char>::length(ext);
            if (s.compare(i, n, ext) == 0 && (i + n == s.size() || delimiter(s[i + n]))) {
                end = i + n;
                return std::string(s.substr(start, i + n - start));
            }
        }
    }
    return {};
}

std::string clean_path(std::string f) {
    while (starts_with(f, "./")) f = f.substr(2);
    return f;
}

// The number a text starts with, or 0 for none or one no file has lines for.
int leading_number(std::string_view s) {
    int n = 0;
    return std::from_chars(s.data(), s.data() + s.size(), n).ec == std::errc() ? std::max(n, 0) : 0;
}

int number_after(std::string_view s, std::string_view marker) {
    const auto at = s.rfind(marker);
    return at == std::string_view::npos ? 0 : leading_number(s.substr(at + marker.size()));
}

}  // namespace

std::vector<Problem> parse_log(std::string_view log) {
    std::vector<std::string_view> lines;
    for (size_t pos = 0; pos <= log.size();) {
        size_t end = log.find('\n', pos);
        if (end == std::string_view::npos) end = log.size();
        std::string_view l = log.substr(pos, end - pos);
        if (!l.empty() && l.back() == '\r') l.remove_suffix(1);
        lines.push_back(l);
        pos = end + 1;
    }
    std::vector<Problem> out;
    std::vector<std::string> stack;  // Open files; empty entries are other parentheses.
    // The file closed most recently, until another opens or a problem is reported.
    // A paragraph that ends a chapter is broken after the chapter closes, so its
    // box warnings point into the closed file.
    std::string just_closed;
    auto current = [&]() -> std::string {
        for (auto it = stack.rbegin(); it != stack.rend(); ++it)
            if (!it->empty()) return clean_path(*it);
        return {};
    };
    auto track = [&](std::string_view l) {
        for (size_t i = 0; i < l.size(); ++i) {
            if (l[i] == '(') {
                size_t end = i + 1;
                std::string f = file_after_paren(l, i + 1, end);
                if (!f.empty()) {
                    i = end - 1;
                    just_closed.clear();
                }
                stack.push_back(std::move(f));
            } else if (l[i] == ')') {
                if (!stack.empty()) {
                    if (!stack.back().empty()) just_closed = clean_path(stack.back());
                    stack.pop_back();
                }
            }
        }
    };
    for (size_t n = 0; n < lines.size(); ++n) {
        const std::string_view l = lines[n];
        // file:line: message (from -file-line-error).
        bool handled = false;
        for (size_t c = l.find(':'); c != std::string_view::npos && c > 0; c = l.find(':', c + 1)) {
            size_t d = c + 1;
            while (d < l.size() && std::isdigit(static_cast<unsigned char>(l[d]))) ++d;
            if (d == c + 1 || d + 1 >= l.size() || l[d] != ':' || l[d + 1] != ' ') continue;
            const std::string_view file = l.substr(0, c);
            if (file.find('.') == std::string_view::npos && file.find('/') == std::string_view::npos) break;
            if (file.find(' ') != std::string_view::npos && !starts_with(file, "./") && !starts_with(file, "/")) break;
            Problem p;
            p.file = clean_path(std::string(file));
            p.line = leading_number(l.substr(c + 1));
            p.severity = 1;
            p.message = std::string(l.substr(d + 2));
            // The explanation runs to the next blank line.
            size_t m = n + 1;
            for (; m < lines.size() && !lines[m].empty() && m < n + 8; ++m) {
                if (!p.context.empty()) p.context += '\n';
                p.context += std::string(lines[m]);
            }
            out.push_back(std::move(p));
            just_closed.clear();
            n = m - 1;
            handled = true;
            break;
        }
        if (handled) continue;
        if (starts_with(l, "! ")) {
            just_closed.clear();
            Problem p;
            p.file = current();
            p.severity = 1;
            p.message = std::string(l.substr(2));
            size_t m = n + 1;
            for (; m < lines.size() && !lines[m].empty() && m < n + 8; ++m) {
                if (starts_with(lines[m], "l.")) p.line = number_after(lines[m], "l.");
                if (!p.context.empty()) p.context += '\n';
                p.context += std::string(lines[m]);
            }
            out.push_back(std::move(p));
            n = m - 1;
            continue;
        }
        // Warnings: LaTeX, package and class warnings, with continuation lines.
        auto warn = l.find("Warning: ");
        size_t warn_length = 9;
        if (starts_with(l, "pdfTeX warning")) {
            // pdfTeX warning (ext4): destination with the same identifier …
            warn = l.find(": ");
            warn_length = 2;
        }
        if (warn != std::string_view::npos &&
            (starts_with(l, "LaTeX ") || starts_with(l, "Package ") || starts_with(l, "Class ") || starts_with(l, "pdfTeX "))) {
            just_closed.clear();
            std::string message(l.substr(warn + warn_length));
            std::string continuation;  // "(name)" prefix of package continuation lines.
            if (starts_with(l, "Package ") || starts_with(l, "Class ")) {
                const auto space = l.find(' ', 8);
                const auto name = l.substr(l.find(' ') + 1, space - l.find(' ') - 1);
                continuation = "(" + std::string(name) + ")";
            } else if (starts_with(l, "LaTeX Font ")) {
                continuation = "(Font)";
            }
            size_t m = n + 1;
            for (; m < lines.size() && !lines[m].empty() && m < n + 8; ++m) {
                std::string_view next = lines[m];
                if (!continuation.empty()) {
                    if (!starts_with(next, continuation)) break;
                    next.remove_prefix(continuation.size());
                } else if (next.find("Warning: ") != std::string_view::npos || starts_with(next, "(") ||
                           starts_with(next, "[")) {
                    break;
                }
                message += " " + std::string(trim(next));
            }
            Problem p;
            p.file = current();
            p.severity = l.find("Font Warning") != std::string_view::npos ? 3 : 2;
            p.line = number_after(message, "input line ");
            if (message.size() > 1 && message.back() == '.' && p.line) message.pop_back();
            p.message = std::move(message);
            out.push_back(std::move(p));
            n = m - 1;
            continue;
        }
        if (starts_with(l, "Overfull \\") || starts_with(l, "Underfull \\")) {
            Problem p;
            p.file = just_closed.empty() ? current() : just_closed;
            just_closed.clear();
            p.severity = 3;
            p.message = std::string(l);
            p.line = number_after(l, "at lines ");
            if (!p.line) p.line = number_after(l, "at line ");
            out.push_back(std::move(p));
            // The box contents follow until a blank line; they quote the document's text.
            size_t m = n + 1;
            while (m < lines.size() && !lines[m].empty() && m < n + 20) ++m;
            n = m;
            continue;
        }
        track(l);
    }
    return out;
}

std::vector<Problem> parse_blg(std::string_view blg) {
    std::vector<Problem> out;
    std::string previous;
    for (size_t pos = 0; pos <= blg.size();) {
        size_t end = blg.find('\n', pos);
        if (end == std::string_view::npos) end = blg.size();
        std::string_view l = blg.substr(pos, end - pos);
        pos = end + 1;
        if (!l.empty() && l.back() == '\r') l.remove_suffix(1);
        // Biber: "[123] Utils.pm:209> WARN - text"
        for (const auto &[tag, severity] : {std::pair{"> ERROR - ", 1}, std::pair{"> WARN - ", 2}}) {
            const auto at = l.find(tag);
            if (at != std::string_view::npos) {
                Problem p;
                p.severity = severity;
                p.message = std::string(l.substr(at + std::char_traits<char>::length(tag)));
                out.push_back(std::move(p));
            }
        }
        const auto dashes = l.find("---line ");
        const auto dash2 = dashes == std::string_view::npos ? l.find("--line ") : std::string_view::npos;
        const auto at = dashes != std::string_view::npos ? dashes : dash2;
        if (at != std::string_view::npos) {
            const std::string_view rest = l.substr(at + (dashes != std::string_view::npos ? 8 : 7));
            int line = 0;
            size_t i = 0;
            while (i < rest.size() && std::isdigit(static_cast<unsigned char>(rest[i]))) line = line * 10 + (rest[i++] - '0');
            const auto of = rest.find(" of file ");
            const std::string file = of == std::string_view::npos ? "" : std::string(trim(rest.substr(of + 9)));
            if (file.size() > 4 && file.substr(file.size() - 4) == ".bst") {
                previous.clear();
                continue;  // A line of the style file, reported with the warning before it.
            }
            Problem p;
            p.file = file;
            p.line = line;
            std::string message(trim(l.substr(0, at)));
            if (message.empty() || message == "while executing") message = previous;
            p.message = message.empty() ? "BibTeX error" : message;
            p.severity = 1;
            out.push_back(std::move(p));
            previous.clear();
            continue;
        }
        if (starts_with(l, "Warning--")) {
            Problem p;
            p.severity = 2;
            p.message = std::string(l.substr(9));
            out.push_back(std::move(p));
        } else if (starts_with(l, "I couldn't open") || starts_with(l, "I found no")) {
            Problem p;
            p.severity = 1;
            p.message = std::string(trim(l));
            out.push_back(std::move(p));
        }
        previous = std::string(trim(l));
    }
    return out;
}

// ── Prose ───────────────────────────────────────────────────────────────

namespace {

// Commands whose mandatory arguments hold keys, names or code rather than prose,
// with the number of arguments to skip. -1 skips the rest of the line.
int skipped_arguments(std::string_view name) {
    static const std::pair<const char *, int> table[] = {
        {"cite", 1}, {"citep", 1}, {"citet", 1}, {"citealp", 1}, {"citealt", 1}, {"citeauthor", 1},
        {"citeyear", 1}, {"citeyearpar", 1}, {"parencite", 1}, {"Parencite", 1}, {"textcite", 1},
        {"Textcite", 1}, {"autocite", 1}, {"Autocite", 1}, {"footcite", 1}, {"smartcite", 1}, {"nocite", 1},
        {"Cite", 1}, {"fullcite", 1}, {"ref", 1}, {"eqref", 1}, {"pageref", 1}, {"autoref", 1}, {"cref", 1},
        {"Cref", 1}, {"crefrange", 2}, {"nameref", 1}, {"vref", 1}, {"label", 1}, {"input", 1}, {"include", 1},
        {"includeonly", 1}, {"subfile", 1}, {"import", 2}, {"subimport", 2}, {"includegraphics", 1},
        {"includepdf", 1}, {"graphicspath", 1}, {"usepackage", 1}, {"RequirePackage", 1}, {"documentclass", 1},
        {"bibliography", 1}, {"bibliographystyle", 1}, {"addbibresource", 1}, {"begin", 1}, {"end", 1},
        {"url", 1}, {"path", 1}, {"href", 1}, {"color", 1}, {"textcolor", 1}, {"pagecolor", 1},
        {"colorbox", 1}, {"pagestyle", 1}, {"thispagestyle", 1}, {"usetikzlibrary", 1}, {"hypersetup", 1},
        {"geometry", 1}, {"lstinputlisting", 1}, {"inputminted", 2}, {"mintinline", 1}, {"setlength", 2},
        {"addtolength", 2}, {"setcounter", 2}, {"addtocounter", 2}, {"stepcounter", 1}, {"vspace", 1},
        {"hspace", 1}, {"gls", 1}, {"Gls", 1}, {"glspl", 1}, {"Glspl", 1}, {"acrshort", 1}, {"acrlong", 1},
        {"acrfull", 1}, {"ac", 1}, {"acp", 1}, {"Ac", 1}, {"SI", 2}, {"si", 1}, {"num", 1}, {"qty", 2},
        {"unit", 1}, {"ensuremath", 1}, {"fontsize", 2}, {"selectlanguage", 1}, {"foreignlanguage", 1},
        {"newcommand", -1}, {"renewcommand", -1}, {"providecommand", -1}, {"newenvironment", -1},
        {"renewenvironment", -1}, {"DeclareMathOperator", -1}, {"def", -1}, {"let", -1}, {"newtheorem", -1},
        {"newcounter", -1}, {"definecolor", -1}, {"newlength", -1}, {"tikzset", -1}, {"pgfplotsset", -1},
    };
    for (const auto &[n, count] : table)
        if (name == n) return count;
    return 0;
}

}  // namespace

std::vector<Span> prose_words(std::string_view line, const std::vector<bool> &skip) {
    std::vector<Span> out;
    const size_t n = line.size();
    std::vector<bool> hidden(n, false);
    for (size_t i = 0; i < n && i < skip.size(); ++i) hidden[i] = skip[i];
    // Mark what is not prose, then collect the words in the rest.
    auto hide = [&](size_t from, size_t to) {
        for (size_t k = from; k < to && k < n; ++k) hidden[k] = true;
    };
    bool math = false;
    size_t math_start = 0;
    for (size_t i = 0; i < n; ++i) {
        const char c = line[i];
        if (c == '%') {
            hide(i, n);
            break;
        }
        if (c == '$' && skip.empty()) {
            if (math) hide(math_start, i + 1);
            else math_start = i;
            math = !math;
            continue;
        }
        if (c != '\\') continue;
        size_t j = i + 1;
        while (j < n && is_letter(line[j])) ++j;
        if (j == i + 1) {
            // A control symbol. Accents such as \'e join the word around them, which
            // is then left out rather than checked in pieces.
            const char sym = j < n ? line[j] : ' ';
            size_t end = std::min(n, j + 1);
            if (std::string_view("'`^\"~=.").find(sym) != std::string_view::npos) {
                size_t a = i, b = end;
                while (a > 0 && is_letter(line[a - 1])) --a;
                if (b < n && line[b] == '{') {
                    while (b < n && line[b] != '}') ++b;
                    if (b < n) ++b;
                }
                while (b < n && (is_letter(line[b]) || static_cast<unsigned char>(line[b]) >= 0x80)) ++b;
                hide(a, b);
                i = b - 1;
            } else {
                hide(i, end);
                i = end - 1;
            }
            continue;
        }
        const std::string_view name = line.substr(i + 1, j - i - 1);
        size_t k = j;
        if (name == "verb" || name == "lstinline") {
            if (k < n && line[k] == '*') ++k;
            if (k < n && line[k] == '{') {
                const auto close = line.find('}', k + 1);
                k = close == std::string_view::npos ? n : close + 1;
            } else if (k < n) {
                const auto close = line.find(line[k], k + 1);
                k = close == std::string_view::npos ? n : close + 1;
            }
            hide(i, k);
            i = k - 1;
            continue;
        }
        hide(i, j);
        int count = skipped_arguments(name);
        if (count < 0) {
            hide(i, n);
            break;
        }
        if (count > 0) {
            if (k < n && line[k] == '*') ++k;
            std::string ignored;
            while (k < n) {
                size_t m = k;
                skip_spaces(line, m);
                if (m < n && line[m] == '[') {
                    if (!group(line, m, '[', ']', ignored)) m = n;
                } else if (m < n && line[m] == '{' && count > 0) {
                    if (!group(line, m, '{', '}', ignored)) m = n;
                    --count;
                } else {
                    break;
                }
                k = m;
            }
            hide(j, k);
        }
        i = k - 1;
    }
    if (math) hide(math_start, n);
    prose::collect(line, hidden, 0, out);
    return out;
}

std::vector<bool> not_prose(std::string_view text) {
    std::vector<bool> out(text.size(), false);
    auto hide = [&](size_t from, size_t to) {
        for (size_t k = from; k < to && k < out.size(); ++k) out[k] = true;
    };
    // Past the text's end when a blank line or too much text comes first.
    constexpr size_t kFar = 20000;
    auto find_end = [&](size_t from, std::string_view close) {
        for (size_t i = from; i < text.size() && i - from < kFar; ++i) {
            if (text.substr(i, close.size()) == close) return i + close.size();
            if (text[i] == '\\') ++i;
            else if (text[i] == '\n' && i + 1 < text.size() && text[i + 1] == '\n') break;
        }
        return std::string_view::npos;
    };
    auto group_end = [&](size_t open, char close) {
        int depth = 0;
        for (size_t i = open; i < text.size() && i - open < kFar; ++i) {
            if (text[i] == '\\') ++i;
            else if (text[i] == '{' && text[open] == '{') ++depth;
            else if (text[i] == '[' && text[open] == '[') ++depth;
            else if (text[i] == close && !--depth) return i + 1;
        }
        return std::string_view::npos;
    };
    static const char *const hidden[] = {"equation", "align", "alignat", "flalign", "gather", "multline", "eqnarray", "math", "displaymath",
                                         "dmath", "minted", "comment", "Verbatim", "tikzpicture", "lstlisting", "verbatim", "alltt",
                                         "filecontents", "luacode", "pycode", "algorithmic"};
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '%') {
            const size_t end = std::min(text.find('\n', i), text.size());
            hide(i, end);
            i = end;
        } else if (text[i] == '$') {
            const bool twice = i + 1 < text.size() && text[i + 1] == '$';
            const size_t end = find_end(i + (twice ? 2 : 1), twice ? "$$" : "$");
            if (end == std::string_view::npos) continue;  // A stray one.
            hide(i, end);
            i = end - 1;
        } else if (text[i] == '\\' && i + 1 < text.size()) {
            const char next = text[i + 1];
            if (next == '(' || next == '[') {
                const size_t end = find_end(i + 2, next == '(' ? "\\)" : "\\]");
                if (end != std::string_view::npos) {
                    hide(i, end);
                    i = end - 1;
                } else {
                    ++i;
                }
                continue;
            }
            size_t j = i + 1;
            while (j < text.size() && is_letter(text[j])) ++j;
            if (j == i + 1) {
                ++i;
                continue;
            }
            const std::string_view name = text.substr(i + 1, j - i - 1);
            if (name == "verb" || name == "lstinline") {
                if (j < text.size() && text[j] == '*') ++j;
                if (j >= text.size()) break;
                const size_t end = text.find(text[j] == '{' ? '}' : text[j], j + 1);
                if (end < std::min(text.find('\n', j), text.size())) {
                    hide(i, end + 1);
                    i = end;
                }
                continue;
            }
            if (name == "begin" && j < text.size() && text[j] == '{') {
                const size_t close = text.find('}', j);
                if (close == std::string_view::npos) continue;
                const std::string env(text.substr(j + 1, close - j - 1));
                const std::string plain = env.ends_with("*") ? env.substr(0, env.size() - 1) : env;
                if (std::find(std::begin(hidden), std::end(hidden), plain) != std::end(hidden)) {
                    const size_t end = std::min(text.find("\\end{" + env + "}", close), text.size());
                    hide(i, end);
                    i = end ? end - 1 : end;
                } else {
                    i = close;
                }
                continue;
            }
            const int count = skipped_arguments(name);
            i = j - 1;
            if (!count) continue;
            // Arguments may go on in the next lines.
            if (j < text.size() && text[j] == '*') ++j;
            for (int left = count; j < text.size();) {
                size_t open = j;
                while (open < text.size() && (text[open] == ' ' || text[open] == '\t' || text[open] == '\n')) ++open;
                if (count < 0 && open < text.size() && text[open] != '[' && text[open] != '{') {
                    // \def\name#1{…}: up to the braces, if they are in this line.
                    const size_t brace = text.find('{', open);
                    if (left < -1 || brace > std::min(text.find('\n', open), text.size())) break;
                    open = brace;
                }
                if (open >= text.size() || (text[open] != '[' && (text[open] != '{' || !left))) break;
                const size_t end = group_end(open, text[open] == '[' ? ']' : '}');
                if (end == std::string_view::npos) break;
                if (text[open] == '{') --left;
                hide(j, end);
                j = end;
                i = j - 1;
            }
        }
    }
    return out;
}

std::string spell_language(std::string_view text) {
    for (int line = 0; line < 20 && !text.empty(); ++line) {
        const size_t end = std::min(text.find('\n'), text.size());
        const std::string_view l = text.substr(0, end);
        text.remove_prefix(std::min(end + 1, text.size()));
        std::string low(l);
        for (char &c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        const size_t at = low.find("!tex spellcheck"), equals = low.find('=', at);
        if (at == std::string::npos || equals == std::string::npos || low.find('%') > at) continue;
        if (const std::string_view value = trim(l.substr(equals + 1)); !value.empty()) return std::string(value);
    }
    return {};
}

}  // namespace stc::tex
