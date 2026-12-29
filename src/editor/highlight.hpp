#pragma once

#include "editor.hpp"

#include <cstdint>
#include <string_view>

namespace Scintilla {
class ILexer5;
}

namespace stc {

// Styles this module adds to the ones Lexilla's lexers use (0 to 31).
// Scintilla keeps 32 to 39 for itself.
enum Ink : unsigned char {
    ink_first = 40,
    ink_storage = ink_first,  // def, class, lambda; \begin and \end.
    ink_word_operator,        // and, or, not, is.
    ink_constant,             // None, True, self.
    ink_call,
    ink_builtin,
    ink_parameter,
    ink_base,       // Base classes.
    ink_mark,       // Quotes, the @ of a decorator, LaTeX braces and backslashes.
    ink_bracket,
    ink_separator,  // Commas and dots.
    ink_escape,
    ink_docstring, ink_docstring_single,  // """ and '''.
    ink_name,       // LaTeX environments, INI sections.
    ink_control,    // \documentclass; commands in maths.
    ink_command,
    ink_package,
    ink_reference,
    ink_emphasis,
    ink_number,
    ink_operator,
    ink_key,
    ink_string,
    ink_comment,
    // Markdown and reStructuredText.
    md_text, md_heading, md_heading_mark,
    md_mark,  // The signs around emphasis, links and code.
    md_emphasis, md_strong, md_strong_emphasis, md_strike,
    md_code, md_code_mark,
    md_block,     // Code between fences or indented, to the end of the row.
    md_language,  // Named beside a fence.
    md_link, md_url, md_plain_link,
    md_quote, md_quote_strong, md_quote_mark, md_list, md_bullet, md_rule, md_break,
    md_escape, md_tag, md_entity, md_comment,
    md_key, md_code_string_plain, md_code_comment_plain,  // Front matter and link titles.
    md_code_word, md_code_string, md_code_comment, md_code_number, md_code_call, md_code_operator,
    // One for each column of a table, over again after the last.
    csv_first, csv_last = csv_first + 9,
    ink_end
};

// For SCI_PRIVATELEXERCALL: the csv::State before a line, as a number.
constexpr int kCsvState = 1;

// What a style stands for, as far as matching brackets and quotes goes.
enum class TextKind : unsigned char { code, string, comment };
TextKind kind_of(Language language, int style);
// Whether a word of Python with this style is a name: not a keyword, a
// constant, a number or part of a string or comment.
bool names_something(std::string_view word, int style);

// Styles one line, given with its end, and returns the state for the next one.
// `next` is the text of the line below, `first` whether this is the file's
// first line and `before` what the line above returned.
uint32_t style_markdown(std::string_view line, std::string_view next, bool first, uint32_t before, char *style);
uint32_t style_rst(std::string_view line, std::string_view next, bool first, uint32_t before, char *style);

uint32_t style_yaml(std::string_view line, uint32_t before, char *style);
constexpr bool is_script(Language l) { return l == Language::JavaScript || l == Language::TypeScript; }
// The languages of blocks between brackets or tags.
constexpr bool is_web(Language l) { return is_script(l) || l == Language::Json || l == Language::Html || l == Language::Css; }
// Lexilla's HTML has styles up to 127, some of the numbers above among them, and
// it is shown with those. The style sheets in a page have Lexilla's CSS after this.
constexpr int css_in_page = 160;

// Wraps one of Lexilla's lexers and refines what it writes into the classes
// Mariana colours. The document owns the result.
Scintilla::ILexer5 *highlighter(Scintilla::ILexer5 *base, Language language);

// Names every Python file knows, between single spaces.
std::string_view python_keywords();
std::string_view python_builtin_functions();
std::string_view python_builtin_types();

}  // namespace stc
