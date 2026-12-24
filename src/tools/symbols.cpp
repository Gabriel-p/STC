#include "tools/symbols.hpp"

#include <algorithm>

namespace stc::symbols {
namespace {
bool letter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
bool name_char(char c) { return letter(c) || (c >= '0' && c <= '9') || c == '_' || (c & 0x80); }

void python(std::string_view row, size_t line, std::vector<Symbol> &out, std::vector<std::pair<size_t, std::string>> &around) {
    const size_t indent = row.find_first_not_of(" \t");
    if (indent == std::string_view::npos) return;
    size_t at = indent;
    const auto word = [&](std::string_view w) {
        if (row.compare(at, w.size(), w) != 0 || at + w.size() >= row.size() || (row[at + w.size()] != ' ' && row[at + w.size()] != '\t')) return false;
        at = row.find_first_not_of(" \t", at + w.size());
        return at != std::string_view::npos;
    };
    if (row[at] != 'a' && row[at] != 'd' && row[at] != 'c') return;
    if (row[at] == 'a' && !word("async")) return;
    const bool type = at != std::string_view::npos && row[at] == 'c';
    if (at == std::string_view::npos || !word(type ? "class" : "def")) return;
    size_t end = at;
    while (end < row.size() && name_char(row[end])) ++end;
    if (end == at) return;
    while (!around.empty() && around.back().first >= indent) around.pop_back();
    Symbol s;
    s.name = row.substr(at, end - at);
    s.what = type ? "class" : "def";
    for (const auto &[depth, name] : around) s.within += (s.within.empty() ? "" : ".") + name;
    s.line = line;
    s.column = at;
    around.emplace_back(indent, s.name);
    out.push_back(std::move(s));
}

void latex(std::string_view row, size_t line, std::vector<Symbol> &out) {
    static constexpr std::string_view names[] = {"part", "chapter", "section", "subsection", "subsubsection", "paragraph", "subparagraph", "label"};
    for (size_t i = row.find_first_of("\\%"); i != std::string_view::npos; i = row.find_first_of("\\%", i)) {
        if (row[i] == '%') return;
        size_t j = i + 1;
        while (j < row.size() && letter(row[j])) ++j;
        const std::string_view command = row.substr(i + 1, j - i - 1);
        const size_t start = i;
        i = j == start + 1 ? j + 1 : j;
        if (std::find(std::begin(names), std::end(names), command) == std::end(names)) {
            if (i >= row.size()) return;
            continue;
        }
        if (j < row.size() && row[j] == '*') ++j;
        if (j < row.size() && row[j] == '[') j = std::min(row.find(']', j), row.size() - 1) + 1;
        if (j >= row.size() || row[j] != '{') continue;
        // To the brace that closes it: titles have commands and maths.
        size_t depth = 0, end = j;
        for (; end < row.size(); ++end) {
            if (row[end] == '\\') ++end;
            else if (row[end] == '{') ++depth;
            else if (row[end] == '}' && --depth == 0) break;
        }
        end = std::min(end, row.size());
        if (end <= j + 1) continue;
        out.push_back({std::string(row.substr(j + 1, end - j - 1)), std::string(command), {}, line, start});
        i = j;
    }
}

void bibtex(std::string_view row, size_t line, std::vector<Symbol> &out) {
    if (row.empty() || row[0] != '@') return;
    size_t j = 1;
    while (j < row.size() && letter(row[j])) ++j;
    std::string type(row.substr(1, j - 1));
    for (char &c : type) c = static_cast<char>(c >= 'A' && c <= 'Z' ? c | 32 : c);
    if (type.empty() || type == "comment" || type == "string" || type == "preamble") return;
    j = std::min(row.find_first_not_of(" \t", j), row.size());
    if (j >= row.size() || (row[j] != '{' && row[j] != '(')) return;
    const size_t a = row.find_first_not_of(" \t", j + 1);
    if (a == std::string_view::npos) return;
    const size_t z = std::min(row.find_first_of(", \t", a), row.size());
    if (z > a) out.push_back({std::string(row.substr(a, z - a)), type, {}, line, a});
}
}  // namespace

Kind kind_of(std::string_view path) {
    if (path.ends_with(".py") || path.ends_with(".pyi") || path.ends_with(".pyw")) return Kind::Python;
    if (path.ends_with(".tex") || path.ends_with(".ltx")) return Kind::LaTeX;
    if (path.ends_with(".bib")) return Kind::BibTeX;
    return Kind::None;
}

std::vector<Symbol> find(std::string_view text, Kind kind) {
    std::vector<Symbol> out;
    if (kind == Kind::None) return out;
    std::vector<std::pair<size_t, std::string>> around;
    size_t line = 0;
    for (size_t from = 0; from < text.size(); ++line) {
        size_t end = std::min(text.find('\n', from), text.size());
        std::string_view row = text.substr(from, end - from);
        if (!row.empty() && row.back() == '\r') row.remove_suffix(1);
        if (kind == Kind::Python) python(row, line, out, around);
        else if (kind == Kind::LaTeX) latex(row, line, out);
        else bibtex(row, line, out);
        from = end + 1;
    }
    return out;
}

}  // namespace stc::symbols
