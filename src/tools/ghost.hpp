#pragma once

#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Suggested text shown in grey at the caret, and how it fits what is there.
namespace stc::ghost {

// A part of the caret's line from the caret on.
struct Piece {
    std::string text;
    bool here = false;  // In the file already; the others are suggested.
    bool operator==(const Piece &) const = default;
};

struct Shown {
    std::vector<Piece> line;         // Up to the first line end.
    std::vector<std::string> below;  // The lines after it.
    std::string rest;                // All that is suggested from the caret on.
};

// text is what a suggestion puts in place of a part of the file, before and
// after what that part has on both sides of the caret now, and tail what follows
// it on its line. Nothing when the suggestion does not go on from what is there.
// Every line end is \n.
std::optional<Shown> fit(std::string_view text, std::string_view before, std::string_view after, std::string_view tail);

// The same to draw: rows that fit in the width, the first one in what is left at
// the caret. A line with text of the file in it is left as it is.
struct Laid {
    std::vector<Piece> line;
    std::vector<std::string> below;
};
Laid lay(const Shown &s, double first, double whole, const std::function<double(const std::string &)> &width);

// How much of rest its next word is, with the blanks before it.
size_t next_word(std::string_view rest);
// How many bytes after the caret the first ones of rest take the place of.
size_t replaced(const Shown &s, size_t bytes);

// Whether a suggestion is of use here: nothing but closing signs follows on the line.
bool open_end(std::string_view tail);

// Whether a file usually holds passwords or keys, going by its name and folder.
bool secret(const std::filesystem::path &file);

// Gets the newest server of GitHub Copilot, from npm: python3 -I -c kFetch FOLDER. Prints
// "size N" and "got N" in megabytes, then "ok VERSION", "same VERSION" or
// "error REASON".
extern const char *const kFetch;

}  // namespace stc::ghost
