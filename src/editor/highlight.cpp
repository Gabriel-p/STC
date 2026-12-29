#include "highlight.hpp"
#include "../tools/csv.hpp"

#include <algorithm>
#include <cstdint>
#include <cctype>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>
#include <ILexer.h>
#include <LexerModule.h>
#include <SciLexer.h>

extern const Lexilla::LexerModule lmCss;

namespace stc {
namespace {
using Scintilla::IDocument;
using Scintilla::ILexer5;

constexpr bool letter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
constexpr bool digit(char c) { return c >= '0' && c <= '9'; }
constexpr bool word(char c) { return letter(c) || digit(c) || c == '_' || (c & 0x80); }
constexpr bool blank(char c) { return c == ' ' || c == '\t'; }
constexpr bool line_end(char c) { return c == '\n' || c == '\r'; }

// Words separated by single spaces, with one at each end. Most words of a file
// are in no list: their first letter and length rule them out at once.
struct Words {
    std::string_view list;
    uint32_t lengths[128] = {};
    consteval Words(const char *text) : list(text) {
        for (size_t i = 1; i < list.size();) {
            const size_t end = list.find(' ', i);
            lengths[static_cast<unsigned char>(list[i])] |= 1u << ((end - i) & 31);
            i = end + 1;
        }
    }
};

bool in(const Words &words, std::string_view text) {
    if (text.empty() || (text[0] & 0x80) ||
        !(words.lengths[static_cast<unsigned char>(text[0])] >> (text.size() & 31) & 1)) return false;
    const std::string_view list = words.list;
    for (size_t at = list.find(text); at != std::string_view::npos; at = list.find(text, at + 1))
        if (at > 0 && list[at - 1] == ' ' && at + text.size() < list.size() && list[at + text.size()] == ' ') return true;
    return false;
}

constexpr Words statement_words =
    " def class import return while try with raise del global nonlocal pass ";
constexpr Words builtin_types =
    " bool bytearray bytes classmethod complex dict enumerate filter float frozenset int list map memoryview "
    "object property range reversed set slice staticmethod str super tuple type zip "
    "BaseException Exception ArithmeticError AssertionError AttributeError BlockingIOError BrokenPipeError "
    "BufferError BytesWarning ChildProcessError ConnectionAbortedError ConnectionError ConnectionRefusedError "
    "ConnectionResetError DeprecationWarning EOFError EnvironmentError FileExistsError FileNotFoundError "
    "FloatingPointError FutureWarning GeneratorExit IOError ImportError ImportWarning IndentationError IndexError "
    "InterruptedError IsADirectoryError KeyError KeyboardInterrupt LookupError MemoryError ModuleNotFoundError "
    "NameError NotADirectoryError NotImplementedError OSError OverflowError PendingDeprecationWarning "
    "PermissionError ProcessLookupError RecursionError ReferenceError ResourceWarning RuntimeError RuntimeWarning "
    "StopAsyncIteration StopIteration SyntaxError SyntaxWarning SystemError SystemExit TabError TimeoutError "
    "TypeError UnboundLocalError UnicodeDecodeError UnicodeEncodeError UnicodeError UnicodeTranslateError "
    "UnicodeWarning UserWarning ValueError Warning ZeroDivisionError ExceptionGroup BaseExceptionGroup ";
constexpr Words builtin_functions =
    " __import__ abs aiter all anext any ascii bin breakpoint callable chr compile delattr dir divmod eval exec "
    "exit format getattr globals hasattr hash help hex id input isinstance issubclass iter len locals max min "
    "next oct open ord pow print quit repr round setattr sorted sum vars ";

constexpr bool dunder(std::string_view w) {
    return w.size() > 4 && w.starts_with("__") && w.ends_with("__");
}

// The text one call to a lexer restyles, with the styles it wrote.
struct Span {
    std::string text, style;
    int before = 0;  // The document's style just before the text.
    size_t size() const { return text.size(); }
    char at(size_t i) const { return i < text.size() ? text[i] : '\0'; }
    size_t run(size_t i) const {  // One past the last byte with i's style.
        size_t j = i + 1;
        while (j < size() && style[j] == style[i]) ++j;
        return j;
    }
    void ink(size_t from, size_t to, int value) {
        for (size_t i = from; i < std::min(to, size()); ++i) style[i] = static_cast<char>(value);
    }
};

// ---------------------------------------------------------------- Python

enum class Bracket : unsigned { other, call, params, bases };

// What the next line needs to know about the ones above it.
struct Python {
    unsigned kinds = 0;       // The innermost brackets, two bits each.
    unsigned depth = 0;
    bool name = false;        // A parameter or keyword argument may start here.
    bool in_for = false;      // Between `for` and its `in`.
    bool joined = false;      // The line ended with a backslash.
    bool raw = false;         // Inside a raw triple-quoted string.
    bool def = false, cls = false;  // Waiting for the bracket of a def or class.

