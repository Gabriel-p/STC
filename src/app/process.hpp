#pragma once

// Process-wide facts and hooks for the personal beta: how this STC was
// started, crash reports, the warning log and restarts.

#include <filesystem>
#include <string>

namespace stc::process {

struct Info {
    std::string version;   // As printed by --version.
    std::string exe;       // Real path of the running binary.
    std::string relaunch;  // Path it was started as, which may be a symbolic link.
    std::string state_dir; // ~/.local/state/stc or STC_STATE_DIR.
    std::string restarted_from;  // Version before an "STC: Restart", else empty.
};

// Call first in main(). Installs the crash handler and the warning log.
void init(int argc, char **argv);
const Info &info();

// A file or folder of data/, beside the binary or above its build folder; empty
// if there is none.
std::filesystem::path data_file(const std::string &name);

// Identifies the build: version, real path and launch path, one per line.
// A second launch compares it with the running instance's.
std::string build_id();

// "STC: Restart" asks for this. main() runs the target, or the path this
// process was started as, once the window has closed and everything is saved.
// A project's window comes back with the project.
void request_restart(const std::string &target, const std::string &project);
void cancel_restart();
bool restart_pending();
[[noreturn]] void exec_restart();

// Starts another STC for a file, before this one has a display.
void start(const std::string &file);

}  // namespace stc::process
