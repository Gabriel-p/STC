#include "worker.hpp"

#include <gio/gio.h>

namespace stc {
namespace {
struct Job {
    Task work, done;
};
}  // namespace

void on_main(Task fn) {
    g_idle_add_full(G_PRIORITY_DEFAULT, [](gpointer data) -> gboolean {
        (*static_cast<Task *>(data))();
        return G_SOURCE_REMOVE;
    }, new Task(std::move(fn)), [](gpointer data) { delete static_cast<Task *>(data); });
}

void background(Task work, Task done) {
    GTask *task = g_task_new(nullptr, nullptr, [](GObject *, GAsyncResult *result, gpointer) {
        auto *job = static_cast<Job *>(g_task_get_task_data(G_TASK(result)));
        if (job->done) job->done();
    }, nullptr);
    g_task_set_task_data(task, new Job{std::move(work), std::move(done)},
                         [](gpointer data) { delete static_cast<Job *>(data); });
    g_task_run_in_thread(task, [](GTask *t, gpointer, gpointer data, GCancellable *) {
        auto *job = static_cast<Job *>(data);
        try {
            job->work();
        } catch (...) {
        }
        g_task_return_boolean(t, true);
    });
    g_object_unref(task);
}

Serial::Serial() : thread([this] { loop(); }) {}

Serial::~Serial() {
    {
        std::lock_guard lock(mutex);
        stop = true;
    }
    wake.notify_all();
    thread.join();
}

void Serial::post(Task work, Task done) {
    {
        std::lock_guard lock(mutex);
        queue.emplace_back(std::move(work), std::move(done));
    }
    wake.notify_one();
}

void Serial::drain() {
    std::unique_lock lock(mutex);
    idle.wait(lock, [this] { return queue.empty() && !busy; });
}

void Serial::loop() {
    std::unique_lock lock(mutex);
    for (;;) {
        wake.wait(lock, [this] { return stop || !queue.empty(); });
        if (queue.empty()) return;
        auto [work, done] = std::move(queue.front());
        queue.pop_front();
        busy = true;
        lock.unlock();
        try {
            work();
        } catch (...) {
        }
        if (done) on_main(std::move(done));
        lock.lock();
        busy = false;
        if (queue.empty()) idle.notify_all();
    }
}

}  // namespace stc