    Bracket kind() const { return depth ? static_cast<Bracket>(kinds & 3) : Bracket::other; }
    void open(Bracket k) {
        kinds = ((kinds << 2) | static_cast<unsigned>(k)) & 0xffff;
        ++depth;
        name = k != Bracket::other;
    }
    void close() {
        if (depth) --depth;
        kinds >>= 2;
        name = false;
    }
    uint32_t pack() const {
        return kinds | std::min(depth, 255u) << 16 | uint32_t(name) << 24 | uint32_t(in_for) << 25 |
               uint32_t(joined) << 26 | uint32_t(raw) << 27 | uint32_t(def) << 28 | uint32_t(cls) << 29;
    }
    static Python unpack(uint32_t v) {
        Python p;
        p.kinds = v & 0xffff;
        p.depth = (v >> 16) & 255;
        p.name = v >> 24 & 1;
        p.in_for = v >> 25 & 1;
        p.joined = v >> 26 & 1;
        p.raw = v >> 27 & 1;
        p.def = v >> 28 & 1;
        p.cls = v >> 29 & 1;
        return p;
    }
};

constexpr bool triple(int s) {
    return s == SCE_P_TRIPLE || s == SCE_P_TRIPLEDOUBLE || s == SCE_P_FTRIPLE || s == SCE_P_FTRIPLEDOUBLE;
}
constexpr bool formatted(int s) {
    return s == SCE_P_FSTRING || s == SCE_P_FCHARACTER || s == SCE_P_FTRIPLE || s == SCE_P_FTRIPLEDOUBLE;
}
constexpr bool string_style(int s) {
    return triple(s) || formatted(s) || s == SCE_P_STRING || s == SCE_P_CHARACTER || s == SCE_P_STRINGEOL;
}
constexpr bool docstring(int s) { return s == ink_docstring || s == ink_docstring_single; }

template <class Save>
void refine_python(Span &t, Python st, Save save) {
    // Strings that go on past an f-string field or a line end. -1 is none.
    int open = -1;
    bool doc = docstring(t.before);
    if (doc) open = t.before == ink_docstring ? SCE_P_TRIPLEDOUBLE : SCE_P_TRIPLE;
    else if (string_style(t.before) && t.before != SCE_P_STRINGEOL) open = t.before;
    bool start = st.depth == 0 && !st.joined && open < 0;  // At the start of a statement.
    bool lambda = false, after_dot = false, joined = false, decorator = false;
    unsigned lambda_depth = 0;

    auto next = [&](size_t i) {
        while (blank(t.at(i))) ++i;
        return i;
    };
    auto string_run = [&](size_t i, size_t end, int style) {
        size_t p = i;
        size_t q0 = i;
        while (q0 < end && letter(t.text[q0])) ++q0;
        const char quote = t.at(i), first = t.at(q0);
        const bool resumed = open == style || (formatted(style) && first != '"' && first != '\'');
        if (!resumed) {
            doc = start && (style == SCE_P_TRIPLE || style == SCE_P_TRIPLEDOUBLE);
            st.raw = false;
            while (p < end && letter(t.text[p])) {
                if ((t.text[p] | 32) == 'r') st.raw = true;
                ++p;
            }
            t.ink(i, p, doc ? ink_docstring : ink_storage);
            const size_t q = std::min(end, p + (triple(style) ? 3 : 1));
            t.ink(p, q, ink_mark);
            p = q;
        } else if (formatted(style)) {
            // Back from a field: `}`, or `!r` and `:format` up to it.
            if (quote == '!' || quote == ':') {
                while (p < end && t.text[p] != '}' && t.text[p] != '{') ++p;
                t.ink(i, p, ink_operator);
            }
            if (p < end && t.text[p] == '}') t.ink(p, p + 1, ink_bracket), ++p;
        }
        const char mark = !resumed ? first
                          : style == SCE_P_STRING || style == SCE_P_FSTRING || style == SCE_P_TRIPLEDOUBLE ||
                                  style == SCE_P_FTRIPLEDOUBLE ? '"'
                                                               : '\'';
        if (doc) t.ink(i, end, mark == '"' ? ink_docstring : ink_docstring_single);
        open = style;
        while (p < end) {
            const char c = t.text[p];
            if (c == '\\') {
                size_t n = 2;
                const char e = t.at(p + 1);
                if (e == 'x') n = 4;
                else if (e == 'u') n = 6;
                else if (e == 'U') n = 10;
                else if (e >= '0' && e <= '7')
                    while (n < 4 && t.at(p + n) >= '0' && t.at(p + n) <= '7') ++n;
                if (line_end(e)) n = 1;
                if (!st.raw && !doc) t.ink(p, std::min(end, p + n), ink_escape);
                p += std::max<size_t>(2, st.raw ? 2 : n);
                continue;
            }
            if (formatted(style) && (c == '{' || c == '}')) {
                if (t.at(p + 1) == c && p + 1 < end) {
                    t.ink(p, p + 2, ink_escape);
                    p += 2;
                    continue;
                }
                t.ink(p, p + 1, ink_bracket);
            } else if (c == mark && (!triple(style) || (t.at(p + 1) == mark && t.at(p + 2) == mark))) {
                const size_t n = triple(style) ? 3 : 1;
                if (!doc) t.ink(p, p + n, ink_mark);
                open = -1;
                doc = false;
                return p + n;  // A second string may follow in the same run.
            } else if (line_end(c) && !triple(style)) {
                open = -1;
                return p;
            }
            ++p;
        }
        return end;
    };

    for (size_t i = 0; i < t.size();) {
        const char c = t.text[i];
        const int style = static_cast<unsigned char>(t.style[i]);
        if (line_end(c)) {
            const bool last = c == '\n' || t.at(i + 1) != '\n';
            if (last) {
                if (string_style(style) && style != SCE_P_STRINGEOL) open = style;
                else if (!(open >= 0 && formatted(open) && triple(open))) open = -1;
                st.joined = joined;
                if (doc && open >= 0) t.ink(i, i + 1, open == SCE_P_TRIPLE ? ink_docstring_single : ink_docstring);
                if (st.depth == 0 && !joined && open < 0) {
                    start = true;
                    st.def = st.cls = st.in_for = lambda = false;
                }
                decorator = false;
                joined = false;
                save(i, st.pack());
            } else if (doc && open >= 0) {
                t.ink(i, i + 1, open == SCE_P_TRIPLE ? ink_docstring_single : ink_docstring);
            }
            ++i;
            continue;
        }
        if (string_style(style)) {
            size_t end = i;
            while (end < t.size() && static_cast<unsigned char>(t.style[end]) == style && !line_end(t.text[end])) ++end;
            i = std::max(i + 1, string_run(i, end, style));
            start = after_dot = false;
            continue;
        }
        const size_t end = t.run(i);
        switch (style) {
        case SCE_P_COMMENTLINE:
        case SCE_P_COMMENTBLOCK:
            i = end;
            while (i > 0 && line_end(t.text[i - 1])) --i;
            continue;
        case SCE_P_DECORATOR:
            t.ink(i, i + 1, ink_mark);
            t.ink(i + 1, end, ink_call);
            decorator = true;
            start = false;
            i = end;
            continue;
        case SCE_P_DEFNAME:
            if (dunder(std::string_view(t.text).substr(i, end - i))) t.ink(i, end, ink_builtin);
            st.def = true;
            i = end;
            continue;
        case SCE_P_CLASSNAME:
            st.cls = true;
            i = end;
            continue;
        case SCE_P_WORD: {
            const std::string_view w = std::string_view(t.text).substr(i, end - i);
            if (st.depth && in(statement_words, w)) st = Python{};  // An unclosed bracket above.
            if (w == "def" || w == "class" || w == "lambda" || w == "async" || w == "global" || w == "nonlocal") {
                t.ink(i, end, ink_storage);
                if (w == "lambda") {
                    lambda = true;
                    lambda_depth = st.depth;
                    st.name = true;
                }
            } else if (w == "and" || w == "or" || w == "not" || w == "is") {
                t.ink(i, end, ink_word_operator);
            } else if (w == "None" || w == "True" || w == "False") {
                t.ink(i, end, ink_constant);
            } else if (w == "for") {
                st.in_for = true;
            } else if (w == "in") {
                if (!st.in_for) t.ink(i, end, ink_word_operator);
                st.in_for = false;
            }
            if (w != "lambda") st.name = false;
            start = after_dot = false;
            i = end;
            continue;
        }
        case SCE_P_IDENTIFIER: {
            const std::string_view w = std::string_view(t.text).substr(i, end - i);
            const size_t n = next(end);
            const bool called = t.at(n) == '(', assigned = t.at(n) == '=' && t.at(n + 1) != '=';
            const bool own = w == "self" || w == "cls";
            const bool in_lambda = lambda && st.depth == lambda_depth;
            if (decorator && !st.depth) {
                t.ink(i, end, ink_call);
            } else if (st.kind() == Bracket::bases && !called && !assigned && t.at(n) != '.') {
                t.ink(i, end, ink_base);
            } else if (after_dot) {
                if (called) t.ink(i, end, dunder(w) ? ink_builtin : ink_call);
            } else if (own) {
                t.ink(i, end, ink_constant);
            } else if (st.name && (in_lambda || st.kind() == Bracket::params)) {
                t.ink(i, end, ink_parameter);
            } else if (st.name && assigned && st.depth) {
                t.ink(i, end, ink_parameter);
            } else if (in(builtin_types, w) && !assigned) {
                t.ink(i, end, ink_builtin);
            } else if (called) {
                t.ink(i, end, in(builtin_functions, w) || dunder(w) ? ink_builtin : ink_call);
            }
            st.name = start = after_dot = false;
            i = end;
            continue;
        }
        case SCE_P_NUMBER:
            st.name = start = after_dot = false;
            i = end;
            continue;
        case SCE_P_OPERATOR:
            after_dot = false;
            switch (c) {
            case '(':
            case '[':
            case '{': {
                Bracket kind = Bracket::other;
                if (c == '(') {
                    size_t p = i;
                    while (p > 0 && blank(t.text[p - 1])) --p;
                    const int prev = p ? static_cast<unsigned char>(t.style[p - 1]) : 0;
                    const char pc = p ? t.text[p - 1] : '\0';
                    if (st.def) kind = Bracket::params;
                    else if (st.cls) kind = Bracket::bases;
                    else if (pc == ')' || pc == ']' || prev == ink_call || prev == ink_builtin ||
                             prev == SCE_P_IDENTIFIER || prev == ink_constant) kind = Bracket::call;
                    st.def = st.cls = false;
                }
                st.open(kind);
                t.ink(i, i + 1, ink_bracket);
                break;
            }
            case ')':
            case ']':
            case '}':
                st.close();
                if (lambda && st.depth < lambda_depth) lambda = false;
                t.ink(i, i + 1, ink_bracket);
                break;
            case ':':
                if (t.at(i + 1) == '=') {
                    t.ink(i, i + 2, ink_operator);
                    ++i;
                    break;
                }
                if (lambda && st.depth == lambda_depth) lambda = false;
                st.name = false;
                t.ink(i, i + 1, ink_bracket);
                break;
            case ',':
                st.name = (lambda && st.depth == lambda_depth) || st.kind() != Bracket::other;
                t.ink(i, i + 1, ink_separator);
                break;
            case '.':
                after_dot = true;
                t.ink(i, i + 1, ink_separator);
                break;
            case ';':
                t.ink(i, i + 1, ink_separator);
                start = st.depth == 0;
                ++i;
                continue;
            case '*':
            case '/':
                break;  // `*args` and the bare markers leave a name to come.
            case '-':
                if (t.at(i + 1) == '>') {
                    t.ink(i, i + 2, ink_bracket);
                    ++i;
                }
                st.name = false;
                break;
            default:
                st.name = false;
            }
            start = false;
            ++i;
            continue;
        default:
            // Spaces, and a backslash that joins two lines.
            if (c == '\\' && line_end(t.at(i + 1))) joined = true;
            else if (!blank(c)) start = after_dot = false;
            ++i;
        }
    }
}

// ----------------------------------------------------------------- LaTeX

constexpr Words control_words =
    " documentclass usepackage input include includeonly RequirePackage LoadClass ";
constexpr Words storage_words =
    " begin end newcommand renewcommand providecommand newenvironment renewenvironment def let gdef edef "
    "DeclareMathOperator newtheorem newlength setlength ";
constexpr Words package_words = " documentclass usepackage RequirePackage LoadClass ";
constexpr Words reference_words =
    " ref eqref pageref autoref cref Cref vref nameref cite citep citet citealt citealp citeauthor citeyear "
    "citeyearpar parencite textcite autocite footcite nocite bibliography bibliographystyle addbibresource ";
constexpr Words emphasis_words = " emph textit textsl ";

constexpr bool maths(int s) { return s == SCE_L_MATH || s == SCE_L_MATH2; }

void refine_latex(Span &t) {
    bool math = maths(t.before);
    int argument = 0;       // How to show the argument of the last command.
    int inside = 0;         // The style of the braces the text is in, on this line.
    unsigned nested = 0;
    for (size_t i = 0; i < t.size();) {
        const char c = t.text[i];
        const int style = static_cast<unsigned char>(t.style[i]);
        if (line_end(c)) {
            argument = inside = 0;
            math = maths(style);
            ++i;
            continue;
        }
        size_t end = i;
        while (end < t.size() && static_cast<unsigned char>(t.style[end]) == style && !line_end(t.text[end])) ++end;
        switch (style) {
        case SCE_L_COMMAND: {
            // One command, though two can touch: \a\b.
            size_t e = i + 1;
            while (e < end && t.text[e] != '\\') ++e;
            const std::string_view w = std::string_view(t.text).substr(i + 1, e - i - 1);
            const int after = e < t.size() ? static_cast<unsigned char>(t.style[e]) : 0;
            t.ink(i, i + 1, ink_mark);
            const bool storage = in(storage_words, w);
            t.ink(i + 1, e, storage                                       ? ink_storage
                            : in(control_words, w) || math || maths(after) ? ink_control
                                                                          : ink_command);
            argument = in(package_words, w)     ? ink_package
                       : in(reference_words, w) ? ink_reference
                       : in(emphasis_words, w)  ? ink_emphasis
                                                : 0;
            i = e;
            continue;
        }
        case SCE_L_SHORTCMD:
            if (c == '$') math = !math;
            t.ink(i, end, ink_mark);
            break;
        case SCE_L_SPECIAL: t.ink(i, end, ink_escape); break;
        case SCE_L_TAG:
        case SCE_L_TAG2:
            for (size_t p = i; p < end; ++p) t.style[p] = t.text[p] == '{' || t.text[p] == '}' ? ink_mark : ink_name;
            break;
        case SCE_L_DEFAULT:
        case SCE_L_MATH:
        case SCE_L_MATH2:
        case SCE_L_CMDOPT: {
            const bool plain = style == SCE_L_DEFAULT;
            if (plain) math = false;
            else if (style != SCE_L_CMDOPT) math = true;
            for (size_t p = i; p < end; ++p) {
                const char ch = t.text[p];
                if (ch == '{' || ch == '}' || (ch == '[' || ch == ']')) {
                    t.style[p] = ink_mark;
                    if (ch == '{') {
                        if (inside) ++nested;
                        else if (argument) inside = argument, nested = 0;
                        argument = 0;
                    } else if (ch == '}' && inside) {
                        if (nested) --nested;
                        else inside = 0;
                    }
                } else if (inside) {
                    t.style[p] = static_cast<char>(ch == ',' && inside != ink_emphasis ? ink_separator : inside);
                } else if (ch == '&' || (plain && ch == '~')) {
                    t.style[p] = ink_operator;
                } else if (!plain && digit(ch) && (p == i || !letter(t.text[p - 1]))) {
                    t.style[p] = ink_number;
                } else if (!plain && std::strchr("+-*/=<>|", ch)) {
                    t.style[p] = ink_operator;
                } else if (!plain && std::strchr("^_,", ch)) {
                    t.style[p] = ink_separator;
                } else if (plain && !blank(ch) && ch != '*') {
                    argument = 0;
                }
            }
            break;
        }
        default: break;
        }
        i = end;
    }
}

// ------------------------------------------------------------------- INI

void refine_ini(Span &t) {
    t.ink(0, t.size(), 0);
    for (size_t i = 0; i < t.size();) {
        size_t end = i;
        while (end < t.size() && !line_end(t.text[end])) ++end;
        size_t p = i;
        i = end + 1;
        while (p < end && blank(t.text[p])) ++p;
        if (p >= end) continue;
        if (t.text[p] == '#' || t.text[p] == ';') {
            t.ink(p, end, ink_comment);
            continue;
        }
        if (t.text[p] == '[' && t.text.find('=', p) >= end) {
            size_t close = t.text.rfind(']', end);
            if (close == std::string::npos || close < p) close = end;
            for (size_t k = p; k < end; ++k)
                t.style[k] = t.text[k] == '[' || t.text[k] == ']' ? ink_bracket : k < close ? ink_name : ink_comment;
            continue;
        }
        size_t assign = p;
        char quote = 0;
        for (; assign < end; ++assign) {
            const char c = t.text[assign];
            if (quote) quote = c == quote ? 0 : quote;
            else if (c == '"') quote = c;
            else if (c == '=' || (c == ':' && blank(t.at(assign + 1)))) break;
        }
        if (assign < end) {
            t.ink(p, assign, ink_key);
            t.ink(assign, assign + 1, ink_operator);
            p = assign + 1;
        }
        bool value = false;  // A complete quoted string, number, constant or list came before.
        while (p < end) {
            const char c = t.text[p];
            if (blank(c)) {
                ++p;
                continue;
            }
            if ((c == '#' || c == ';') && value && blank(t.text[p - 1])) {
                t.ink(p, end, ink_comment);
                break;
            }
            if (c == '"' || c == '\'') {
                size_t q = p + 1;
                while (q < end && t.text[q] != c) q += t.text[q] == '\\' ? 2 : 1;
                q = std::min(end, q + 1);
                t.ink(p, q, ink_string);
                value = true;
                p = q;
                continue;
            }
            if (std::strchr(",[]{}", c)) {
                t.ink(p, p + 1, c == ',' ? ink_separator : ink_bracket);
                value = true;
                ++p;
                continue;
            }
            size_t q = p;
            while (q < end && !blank(t.text[q]) && !std::strchr(",[]{}\"", t.text[q])) ++q;
            std::string w = t.text.substr(p, q - p);
            for (char &ch : w) ch = static_cast<char>(ch >= 'A' && ch <= 'Z' ? ch | 32 : ch);
            const bool number = (digit(w[0]) || ((w[0] == '-' || w[0] == '+' || w[0] == '.') && w.size() > 1 && digit(w[1]))) &&
                                w.find_first_not_of("0123456789.+-_ex") == std::string::npos;
            static constexpr Words constants = " true false yes no on off none null auto default ";
            const bool constant = in(constants, w);
            t.ink(p, q, number ? ink_number : constant ? ink_constant : ink_string);
            value = number || constant;
            p = q;
        }
    }
}

// ------------------------------------------ JavaScript, JSON, CSS and HTML

// Brackets, and the signs between things, have colours of their own.
void refine_signs(Span &t, int sign) {
    for (size_t i = 0; i < t.text.size(); ++i) {
        if (static_cast<unsigned char>(t.style[i]) != sign) continue;
        if (std::strchr("()[]{}", t.text[i])) t.ink(i, i + 1, ink_bracket);
        else if (std::strchr(",;:.", t.text[i])) t.ink(i, i + 1, ink_separator);
    }
}

void refine_script(Span &t) {
    const auto name = [&](size_t i) {
        const auto s = static_cast<unsigned char>(t.style[i]);
        return s == SCE_C_IDENTIFIER || s == SCE_C_WORD || s == SCE_C_WORD2 || s == SCE_C_GLOBALCLASS;
    };
    for (size_t i = 0; i < t.text.size(); ++i) {
        if (!name(i)) continue;
        size_t end = i;
        while (end < t.text.size() && name(end)) ++end;
        // After a dot every word is a name.
        if (i && t.text[i - 1] == '.' && (i < 2 || t.text[i - 2] != '.')) t.ink(i, end, SCE_C_IDENTIFIER);
        size_t next = end;
        while (next < t.text.size() && blank(t.text[next])) ++next;
        if (static_cast<unsigned char>(t.style[i]) == SCE_C_IDENTIFIER && next < t.text.size() && t.text[next] == '(') t.ink(i, end, ink_call);
        i = end;
    }
    refine_signs(t, SCE_C_OPERATOR);
}

// The numbers of a value.
void refine_css(Span &t) {
    for (size_t i = 0; i < t.text.size(); ++i) {
        if (static_cast<unsigned char>(t.style[i]) != SCE_CSS_VALUE) continue;
        size_t end = i;
        while (end < t.text.size() && static_cast<unsigned char>(t.style[end]) == SCE_CSS_VALUE && !blank(t.text[end]) && !std::strchr(",()/*", t.text[end])) ++end;
        const char c = t.text[i], next = i + 1 < end ? t.text[i + 1] : ' ';
        if (end > i && (c == '#' || digit(c) || ((c == '.' || c == '-' || c == '+') && (digit(next) || next == '.')))) t.ink(i, end, ink_number);
        i = std::max(i, end);
    }
    refine_signs(t, SCE_CSS_OPERATOR);
}

// A part of a document as one of its own, for the lexer of another language.
class Part final : public IDocument {
public:
    explicit Part(std::string_view text) : text_(text), style_(text.size(), '\0') {
        for (size_t i = 0; i < text.size(); ++i)
            if (text[i] == '\n' || (text[i] == '\r' && (i + 1 == text.size() || text[i + 1] != '\n'))) starts_.push_back(static_cast<Sci_Position>(i + 1));
        states_.resize(starts_.size() + 1);
    }
    std::string &styles() { return style_; }

