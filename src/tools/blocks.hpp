#pragma once

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// The parts of a text that hold a place: words, strings, brackets, statements,
// blocks, environments and sections. For Expand Selection, for running cells in
// a REPL and for pasting code at the right level. Without GTK or Scintilla, so
// it can be unit tested.
namespace stc::blocks {

enum class Kind { Python, LaTeX, Markdown, Other };

struct Range {
    size_t from = 0, to = 0;  // In bytes.
    bool operator==(const Range &) const = default;
};

// The smallest part that holds the range and more. The range itself when it is
// all of the text.
Range expand(std::string_view text, Range now, Kind kind);

// The same for many ranges of one text, which it looks through only once. The
// text must outlive it.
class Expander {
public:
    Expander(std::string_view text, Kind kind);
    ~Expander();
    Range expand(Range now);

private:
    struct Text;
    std::unique_ptr<Text> text;
};

struct Lines {
    size_t first = 0, last = 0;  // Both included, counted from 0.
    bool operator==(const Lines &) const = default;
};

// The cell with a line, between lines that start with "# %%", as in Spyder,
// VS Code and Jupytext. Nothing for a file without them. The first line is the
// one that opens the cell, except above all of them.
std::optional<Lines> cell_at(std::string_view python, size_t line);

// The statement of the outermost level at a line, with its decorators and all
// its clauses, or the next one below a blank line. Nothing after the last.
std::optional<Lines> statement_at(std::string_view python, size_t line);

// Lines [first, last] of a text, without the end of the last one.
std::string_view lines_of(std::string_view text, Lines lines);

// Text to paste so that its lines keep their places relative to each other. The
// first line comes without indentation and the others get `target` columns more
// than they had relative to it.
struct Indent {
    int target = 0;     // Columns.
    int width = 4;      // Of a level.
    int tab = 4;        // Of a tab, in the pasted text and in the result.
    bool tabs = false;  // Write tabs.
};
std::string reindent(std::string_view text, const Indent &in);

}  // namespace stc::blocks
