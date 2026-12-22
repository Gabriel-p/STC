#pragma once

#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>
#include <utility>

namespace stc {
using Task = std::function<void()>;

// Runs work on a GLib pool thread, then done on the main loop.
void background(Task work, Task done);
// Queues fn on the main loop.
void on_main(Task fn);

// An ordered single-thread queue. Completion callbacks run on the main loop.
class Serial {
public:
    Serial();
    ~Serial();
    Serial(const Serial &) = delete;
    void post(Task work, Task done = {});
    void drain();

private:
    void loop();
    std::mutex mutex;
    std::condition_variable wake, idle;
    std::deque<std::pair<Task, Task>> queue;
    bool stop = false, busy = false;
    std::thread thread;
};

}  // namespace stc