    int SCI_METHOD Version() const override { return Scintilla::dvRelease4; }
    void SCI_METHOD SetErrorStatus(int) override {}
    Sci_Position SCI_METHOD Length() const override { return static_cast<Sci_Position>(text_.size()); }
    void SCI_METHOD GetCharRange(char *b, Sci_Position p, Sci_Position n) const override { text_.copy(b, static_cast<size_t>(n), static_cast<size_t>(p)); }
    char SCI_METHOD StyleAt(Sci_Position p) const override { return p >= 0 && p < Length() ? style_[static_cast<size_t>(p)] : '\0'; }
    Sci_Position SCI_METHOD LineFromPosition(Sci_Position p) const override {
        return std::upper_bound(starts_.begin(), starts_.end(), p) - starts_.begin() - 1;
    }
    Sci_Position SCI_METHOD LineStart(Sci_Position l) const override {
        return l < 0 ? 0 : l < static_cast<Sci_Position>(starts_.size()) ? starts_[static_cast<size_t>(l)] : Length();
    }
    int SCI_METHOD GetLevel(Sci_Position) const override { return 0; }
    int SCI_METHOD SetLevel(Sci_Position, int) override { return 0; }
    int SCI_METHOD GetLineState(Sci_Position l) const override { return l >= 0 && static_cast<size_t>(l) < states_.size() ? states_[static_cast<size_t>(l)] : 0; }
    int SCI_METHOD SetLineState(Sci_Position l, int s) override {
        if (l >= 0 && static_cast<size_t>(l) < states_.size()) states_[static_cast<size_t>(l)] = s;
        return s;
    }
    void SCI_METHOD StartStyling(Sci_Position p) override { at_ = static_cast<size_t>(p); }
    bool SCI_METHOD SetStyleFor(Sci_Position n, char s) override {
        for (; n > 0 && at_ < style_.size(); --n) style_[at_++] = s;
        return true;
    }
    bool SCI_METHOD SetStyles(Sci_Position n, const char *s) override {
        for (; n > 0 && at_ < style_.size(); --n) style_[at_++] = *s++;
        return true;
    }
    void SCI_METHOD DecorationSetCurrentIndicator(int) override {}
    void SCI_METHOD DecorationFillRange(Sci_Position, int, Sci_Position) override {}
    void SCI_METHOD ChangeLexerState(Sci_Position, Sci_Position) override {}
    int SCI_METHOD CodePage() const override { return SC_CP_UTF8; }
    bool SCI_METHOD IsDBCSLeadByte(char) const override { return false; }
    const char *SCI_METHOD BufferPointer() override { return text_.data(); }
    int SCI_METHOD GetLineIndentation(Sci_Position) override { return 0; }
    Sci_Position SCI_METHOD LineEnd(Sci_Position l) const override {
        Sci_Position end = LineStart(l + 1);
        while (end > LineStart(l) && line_end(text_[static_cast<size_t>(end - 1)])) --end;
        return end;
    }
    Sci_Position SCI_METHOD GetRelativePosition(Sci_Position p, Sci_Position n) const override { return p + n; }
    int SCI_METHOD GetCharacterAndWidth(Sci_Position p, Sci_Position *w) const override {
        if (w) *w = 1;
        return p >= 0 && p < Length() ? static_cast<unsigned char>(text_[static_cast<size_t>(p)]) : 0;
    }

private:
    std::string_view text_;
    std::string style_;
    std::vector<Sci_Position> starts_{0};
    std::vector<int> states_;
    size_t at_ = 0;
};

// -------------------------------------------------------------- The lexer

// Lexilla reads its own styles back when it resumes.
int plain_style(Language language, int style) {
    if (language == Language::Html) return style >= css_in_page ? SCE_H_DEFAULT : style;
    if (style < ink_first || style >= ink_end) return style;
    if (is_script(language)) return style == ink_call ? SCE_C_IDENTIFIER : SCE_C_OPERATOR;
    if (language == Language::Json) return SCE_JSON_OPERATOR;
    if (language == Language::Css) return style == ink_number ? SCE_CSS_VALUE : SCE_CSS_OPERATOR;
    if (language == Language::Python) {
        switch (style) {
        case ink_docstring: return SCE_P_TRIPLEDOUBLE;
        case ink_docstring_single: return SCE_P_TRIPLE;
        case ink_storage:
        case ink_word_operator:
        case ink_constant: return SCE_P_WORD;
        case ink_bracket:
        case ink_separator:
        case ink_operator: return SCE_P_OPERATOR;
        default: return SCE_P_IDENTIFIER;
        }
    }
    if (language == Language::LaTeX) {
        switch (style) {
        case ink_mark:
        case ink_storage:
        case ink_control:
        case ink_command: return SCE_L_COMMAND;
        case ink_escape: return SCE_L_SPECIAL;
        case ink_name: return SCE_L_TAG;
        default: return SCE_L_DEFAULT;
        }
    }
    return 0;
}

// Stands between a lexer and the document: shows it the styles it knows and
// keeps what it writes, so the document changes once, to the final styles.
class Draft final : public IDocument {
public:
    Draft(IDocument *doc, Language language) : doc_(doc), language_(language) {}

