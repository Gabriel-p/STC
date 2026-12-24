#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

// The words of a text that are prose, for spellchecking. Without GTK or
// Scintilla, so it runs on any thread and can be unit tested.
namespace stc::prose {

struct Span {
    size_t start = 0, length = 0;  // In bytes.
};

enum class Kind {
    Plain,
    LaTeX,     // Not commands, their keys, math, code or comments.
    Markdown,  // Not code, links, HTML or the front matter.
    Rst,       // reStructuredText: not code, directives, roles, targets or comments.
    Python,    // Comments and docstrings, without the names the code uses.
};
std::vector<Span> words(std::string_view text, Kind kind);

// Adds the words of `text` that are not hidden: letters with inner apostrophes.
// Those with digits, underscores or capitals inside, and acronyms, are names.
void collect(std::string_view text, const std::vector<bool> &hidden, size_t base, std::vector<Span> &out);

// Whether a tool reads this comment of Python, such as "# noqa".
bool for_tools(std::string_view comment);

// The web address in a line at a byte of it, such as one under the pointer, or
// an empty one. It ends before punctuation that belongs to the sentence.
Span url_at(std::string_view line, size_t at);
// The address to open: with a scheme, and without the backslashes of LaTeX.
std::string url_target(std::string_view url);

}  // namespace stc::prose
