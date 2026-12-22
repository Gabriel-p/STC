#include "tools/pipe.hpp"

#include <glib.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/uio.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cerrno>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <mutex>
#include <thread>

namespace stc {

constexpr size_t kTail = 64 * 1024;
constexpr size_t kMaxMessage = 256u << 20;
constexpr gint64 kBudgetUs = 2000;  // Main-loop time per delivery callback.

struct JsonPipe::State {
    JsonPipe *owner = nullptr;  // Main thread only. Null once the pipe is destroyed.
    pid_t pid = -1;
    int in = -1, out = -1, err = -1;

    std::mutex lock;
    std::condition_variable wake;
    std::deque<json::Value> outbox;
    bool closing_input = false, stop = false;
    std::deque<json::Value> inbox;
    bool scheduled = false, reader_done = false;
    std::string tail;  // Last kTail bytes of stderr.

    // Main thread.
    bool exited = false, reported = false;
    int status = 0;
};

namespace {

using StatePtr = std::shared_ptr<JsonPipe::State>;

bool write_all(int fd, const std::string &header, const std::string &body) {
    iovec parts[2] = {{const_cast<char *>(header.data()), header.size()},
                      {const_cast<char *>(body.data()), body.size()}};
    int first = 0;
    while (first < 2) {
        const ssize_t n = ::writev(fd, parts + first, 2 - first);
        if (n < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        size_t left = static_cast<size_t>(n);
        while (first < 2 && left >= parts[first].iov_len) {
            left -= parts[first].iov_len;
            ++first;
        }
        if (first < 2) {
            parts[first].iov_base = static_cast<char *>(parts[first].iov_base) + left;
            parts[first].iov_len -= left;
        }
    }
    return true;
}

void report_exit(const StatePtr &st) {
    bool idle = false;
    {
        std::lock_guard guard(st->lock);
        idle = st->reader_done && st->inbox.empty();
    }
    if (!st->exited || !idle || st->reported) return;
    st->reported = true;
    if (st->owner && st->owner->on_exit) st->owner->on_exit(st->status);
}

gboolean deliver(gpointer data) {
    StatePtr st = *static_cast<StatePtr *>(data);
    const gint64 start = g_get_monotonic_time();
    for (;;) {
        json::Value message;
        {
            std::lock_guard guard(st->lock);
            if (st->inbox.empty()) {
                st->scheduled = false;
                break;
            }
            message = std::move(st->inbox.front());
            st->inbox.pop_front();
        }
        if (!st->owner) continue;  // Drain without delivering.
        if (st->owner->on_message) st->owner->on_message(std::move(message));
        if (g_get_monotonic_time() - start > kBudgetUs) {
            std::lock_guard guard(st->lock);
            if (!st->inbox.empty()) return G_SOURCE_CONTINUE;
            st->scheduled = false;
            break;
        }
    }
    report_exit(st);
    return G_SOURCE_REMOVE;
}

// Any thread, with st->lock held.
void schedule(const StatePtr &st) {
    if (st->scheduled) return;
    st->scheduled = true;
    g_idle_add_full(G_PRIORITY_DEFAULT_IDLE, deliver, new StatePtr(st),
                    [](gpointer data) { delete static_cast<StatePtr *>(data); });
}

void writer(StatePtr st) {
    for (;;) {
        json::Value message;
        {
            std::unique_lock guard(st->lock);
            st->wake.wait(guard, [&] { return st->stop || st->closing_input || !st->outbox.empty(); });
            if (st->stop || st->outbox.empty()) break;
            message = std::move(st->outbox.front());
            st->outbox.pop_front();
        }
        const std::string body = json::write(message);
        const std::string header = "Content-Length: " + std::to_string(body.size()) + "\r\n\r\n";
        if (!write_all(st->in, header, body)) break;
    }
    ::close(st->in);
}

void reader(StatePtr st) {
    std::string buffer;
    size_t used = 0;  // Bytes of buffer already consumed.
    char chunk[65536];
    bool broken = false;
    for (;;) {
        const ssize_t n = ::read(st->out, chunk, sizeof chunk);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        if (broken) continue;  // Drain until EOF.
        buffer.append(chunk, static_cast<size_t>(n));
        std::vector<json::Value> parsed;
        for (;;) {
            const size_t header_end = buffer.find("\r\n\r\n", used);
            if (header_end == std::string::npos) break;
            size_t length = SIZE_MAX;
            for (size_t line = used; line < header_end;) {
                size_t eol = buffer.find("\r\n", line);
                if (eol == std::string::npos || eol > header_end) eol = header_end;
                const std::string_view field(buffer.data() + line, eol - line);
                if (field.size() > 15 && g_ascii_strncasecmp(field.data(), "content-length:", 15) == 0)
                    length = std::strtoull(std::string(field.substr(15)).c_str(), nullptr, 10);
                line = eol + 2;
            }
            if (length == SIZE_MAX || length > kMaxMessage) {
                broken = true;
                break;
            }
            const size_t body = header_end + 4;
            if (buffer.size() - body < length) break;
            json::Value message;
            std::string error;
            if (json::parse(std::string_view(buffer).substr(body, length), message, &error)) {
                parsed.push_back(std::move(message));
            } else {
                std::lock_guard guard(st->lock);
                st->tail += "\n[STC] Unreadable message from the server: " + error + "\n";
            }
            used = body + length;
        }
        if (used) {
            buffer.erase(0, used);
            used = 0;
        }
        std::lock_guard guard(st->lock);
        if (broken) st->tail += "\n[STC] Malformed message header; ignoring further output.\n";
        if (parsed.empty()) continue;
        for (auto &m : parsed) st->inbox.push_back(std::move(m));
        schedule(st);
    }
    ::close(st->out);
    std::lock_guard guard(st->lock);
    st->reader_done = true;
    schedule(st);
}

void drain_stderr(StatePtr st) {
    char chunk[16384];
    for (;;) {
        const ssize_t n = ::read(st->err, chunk, sizeof chunk);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        std::lock_guard guard(st->lock);
        st->tail.append(chunk, static_cast<size_t>(n));
        if (st->tail.size() > 2 * kTail) st->tail.erase(0, st->tail.size() - kTail);
    }
    ::close(st->err);
}

}  // namespace

JsonPipe::JsonPipe() : state(std::make_shared<State>()) {
    state->owner = this;
}

JsonPipe::~JsonPipe() {
    state->owner = nullptr;
    {
        std::lock_guard guard(state->lock);
        state->stop = true;
    }
    state->wake.notify_all();
    if (state->pid > 0 && !state->exited) ::kill(-state->pid, SIGKILL);
}

bool JsonPipe::start(const Options &options, std::string &error) {
    if (options.argv.empty()) {
        error = "no command";
        return false;
    }
    int in[2], out[2], err[2];
    if (pipe2(in, O_CLOEXEC) != 0) {
        error = std::strerror(errno);
        return false;
    }
    if (pipe2(out, O_CLOEXEC) != 0) {
        error = std::strerror(errno);
        ::close(in[0]);
        ::close(in[1]);
        return false;
    }
    if (pipe2(err, O_CLOEXEC) != 0) {
        error = std::strerror(errno);
        for (int fd : {in[0], in[1], out[0], out[1]}) ::close(fd);
        return false;
    }

    pid_t pid = -1;
    const bool ok = spawn_in_group(options, in[0], out[1], err[1], pid, error);
    ::close(in[0]);
    ::close(out[1]);
    ::close(err[1]);
    if (!ok) {
        ::close(in[1]);
        ::close(out[0]);
        ::close(err[0]);
        return false;
    }
    state->pid = pid;
    state->in = in[1];
    state->out = out[0];
    state->err = err[0];
    std::thread(writer, state).detach();
    std::thread(reader, state).detach();
    std::thread(drain_stderr, state).detach();
    g_child_watch_add_full(G_PRIORITY_DEFAULT, pid, [](GPid pid, gint status, gpointer data) {
        StatePtr st = *static_cast<StatePtr *>(data);
        g_spawn_close_pid(pid);
        st->exited = true;
        st->status = status;
        ::kill(-pid, SIGKILL);  // Helpers in its group would keep stdout open.
        report_exit(st);
    }, new StatePtr(state), [](gpointer data) { delete static_cast<StatePtr *>(data); });
    return true;
}

void JsonPipe::send(json::Value message) {
    {
        std::lock_guard guard(state->lock);
        if (state->closing_input || state->stop) return;
        state->outbox.push_back(std::move(message));
    }
    state->wake.notify_one();
}

void JsonPipe::close_input() {
    {
        std::lock_guard guard(state->lock);
        state->closing_input = true;
    }
    state->wake.notify_one();
}

void JsonPipe::kill(int signal) {
    if (state->pid > 0 && !state->exited) ::kill(-state->pid, signal);
}

pid_t JsonPipe::pid() const {
    return state->pid;
}

bool JsonPipe::running() const {
    return state->pid > 0 && !state->exited;
}

std::string JsonPipe::stderr_tail() const {
    std::lock_guard guard(state->lock);
    return state->tail.size() > kTail ? state->tail.substr(state->tail.size() - kTail) : state->tail;
}

}  // namespace stc