    int SCI_METHOD Version() const override { return doc_->Version(); }
    void SCI_METHOD SetErrorStatus(int s) override { doc_->SetErrorStatus(s); }
    Sci_Position SCI_METHOD Length() const override { return doc_->Length(); }
    void SCI_METHOD GetCharRange(char *b, Sci_Position p, Sci_Position n) const override { doc_->GetCharRange(b, p, n); }
    char SCI_METHOD StyleAt(Sci_Position p) const override {
        if (origin_ >= 0 && p >= origin_ && p < origin_ + static_cast<Sci_Position>(styles_.size()))
            return styles_[static_cast<size_t>(p - origin_)];
        return static_cast<char>(plain_style(language_, static_cast<unsigned char>(doc_->StyleAt(p))));
    }
    Sci_Position SCI_METHOD LineFromPosition(Sci_Position p) const override { return doc_->LineFromPosition(p); }
    Sci_Position SCI_METHOD LineStart(Sci_Position l) const override { return doc_->LineStart(l); }
    int SCI_METHOD GetLevel(Sci_Position l) const override { return doc_->GetLevel(l); }
    int SCI_METHOD SetLevel(Sci_Position l, int v) override { return doc_->SetLevel(l, v); }
    int SCI_METHOD GetLineState(Sci_Position l) const override { return doc_->GetLineState(l); }
    int SCI_METHOD SetLineState(Sci_Position l, int s) override { return doc_->SetLineState(l, s); }
    void SCI_METHOD StartStyling(Sci_Position p) override {
        if (origin_ < 0 || p < origin_) {
            origin_ = p;
            styles_.clear();
        } else {
            styles_.resize(static_cast<size_t>(p - origin_));
        }
    }
    bool SCI_METHOD SetStyleFor(Sci_Position n, char s) override {
        styles_.append(static_cast<size_t>(n), s);
        return true;
    }
    bool SCI_METHOD SetStyles(Sci_Position n, const char *s) override {
        styles_.append(s, static_cast<size_t>(n));
        return true;
    }
    void SCI_METHOD DecorationSetCurrentIndicator(int i) override { doc_->DecorationSetCurrentIndicator(i); }
    void SCI_METHOD DecorationFillRange(Sci_Position p, int v, Sci_Position n) override {
        doc_->DecorationFillRange(p, v, n);
    }
    void SCI_METHOD ChangeLexerState(Sci_Position a, Sci_Position b) override { doc_->ChangeLexerState(a, b); }
    int SCI_METHOD CodePage() const override { return doc_->CodePage(); }
    bool SCI_METHOD IsDBCSLeadByte(char c) const override { return doc_->IsDBCSLeadByte(c); }
    const char *SCI_METHOD BufferPointer() override { return doc_->BufferPointer(); }
    int SCI_METHOD GetLineIndentation(Sci_Position l) override { return doc_->GetLineIndentation(l); }
    Sci_Position SCI_METHOD LineEnd(Sci_Position l) const override { return doc_->LineEnd(l); }
    Sci_Position SCI_METHOD GetRelativePosition(Sci_Position p, Sci_Position n) const override {
        return doc_->GetRelativePosition(p, n);
    }
    int SCI_METHOD GetCharacterAndWidth(Sci_Position p, Sci_Position *w) const override {
        return doc_->GetCharacterAndWidth(p, w);
    }

