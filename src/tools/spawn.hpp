#pragma once

#include <sys/types.h>

#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace stc {

struct SpawnOptions {
    std::vector<std::string> argv;  // argv[0] must be an absolute path.
    std::vector<std::pair<std::string, std::string>> env;  // Added to or replacing the inherited environment.
    std::vector<std::string> unset;  // Removed from the inherited environment.
    std::string cwd;
    std::vector<std::string> base = {};  // NAME=value entries to use instead of the inherited environment, if any.
};

// Starts a child in a new process group with the given descriptors as stdin,
// stdout and stderr, signals at their defaults and none blocked.
bool spawn_in_group(const SpawnOptions &options, int in, int out, int err, pid_t &pid, std::string &error);

bool is_executable(const std::filesystem::path &p);
std::filesystem::path find_on_path(const std::string &name);

// Any thread: runs a command with no input and returns its stdout. On failure,
// or when it is not done in time, kills its process group and sets error.
std::string run_captured(const SpawnOptions &options, int timeout_ms, std::string &error);

// A command whose merged stdout and stderr arrive on the main loop in chunks,
// for builds and other one-shot tools. A reader thread drains the output, so a
// flood of text never blocks the child or the main thread.
//
// An interactive one also takes input. It loses no output: a child that writes
// faster than the main loop takes it waits, as it would on a terminal. Programs
// it started keep running after it exits.
class Process {
public:
    Process();
    ~Process();  // Kills the child's process group.
    Process(const Process &) = delete;
    Process &operator=(const Process &) = delete;

    bool start(const SpawnOptions &options, std::string &error, bool interactive = false);
    void write(const std::string &text);  // To an interactive child's stdin. Never blocks.
    void kill(int signal);  // The whole process group.
    pid_t pid() const;
    bool running() const;

    // Main thread. Output arrives at most every 50 ms; the exit status after the last output.
    std::function<void(const std::string &chunk)> on_output;
    std::function<void(int status)> on_exit;

    struct State;

private:
    std::shared_ptr<State> state;
};

}  // namespace stc
