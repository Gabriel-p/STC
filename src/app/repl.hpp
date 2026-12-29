#pragma once

#include "tools/repl_text.hpp"
#include "tools/spawn.hpp"

#include <Scintilla.h>

#include <filesystem>
#include <deque>
#include <memory>
#include <string>

namespace stc {

struct Editor;
sptr_t tail_start(const Editor &e, sptr_t end, sptr_t most);

// A Python process whose input and output are a tab (repl.cpp). The tab's text
// is the output so far, up to output_end, then the input being typed.
struct Repl {
    Process process;
    ReplText text;
    ReplHistory history;
    sptr_t output_end = 0;
    bool interactive = false;  // A prompt, rather than the run of a file.
    bool started = false, ended = false, killed = false;
    bool writing = false;      // STC is changing the text, not the user.
    std::filesystem::path cwd;
    std::string command;       // For the tab's tooltip.
    std::filesystem::path file;  // What it runs; empty for a prompt.
    // From one session to the next (replkeep.cpp).
    std::filesystem::path kept;  // The text of the last session, until the tab is shown.
    bool ran_on = false;         // STC was closed while it ran.
    bool unkept = true;          // The text is not all on the disk.
    std::string kept_input;      // What was typed after it and not sent, as on the disk.
    // Code to run from a file, each once the prompt is back (cells.cpp).
    struct Cell {
        std::string code, file;
        size_t line = 1;
    };
    std::deque<Cell> cells;
    bool cells_known = false;  // Python has the function that runs them.
    int from_group = 0;        // Where it was started: traceback locations open there.
};

}  // namespace stc
