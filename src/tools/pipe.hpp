#pragma once

#include "tools/json.hpp"
#include "tools/spawn.hpp"

#include <sys/types.h>

#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace stc {

// A child process that exchanges Content-Length framed JSON messages over
// stdio, as the language server protocol does. Worker threads write stdin,
// parse stdout and drain stderr, so a slow, silent or noisy child never blocks
// the main thread. Messages and the exit status arrive on the main loop.
class JsonPipe {
public:
    using Options = SpawnOptions;

    JsonPipe();
    ~JsonPipe();  // Kills the child's process group.
    JsonPipe(const JsonPipe &) = delete;
    JsonPipe &operator=(const JsonPipe &) = delete;

    bool start(const Options &options, std::string &error);
    // Queues a message. Serialization and writing happen on the writer thread.
    // A child that lets too much wait, and reads none of it, is killed. A message
    // takes the place of the one queued just before it if both have the same
    // `instead`: a file's whole text makes the one before it useless.
    void send(json::Value message, std::string instead = {});
    size_t queued() const;  // Messages.
    bool stalled() const;  // It was, for that.
    struct Limits {
        size_t waiting = 64u << 20;       // Bytes, not counting what is being written.
        int64_t still_us = 10'000'000;    // Without reading anything.
        size_t most = size_t(256) << 20;  // Also of a child that reads, only too slowly.
    };
    static Limits limits;  // Main thread.
    // Signals the child's process group.
    void kill(int signal);
    pid_t pid() const;
    bool running() const;
    std::string stderr_tail() const;  // The last 64 KiB of stderr.

    // Main thread. Message delivery stops when the callback owner destroys the pipe.
    std::function<void(json::Value)> on_message;
    std::function<void(int status)> on_exit;  // After every message has been delivered.

    struct State;

private:
    bool over();  // Kills the child if too much waits.
    unsigned watch = 0;  // Looks at the queue also while nothing is sent.
    std::shared_ptr<State> state;
};

}  // namespace stc