    Sci_Position origin() const { return origin_; }
    std::string &styles() { return styles_; }

private:
    IDocument *doc_;
    Language language_;
    Sci_Position origin_ = -1;
    std::string styles_;
};

class Highlighter final : public ILexer5 {
public:
    Highlighter(ILexer5 *base, Language language) : base_(base), language_(language) {}

    void SCI_METHOD Lex(Sci_PositionU start, Sci_Position length, int, IDocument *doc) override {
        if (length <= 0) return;
        if (language_ == Language::Markdown || language_ == Language::Rst) return markup(static_cast<Sci_Position>(start), length, doc);
        if (language_ == Language::Csv) return table(static_cast<Sci_Position>(start), length, doc);
        if (language_ == Language::Yaml) return lines(static_cast<Sci_Position>(start), length, doc);
        Draft draft(doc, language_);
        const int before = start ? static_cast<unsigned char>(draft.StyleAt(static_cast<Sci_Position>(start) - 1)) : 0;
        base_->Lex(start, length, before, &draft);
        const Sci_Position from = draft.origin();
        if (from < 0) return;
        Span t;
        t.style.swap(draft.styles());
        const Sci_Position size = std::min<Sci_Position>(static_cast<Sci_Position>(t.style.size()), doc->Length() - from);
        if (size <= 0) return;
        t.style.resize(static_cast<size_t>(size));
        t.text.resize(static_cast<size_t>(size));
        doc->GetCharRange(t.text.data(), from, size);
        t.before = from ? static_cast<unsigned char>(doc->StyleAt(from - 1)) : 0;
        switch (language_) {
        case Language::Python: python(t, doc->LineFromPosition(from)); break;
        case Language::LaTeX: refine_latex(t); break;
        case Language::Ini: refine_ini(t); break;
        case Language::JavaScript:
        case Language::TypeScript: refine_script(t); break;
        case Language::Json: refine_signs(t, SCE_JSON_OPERATOR); break;
        case Language::Css: refine_css(t); break;
        case Language::Html: style_sheets(t, from, doc); break;
        default: break;
        }
        doc->StartStyling(from);
        doc->SetStyles(size, t.style.data());
    }
    void SCI_METHOD Fold(Sci_PositionU start, Sci_Position length, int style, IDocument *doc) override {
        if (language_ == Language::Markdown || language_ == Language::Rst) return sections(static_cast<Sci_Position>(start), length, doc);
        if (language_ == Language::Csv) return;
        if (language_ == Language::Yaml) return indented(static_cast<Sci_Position>(start), length, doc);
        Draft draft(doc, language_);
        base_->Fold(start, length, plain_style(language_, style), &draft);
    }

