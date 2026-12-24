#pragma once

#include <string>
#include <string_view>
#include <vector>

// The names a file defines, for Go to Symbol in Project. Without GTK or
// Scintilla, so it can be unit tested.
namespace stc::symbols {

enum class Kind { None, Python, LaTeX, BibTeX };
Kind kind_of(std::string_view path);  // By its ending.

struct Symbol {
    std::string name;
    std::string what;    // def, class, section, label or the type of an entry.
    std::string within;  // The classes and functions around it.
    size_t line = 0, column = 0;  // From 0; the column in bytes.
};

std::vector<Symbol> find(std::string_view text, Kind kind);

}  // namespace stc::symbols
