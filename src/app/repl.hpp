#pragma once

#include "tools/repl_text.hpp"
#include "tools/spawn.hpp"

#include <Scintilla.h>

#include <filesystem>
#include <memory>
#include <string>

namespace stc {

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
    int from_group = 0;        // Where it was started: traceback locations open there.
};

}  // namespace stc