    int SCI_METHOD Version() const override { return base_->Version(); }
    void SCI_METHOD Release() override {
        base_->Release();
        if (css_) css_->Release();
        delete this;
    }
    const char *SCI_METHOD PropertyNames() override { return base_->PropertyNames(); }
    int SCI_METHOD PropertyType(const char *n) override { return base_->PropertyType(n); }
    const char *SCI_METHOD DescribeProperty(const char *n) override { return base_->DescribeProperty(n); }
    Sci_Position SCI_METHOD PropertySet(const char *k, const char *v) override {
        if (language_ != Language::Csv) return base_->PropertySet(k, v);
        const std::string_view key = k;
        if (key == "separator") dialect_.separator = v;
        else if (key == "comment") dialect_.comment = v;
        else if (key == "quoted") dialect_.quoted = *v == '1';
        else if (key == "multiline") dialect_.multiline = *v == '1';
        else return -1;
        return 0;
    }
    const char *SCI_METHOD DescribeWordListSets() override { return base_->DescribeWordListSets(); }
    Sci_Position SCI_METHOD WordListSet(int n, const char *w) override { return base_->WordListSet(n, w); }
    void *SCI_METHOD PrivateCall(int o, void *p) override {
        if (language_ != Language::Csv || o != kCsvState) return base_->PrivateCall(o, p);
        const auto line = reinterpret_cast<size_t>(p);
        return reinterpret_cast<void *>(static_cast<uintptr_t>(line && line <= lines_.size() ? lines_[line - 1] : 0));
    }
    int SCI_METHOD LineEndTypesSupported() override { return base_->LineEndTypesSupported(); }
    int SCI_METHOD AllocateSubStyles(int b, int n) override { return base_->AllocateSubStyles(b, n); }
    int SCI_METHOD SubStylesStart(int b) override { return base_->SubStylesStart(b); }
    int SCI_METHOD SubStylesLength(int b) override { return base_->SubStylesLength(b); }
    int SCI_METHOD StyleFromSubStyle(int s) override { return base_->StyleFromSubStyle(s); }
    int SCI_METHOD PrimaryStyleFromStyle(int s) override { return base_->PrimaryStyleFromStyle(s); }
    void SCI_METHOD FreeSubStyles() override { base_->FreeSubStyles(); }
    void SCI_METHOD SetIdentifiers(int s, const char *i) override { base_->SetIdentifiers(s, i); }
    int SCI_METHOD DistanceToSecondaryStyles() override { return base_->DistanceToSecondaryStyles(); }
    const char *SCI_METHOD GetSubStyleBases() override { return base_->GetSubStyleBases(); }
    int SCI_METHOD NamedStyles() override { return base_->NamedStyles(); }
    const char *SCI_METHOD NameOfStyle(int s) override { return base_->NameOfStyle(s); }
    const char *SCI_METHOD TagsOfStyle(int s) override { return base_->TagsOfStyle(s); }
    const char *SCI_METHOD DescriptionOfStyle(int s) override { return base_->DescriptionOfStyle(s); }
    const char *SCI_METHOD GetName() override { return base_->GetName(); }
    int SCI_METHOD GetIdentifier() override { return base_->GetIdentifier(); }
    const char *SCI_METHOD PropertyGet(const char *k) override { return base_->PropertyGet(k); }

private:
    ~Highlighter() = default;

    // The state after each line. Kept here and not as Scintilla's line state,
    // whose every change redraws the view. A document is styled in order from
    // the first line an edit touched, so the entry above that line is right.
    void python(Span &t, Sci_Position line) {
        const auto first = static_cast<size_t>(line);
        const Python state = Python::unpack(first && first <= lines_.size() ? lines_[first - 1] : 0);
        size_t at = first;
        if (lines_.size() < first) lines_.resize(first, 0);
        refine_python(t, state, [&](size_t, uint32_t packed) {
            if (at < lines_.size()) lines_[at] = packed;
            else lines_.push_back(packed);
            ++at;
        });
    }

