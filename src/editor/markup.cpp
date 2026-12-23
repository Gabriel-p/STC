#include "markup.hpp"

#include <string>

namespace stc::markup {
namespace {
constexpr std::string_view python_words =
    " and as assert async await break case class continue def del elif else except finally for from global if import in "
    "is lambda match nonlocal not or pass raise return try while with yield ";
constexpr std::string_view shell_words =
    " if then else elif fi for while do done case esac in function return export local end def ";
constexpr std::string_view brace_words =
    " auto break case catch class const continue default delete do else enum export extends for function fn func go if import "
    "in interface let match mut namespace new package private protected public return static struct switch template throw "
    "try type typedef typename use using var virtual void while int char bool float double long short unsigned ";
constexpr std::string_view constants = " None True False self cls true false null nil undefined this NULL nullptr ";
}  // namespace

Code code_of(std::string_view name) {
    std::string n;
    for (char c : name) n += static_cast<char>(c >= 'A' && c <= 'Z' ? c | 32 : c);
    auto among = [&](std::string_view list) { return !n.empty() && list.find(" " + n + " ") != std::string_view::npos; };
    if (among(" python py python3 pycon ipython ")) return Code::python;
    if (among(" bash sh shell zsh console yaml yml toml r ruby rb make makefile dockerfile perl cfg conf ")) return Code::hash;
    if (among(" c cpp c++ cc h hpp java js javascript ts typescript json go rust rs css php swift kotlin ")) return Code::slash;
    if (among(" latex tex matlab bibtex ")) return Code::percent;
    return Code::none;
}

// Code, by rules that fit most languages.
void code_line(const Line &l, Code code, unsigned &triple) {
    l.ink(0, l.size(), md_block);
    if (code == Code::none) return;
    const char comment = code == Code::percent ? '%' : code == Code::slash ? '/' : '#';
    const std::string_view words = code == Code::python ? python_words : code == Code::hash ? shell_words : brace_words;
    size_t i = 0;
    auto to_triple = [&](size_t from) {  // The end of the triple-quoted text, or of the line.
        const std::string_view mark = triple == 1 ? "\"\"\"" : "'''";
        const size_t end = l.text.find(mark, from);
        if (end == std::string_view::npos) return l.size();
        triple = 0;
        return end + 3;
    };
    if (triple) {
        i = to_triple(0);
        l.ink(0, i, md_code_string);
    }
    bool named = false;  // After def or class.
    while (i < l.size()) {
        const char c = l.text[i];
        if (c == comment && (c != '/' || l.at(i + 1) == '/') && (c != '#' || !i || blank(l.text[i - 1]) || code == Code::python)) {
            l.ink(i, l.size(), md_code_comment);
            return;
        }
        if (code == Code::python && (c == '"' || c == '\'') && l.at(i + 1) == c && l.at(i + 2) == c) {
            triple = c == '"' ? 1 : 2;
            const size_t end = to_triple(i + 3);
            l.ink(i, end, md_code_string);
            i = end;
            continue;
        }
        if ((c == '"' || c == '\'') && code != Code::percent && (c == '"' || !i || !word(l.text[i - 1]) || code == Code::python)) {
            size_t j = i + 1;
            while (j < l.size() && l.text[j] != c) j += l.text[j] == '\\' ? 2 : 1;
            if (j < l.size() || c == '"') {
                j = std::min(l.size(), j + 1);
                l.ink(i, j, md_code_string);
                i = j;
                continue;
            }
        }
        if (code == Code::percent && c == '\\') {
            size_t j = i + 1;
            while (j < l.size() && letter(l.text[j])) ++j;
            j = std::max(j, std::min(l.size(), i + 2));
            l.ink(i, j, md_code_word);
            i = j;
            continue;
        }
        if (digit(c)) {
            size_t j = i;
            while (j < l.size() && (word(l.text[j]) || l.text[j] == '.')) ++j;
            l.ink(i, j, md_code_number);
            i = j;
            continue;
        }
        if (word(c)) {
            size_t j = i;
            while (j < l.size() && word(l.text[j])) ++j;
            const std::string w = " " + std::string(l.text.substr(i, j - i)) + " ";
            if (named) l.ink(i, j, md_code_call);
            else if (code == Code::percent) {}
            else if (words.find(w) != std::string_view::npos) l.ink(i, j, md_code_word);
            else if (constants.find(w) != std::string_view::npos) l.ink(i, j, md_code_number);
            else if (l.at(j) == '(') l.ink(i, j, md_code_call);
            named = code == Code::python && (w == " def " || w == " class ");
            i = j;
            continue;
        }
        if (std::string_view("+-*/=<>!&|^~%@").find(c) != std::string_view::npos) l.ink(i, i + 1, md_code_operator);
        ++i;
    }
}

}  // namespace stc::markup
