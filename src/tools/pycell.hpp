#pragma once

#include <cstddef>
#include <string>
#include <string_view>

// Code sent from a file to the prompt of a running Python. A prompt on a pipe
// takes a block to be over at its first blank line, so the code goes as one line
// that hands it to a function. Without GTK, so it can be unit tested.
namespace stc::pycell {

// Defines that function. It runs code as if it stood in the file, from a line
// counted from 1, and shows the value of a last expression as the prompt does.
std::string helper();
std::string run(std::string_view code, std::string_view file, size_t line);

// What the REPL shows for it: the code as if it had been typed, up to some lines.
std::string shown(std::string_view code);

std::string literal(std::string_view text);  // As a Python string.

}  // namespace stc::pycell