    // Starts a line early: a line of === or --- makes the one above it a heading.
    // The level of a heading, or 0. In reStructuredText the signs under and over
    // the titles rank in the order in which a file first uses them.
    int heading(Sci_Position line, IDocument *doc, std::vector<int> &kinds) const {
        const Sci_Position from = doc->LineStart(line), end = doc->LineEnd(line);
        if (from >= end) return 0;
        Sci_Position at = from;
        const auto sign = [&](Sci_Position p) {
            char c = 0;
            if (p >= 0 && p < doc->Length()) doc->GetCharRange(&c, p, 1);
            return c;
        };
        while (at < end && sign(at) == ' ') ++at;
        const int style = static_cast<unsigned char>(doc->StyleAt(at));
        if (style != md_heading && style != md_heading_mark) return 0;
        const Sci_Position below = doc->LineStart(line + 1);
        const char under = below > from ? sign(below) : '\0';
        if (language_ == Language::Markdown) {
            int n = 0;
            while (n < 6 && sign(at + n) == '#') ++n;
            return n ? n : style != md_heading ? 0 : under == '=' ? 1 : under == '-' ? 2 : 0;
        }
        if (style != md_heading || !std::ispunct(static_cast<unsigned char>(under))) return 0;
        const bool over = line > 0 && sign(doc->LineStart(line - 1)) == under && sign(doc->LineStart(line - 1) + 1) == under;
        const int kind = under * 2 + over;
        const auto it = std::find(kinds.begin(), kinds.end(), kind);
        const auto rank = static_cast<int>(it - kinds.begin()) + 1;
        if (it == kinds.end()) kinds.push_back(kind);
        return rank;
    }
    // Everything up to the next heading of its level or above folds under a heading.
    void sections(Sci_Position start, Sci_Position length, IDocument *doc) const {
        const Sci_Position first = std::max<Sci_Position>(0, doc->LineFromPosition(start) - 1);
        const Sci_Position last = doc->LineFromPosition(std::min(start + length, doc->Length()));
        std::vector<int> kinds;
        if (language_ == Language::Rst)
            for (Sci_Position l = 0; l < first; ++l)
                if (doc->GetLevel(l) & SC_FOLDLEVELHEADERFLAG) heading(l, doc, kinds);
        int depth = 0;
        if (first > 0) {
            const int above = doc->GetLevel(first - 1);
            depth = std::max(0, (above & SC_FOLDLEVELNUMBERMASK) - SC_FOLDLEVELBASE) + (above & SC_FOLDLEVELHEADERFLAG ? 1 : 0);
        }
        for (Sci_Position l = first; l <= last; ++l) {
            const int n = heading(l, doc, kinds);
            const int level = n ? (SC_FOLDLEVELBASE + n - 1) | SC_FOLDLEVELHEADERFLAG : SC_FOLDLEVELBASE + depth;
            if (n) depth = n;
            if (doc->GetLevel(l) != level) doc->SetLevel(l, level);
        }
    }
    void markup(Sci_Position start, Sci_Position length, IDocument *doc) {
        const Sci_Position line = std::max<Sci_Position>(0, doc->LineFromPosition(start) - 1);
        const Sci_Position from = doc->LineStart(line);
        Sci_Position end = start + length;
        const Sci_Position last = doc->LineFromPosition(end - 1);
        end = std::min(doc->Length(), doc->LineStart(last + 1));
        const Sci_Position more = std::min({doc->Length(), doc->LineStart(last + 2), end + 4096});
        std::string text(static_cast<size_t>(std::max(more, end) - from), '\0');
        doc->GetCharRange(text.data(), from, static_cast<Sci_Position>(text.size()));
        const auto size = static_cast<size_t>(end - from);
        std::string style(size, '\0');
        const auto first = static_cast<size_t>(line);
        if (lines_.size() < first) lines_.resize(first, 0);
        uint32_t state = first ? lines_[first - 1] : 0;
        size_t row = first;
        for (size_t at = 0; at < size; ++row) {
            const size_t stop = after_line(text, at), below = after_line(text, stop);
            const std::string_view all = text;
            state = (language_ == Language::Rst ? style_rst : style_markdown)(all.substr(at, std::min(stop, size) - at), all.substr(stop, below - stop), !row, state, &style[at]);
            if (row < lines_.size()) lines_[row] = state;
            else lines_.push_back(state);
            at = stop;
        }
        doc->StartStyling(from);
        doc->SetStyles(static_cast<Sci_Position>(size), style.data());
    }
    void lines(Sci_Position start, Sci_Position length, IDocument *doc) {
        const Sci_Position line = doc->LineFromPosition(start), from = doc->LineStart(line);
        const Sci_Position end = std::min(doc->Length(), doc->LineStart(doc->LineFromPosition(start + length - 1) + 1));
        if (end <= from) return;
        std::string text(static_cast<size_t>(end - from), '\0'), style(text.size(), '\0');
        doc->GetCharRange(text.data(), from, end - from);
        auto row = static_cast<size_t>(line);
        if (lines_.size() < row) lines_.resize(row, 0);
        uint32_t state = row ? lines_[row - 1] : 0;
        for (size_t at = 0; at < text.size(); ++row) {
            const size_t stop = after_line(text, at);
            const std::string_view whole = std::string_view(text).substr(at, stop - at);
            state = style_yaml(whole, state, &style[at]);
            if (row < lines_.size()) lines_[row] = state;
            else lines_.push_back(state);
            at = stop;
        }
        doc->StartStyling(from);
        doc->SetStyles(static_cast<Sci_Position>(style.size()), style.data());
    }
    // Lexilla leaves the style sheets of a page as text, so its CSS goes over
    // them, from their start on: they are short, and may be in the middle of a rule here.
    void style_sheets(Span &t, Sci_Position from, IDocument *doc) {
        constexpr Sci_Position far = 256 << 10;
        const auto first = static_cast<size_t>(doc->LineFromPosition(from));
        if (lines_.size() < first) lines_.resize(first, 0);
        size_t row = first;
        while (row && lines_[row - 1] && from - doc->LineStart(static_cast<Sci_Position>(row) - 1) < far) --row;
        const Sci_Position begin = doc->LineStart(static_cast<Sci_Position>(row));
        const auto lead = static_cast<size_t>(from - begin);  // What was styled before.
        std::string text(lead, '\0');
        if (lead) doc->GetCharRange(text.data(), begin, from - begin);
        text += t.text;
        const auto is_tag = [&](size_t i) {
            const auto s = static_cast<unsigned char>(i < lead ? doc->StyleAt(begin + static_cast<Sci_Position>(i)) : t.style[i - lead]);
            return s == SCE_H_TAG || s == SCE_H_TAGUNKNOWN;
        };
        const auto find = [&](std::string_view element, size_t i) {
            for (i = text.find('<', i); i != std::string::npos; i = text.find('<', i + 1))
                if (i + element.size() <= text.size() && std::equal(element.begin(), element.end(), text.begin() + static_cast<std::ptrdiff_t>(i),
                                                                    [](char a, char b) { return a == (letter(b) ? b | 32 : b); }) &&
                    (i + element.size() == text.size() || !word(text[i + element.size()])))
                    return i;
            return text.size();
        };
        std::vector<std::pair<size_t, size_t>> open;  // From the tag to the end of each.
        for (size_t at = find("<style", 0); at < text.size(); at = find("<style", at + 1)) {
            if (!is_tag(at)) continue;
            size_t sheet = at;
            for (char quote = 0; sheet < text.size() && (quote || text[sheet] != '>'); ++sheet)
                if (const char c = text[sheet]; quote ? c == quote : c == '"' || c == '\'') quote = quote ? '\0' : c;
            sheet = std::min(text.size(), sheet + 1);
            const size_t end = find("</style", sheet);
            open.emplace_back(at, end);
            if (end > std::max(sheet, lead)) {
                Part part(std::string_view(text).substr(sheet, end - sheet));
                css_->Lex(0, part.Length(), 0, &part);
                Span inner;
                inner.text = text.substr(sheet, end - sheet);
                inner.style = part.styles();
                refine_css(inner);
                for (size_t i = std::max(sheet, lead); i < end; ++i) {
                    const auto s = static_cast<unsigned char>(inner.style[i - sheet]);
                    t.style[i - lead] = static_cast<char>(css_in_page + (s == ink_number ? 24 : s == ink_bracket ? 25 : s == ink_separator ? 26 : s));
                }
            }
            at = end - (end == text.size());
        }
        size_t next = 0;
        for (size_t at = lead, line = first; at < text.size(); ++line) {
            const size_t stop = after_line(text, at);
            while (next < open.size() && open[next].second < stop) ++next;
            const uint32_t inside = next < open.size() && open[next].first < stop;
            if (line < lines_.size()) lines_[line] = inside;
            else lines_.push_back(inside);
            at = stop;
        }
    }
    // What is further to the right than a line folds under it, and so does a list level with its name.
    void indented(Sci_Position start, Sci_Position length, IDocument *doc) const {
        const auto depth_of = [doc](Sci_Position l) {  // -1 for a blank line.
            Sci_Position at = doc->LineStart(l);
            const Sci_Position end = doc->LineEnd(l);
            int columns = 0;
            char c = 0;
            for (; at < end; ++at, ++columns) {
                doc->GetCharRange(&c, at, 1);
                if (c != ' ') break;
            }
            if (at >= end) return -1;
            char next = ' ';
            if (at + 1 < end) doc->GetCharRange(&next, at + 1, 1);
            return std::min(columns, 1400) * 2 + (c == '-' && next == ' ');
        };
        Sci_Position first = doc->LineFromPosition(start), last = doc->LineFromPosition(std::min(start + length, doc->Length()));
        while (first > 0 && depth_of(--first) < 0) {}
        const Sci_Position count = doc->LineFromPosition(doc->Length()) + 1;
        int below = 0;
        for (Sci_Position l = last + 1; l < std::min(count, last + 1000); ++l)
            if (const int d = depth_of(l); d >= 0) {
                below = d;
                break;
            }
        for (Sci_Position l = last; l >= first; --l) {
            const int d = depth_of(l), own = d < 0 ? below : d;
            const int level = (SC_FOLDLEVELBASE + own) | (below > own ? SC_FOLDLEVELHEADERFLAG : 0);
            if (doc->GetLevel(l) != level) doc->SetLevel(l, level);
            below = own;
        }
    }
    // Fields in the colour of their column, each line on its own unless a quote is open.
    void table(Sci_Position start, Sci_Position length, IDocument *doc) {
        const Sci_Position line = doc->LineFromPosition(start), from = doc->LineStart(line);
        const Sci_Position end = std::min(doc->Length(), doc->LineStart(doc->LineFromPosition(start + length - 1) + 1));
        if (end <= from) return;
        std::string text(static_cast<size_t>(end - from), '\0'), style(text.size(), '\0');
        doc->GetCharRange(text.data(), from, end - from);
        auto row = static_cast<size_t>(line);
        if (lines_.size() < row) lines_.resize(row, 0);
        const uint32_t packed = row ? lines_[row - 1] : 0;
        csv::State state{packed >> 1, (packed & 1) != 0};
        for (size_t at = 0; at < text.size(); ++row) {
            const size_t stop = after_line(text, at);
            std::string_view whole = std::string_view(text).substr(at, stop - at);
            while (!whole.empty() && (whole.back() == '\n' || whole.back() == '\r')) whole.remove_suffix(1);
            if (!state.open && dialect_.is_comment(whole)) {
                std::fill_n(&style[at], whole.size(), static_cast<char>(ink_comment));
                state = {};
            } else {
                std::fill_n(&style[at], whole.size(), static_cast<char>(ink_separator));
                csv::split(whole, dialect_, state, fields_);
                for (const csv::Field &f : fields_)
                    std::fill_n(&style[at + f.begin], f.end - f.begin, static_cast<char>(csv_first + f.column % 10));
            }
            const uint32_t after = state.open ? state.column << 1 | 1 : 0;
            if (row < lines_.size()) lines_[row] = after;
            else lines_.push_back(after);
            at = stop;
        }
        doc->StartStyling(from);
        doc->SetStyles(static_cast<Sci_Position>(style.size()), style.data());
    }
    static size_t after_line(const std::string &text, size_t at) {
        const size_t end = text.find_first_of("\r\n", at);
        if (end == std::string::npos) return text.size();
        return end + (text[end] == '\r' && end + 1 < text.size() && text[end + 1] == '\n' ? 2 : 1);
    }

