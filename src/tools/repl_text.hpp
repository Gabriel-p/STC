#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace stc {

// Turns a program's raw output into text for a plain editor view. Colour and
// other escape sequences go, a carriage return starts its line again, as
// progress bars expect, and a backspace takes a character back. Sequences and
// UTF-8 characters split between two reads are kept for the next one.
class ReplText {
public:
    struct Edit {
        bool restart_line = false;  // First delete the unfinished last line of the output,
        size_t back = 0;            // or this many characters from its end.
        std::string text;           // Then append this.
    };
    Edit feed(std::string_view chunk, bool last = false);

private:
    std::string carry;
};

// The commands entered in one REPL. Up and Down step through those that start
// with what was typed.
class ReplHistory {
public:
    void push(std::string command);  // Skips blank commands and repeats of the last one.
    // The input that replaces `input`, for a step of -1 (older) or 1 (newer).
    std::string step(const std::string &input, int direction);

private:
    std::vector<std::string> commands, matches;
    std::string prefix;
    size_t at = 0;
    bool stepping = false;
    const std::string &shown() const { return at < matches.size() ? matches[at] : prefix; }
};

// The NAME=value entries of `env -0`, without what login scripts printed first.
std::vector<std::string> parse_environment(const std::string &output);

}  // namespace stc
