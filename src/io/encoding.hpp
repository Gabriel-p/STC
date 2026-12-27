#pragma once

#include <optional>
#include <string>
#include <string_view>

namespace stc {

// Text is always UTF-8 inside STC. A charset is the iconv name of what a file
// holds on disk; the empty name stands for UTF-8.

// Turns a file's bytes into UTF-8 and returns their charset. UTF-16 is known by
// its byte order mark, which stays in front of the text as U+FEFF. Bytes that
// are not UTF-8 are read as the fallback charset, or as Windows-1252, which
// takes any byte, when that one would not give the same bytes back.
// Returns nothing, with the data unchanged, for binary files.
std::optional<std::string> to_utf8(std::string &data);

// The reverse. False, with the text unchanged, when the charset lacks one of
// its characters.
bool from_utf8(std::string &text, const std::string &charset);

// For the status bar.
std::string charset_label(const std::string &charset, bool bom);

bool charset_known(const std::string &name);
// The charset for files that are not UTF-8. Windows-1252 when the name is unknown.
void set_fallback_charset(const std::string &name);

bool is_ascii(std::string_view text);

// What a save does to a text if the settings ask for it: no blanks at the ends
// of lines, and `last` (a line end, or nothing) after the last line. True if
// that changed anything.
bool tidy(std::string &text, bool trim, std::string_view last);

}  // namespace stc
