#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

// Python definitions found by reading the text, for when no language server
// runs. Without GTK or Scintilla, so it can be unit tested.
namespace stc::pydef {

struct Definition {
    size_t line = 0, column = 0;  // Of the name, from 0; the column in bytes.
    std::string signature;        // From def or class to the colon; a class adds its __init__.
    std::string doc;              // The docstring, without its indentation.
};

// `def name`, `class name` and module-level `name = …`, in file order.
std::vector<Definition> find(std::string_view text, std::string_view name, size_t most = 20);

// The names in a text, each once: words of three letters or more, or of one
// after a dot. The one at `caret`, which is being typed, does not count there.
struct Word {
    std::string text;
    size_t distance = 0;     // From the caret to the nearest one, in bytes.
    bool attribute = false;  // It follows a dot somewhere.
};
std::vector<Word> words(std::string_view text, size_t caret);

}  // namespace stc::pydef