    ILexer5 *base_;
    Language language_;
    ILexer5 *css_ = language_ == Language::Html ? lmCss.Create() : nullptr;
    std::vector<uint32_t> lines_;
    csv::Dialect dialect_;  // Of a table.
    std::vector<csv::Field> fields_;
};
}  // namespace

TextKind kind_of(Language language, int style) {
    if (language == Language::Python) {
        if (style == SCE_P_COMMENTLINE || style == SCE_P_COMMENTBLOCK || style == ink_comment) return TextKind::comment;
        if (style == ink_mark || style == ink_escape || string_style(plain_style(language, style))) return TextKind::string;
    } else if (language == Language::LaTeX) {
        if (style == SCE_L_COMMENT || style == SCE_L_COMMENT2) return TextKind::comment;
        if (style == SCE_L_VERBATIM) return TextKind::string;
    } else if (language == Language::Yaml) {
        if (style == ink_comment) return TextKind::comment;
        if (style == ink_string || style == ink_escape) return TextKind::string;
    } else if (is_script(language)) {
        if (style >= SCE_C_COMMENT && style <= SCE_C_COMMENTDOC) return TextKind::comment;
        if (style == SCE_C_COMMENTLINEDOC || style == SCE_C_COMMENTDOCKEYWORD || style == SCE_C_COMMENTDOCKEYWORDERROR) return TextKind::comment;
        if (style == SCE_C_STRING || style == SCE_C_CHARACTER || style == SCE_C_STRINGEOL || style == SCE_C_STRINGRAW || style == SCE_C_REGEX ||
            style == SCE_C_ESCAPESEQUENCE) return TextKind::string;
    } else if (language == Language::Json) {
        if (style == SCE_JSON_LINECOMMENT || style == SCE_JSON_BLOCKCOMMENT) return TextKind::comment;
        if ((style >= SCE_JSON_STRING && style <= SCE_JSON_ESCAPESEQUENCE) || style == SCE_JSON_URI || style == SCE_JSON_COMPACTIRI ||
            style == SCE_JSON_LDKEYWORD) return TextKind::string;
    } else if (language == Language::Css || (language == Language::Html && style >= css_in_page)) {
        const int plain = language == Language::Html ? style - css_in_page : style;
        if (plain == SCE_CSS_COMMENT) return TextKind::comment;
        if (plain == SCE_CSS_DOUBLESTRING || plain == SCE_CSS_SINGLESTRING) return TextKind::string;
    } else if (language == Language::Html) {
        if (style == SCE_H_COMMENT || (style >= SCE_HJ_COMMENT && style <= SCE_HJ_COMMENTDOC)) return TextKind::comment;
        if (style == SCE_H_DOUBLESTRING || style == SCE_H_SINGLESTRING || style == SCE_H_VALUE || style == SCE_HJ_DOUBLESTRING ||
            style == SCE_HJ_SINGLESTRING || (style >= SCE_HJ_STRINGEOL && style <= SCE_HJ_TEMPLATELITERAL)) return TextKind::string;
    }
    return TextKind::code;
}

bool names_something(std::string_view w, int style) {
    if (style == ink_constant) return w == "self" || w == "cls";
    if (style == ink_mark || style == ink_escape || style == ink_comment) return false;
    const int plain = plain_style(Language::Python, style);
    return plain == SCE_P_IDENTIFIER || plain == SCE_P_CLASSNAME || plain == SCE_P_DEFNAME || plain == SCE_P_DECORATOR;
}

ILexer5 *highlighter(ILexer5 *base, Language language) { return new Highlighter(base, language); }

std::string_view python_keywords() {
    return " False None True and as assert async await break case class continue def del elif else except finally for from global "
           "if import in is lambda match nonlocal not or pass raise return try while with yield self ";
}
std::string_view python_builtin_functions() { return builtin_functions.list; }
std::string_view python_builtin_types() { return builtin_types.list; }

const char *language_name(Language language) {
    switch (language) {
    case Language::Python: return "Python";
    case Language::LaTeX: return "LaTeX";
    case Language::BibTeX: return "BibTeX";
    case Language::Ini: return "INI";
    case Language::Markdown: return "Markdown";
    case Language::Rst: return "reStructuredText";
    case Language::Csv: return "CSV";
    case Language::Json: return "JSON";
    case Language::Yaml: return "YAML";
    case Language::JavaScript: return "JavaScript";
    case Language::TypeScript: return "TypeScript";
    case Language::Html: return "HTML";
    case Language::Css: return "CSS";
    default: return "Plain text";
    }
}

}  // namespace stc
