#pragma once

#include "app/settings.hpp"
#include "tools/lsp.hpp"

#include <Scintilla.h>

#include <filesystem>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace stc {

namespace fs = std::filesystem;
struct Buffer;

// The interpreter used for runs and type analysis.
struct PythonEnv {
    fs::path python;       // Interpreter executable.
    fs::path prefix;       // Its sys.prefix: the virtual environment folder, or /usr for a system one.
    bool venv = false;
    std::string origin;    // How it was found, as a REPL's first line says.
    bool detected = false;  // A .venv found near the file, which nobody chose.
    bool named = false;     // The settings name it, so its tools may run.
    std::string problem;   // What is wrong with python_venv_path, if anything.
    std::string version;   // From pyvenv.cfg or the executable name, such as 3.12.
    std::string label(const fs::path &root) const;
};

// A change endpoint in UTF-8 bytes and UTF-16 code units, before the change.
struct LspPos {
    int64_t line = 0, col8 = 0, col16 = 0;
};
struct TextChange {
    LspPos start, end;
    std::string text;
};

struct Diagnostic {
    sptr_t start = 0, end = 0;  // Byte positions, moved with later edits.
    int severity = 1;           // 1 error, 2 warning, 3 information, 4 hint.
    std::string message, code, source;
    int server = 0;             // Index into PythonWorkspace::servers.
    json::Value raw;            // As received, for code actions.
    bool operator==(const Diagnostic &o) const {
        return start == o.start && end == o.end && severity == o.severity && message == o.message &&
               server == o.server;
    }
};

// Language servers for one root folder. Server 0 is the type checker (ty or
// Pyright), server 1 is Ruff. Either may be absent. For files that are not
// Python they are the ones of `general`, in that order.
struct PythonWorkspace {
    static constexpr int types = 0, lint = 1;
    fs::path root;
    std::vector<ServerPrefs> general;  // As in the settings; empty for Python.
    PythonEnv env;
    std::string checker;  // ty, pyright or none.
    std::unique_ptr<LspClient> servers[2];
    std::set<Buffer *> opened[2];
    std::string missing[2];  // Setup hint when a tool was not found.
    bool blocked[2] = {false, false};  // Found, but only among those tools.
    std::string untrusted;   // Project tools left unused until the project is trusted.
    fs::path tool_path[2];
};

}  // namespace stc
