#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

// Where Hard Wrap breaks the lines that go past the ruler. Without GTK or
// Scintilla, so it can be unit tested.
namespace stc::hardwrap {

enum class Kind {
    Plain,
    LaTeX,     // Not verbatim text.
    BibTeX,
    Ini,       // Only comments.
    Code,      // Only lines of comment after //.
    Markdown,  // Not code, tables or headings.
    Rst,       // reStructuredText: not literal text, tables or titles.
    Python,    // Only comments and docstrings.
};

// The blanks to replace by a line end and what the new line begins with: its
// indentation and, in a comment, the sign of one.
struct Break {
    size_t from = 0, to = 0;
    std::string prefix;
};

struct Range {
    size_t from = 0, to = 0;  // In bytes; the lines that it touches are meant.
};

// The columns that a line takes. Tabs go to the next multiple of `tab`.
size_t columns(std::string_view line, int tab, size_t start = 0);

// `text` is the document from its start, as what a line is depends on those
// before it, to at least the end of the line after the last range. Every other
// line stays as it is: the rest of a broken one does not join the next. The
// ranges and the breaks are in the order of the text.
std::vector<Break> breaks(std::string_view text, const std::vector<Range> &ranges, Kind kind, int limit, int tab);

}  // namespace stc::hardwrap
