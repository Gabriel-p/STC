#include "tools/pipe.hpp"

#include <glib.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/uio.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <mutex>
#include <thread>
#include <utility>

namespace stc {

constexpr size_t kTail = 64 * 1024;
constexpr size_t kMaxMessage = 256u << 20;
constexpr gint64 kBudgetUs = 2000;  // Main-loop time per delivery callback.
constexpr size_t kPiece = 64 * 1024;  // Written at once, so that a slow child is seen to read.

JsonPipe::Limits JsonPipe::limits;

struct JsonPipe::State {
    JsonPipe *owner = nullptr;  // Main thread only. Null once the pipe is destroyed.
    pid_t pid = -1;
    int in = -1, out = -1, err = -1;

    std::mutex lock;
    std::condition_variable wake;
    struct Waiting {
        json::Value message;
        size_t size;  // About how many bytes it holds.
        std::string instead;
    };
    std::deque<Waiting> outbox;
    size_t waiting = 0;  // The sum of those.
    bool stop = false, stalled = false;
    std::atomic<gint64> moved{0};  // When the child last read something, or had nothing to read.
    std::deque<json::Value> inbox;
    bool scheduled = false, reader_done = false;
    std::string tail;  // Last kTail bytes of stderr.

    // Main thread.
    bool exited = false, reported = false;
    int status = 0;
};

namespace {

using StatePtr = std::shared_ptr<JsonPipe::State>;

// About how much memory a message takes.
size_t cost(const json::Value &v) {
    size_t sum = sizeof v + v.s.size();
    for (const auto &item : v.a) sum += cost(item);
    for (const auto &[key, item] : v.o) sum += sizeof key + key.size() + cost(item);
    return sum;
}

bool write_all(int fd, const std::string &header, const std::string &body, std::atomic<gint64> &moved) {
    // The header goes with the start of the body, in one write.
    size_t head = 0, at = 0;
    while (head < header.size() || at < body.size()) {
        const iovec parts[2] = {{const_cast<char *>(header.data()) + head, header.size() - head},
                                {const_cast<char *>(body.data()) + at, std::min(body.size() - at, kPiece)}};
        const ssize_t n = ::writev(fd, parts, 2);
        if (n < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        moved = g_get_monotonic_time();
        const size_t taken = std::min(static_cast<size_t>(n), header.size() - head);
        head += taken;
        at += static_cast<size_t>(n) - taken;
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

void write_messages(const StatePtr &st) {
    for (;;) {
        json::Value message;
        {
            std::unique_lock guard(st->lock);
            st->wake.wait(guard, [&] { return st->stop || !st->outbox.empty(); });
            if (st->stop) break;
            message = std::move(st->outbox.front().message);
            st->waiting -= st->outbox.front().size;
            st->outbox.pop_front();
            st->moved = g_get_monotonic_time();
        }
        std::string body = json::write(message);
        message = {};
        const std::string header = "Content-Length: " + std::to_string(body.size()) + "\r\n\r\n";
        if (!write_all(st->in, header, body, st->moved)) break;
    }
}

void writer(StatePtr st) {
    try {
        write_messages(st);
    } catch (const std::bad_alloc &) {
        // The child sees the end of its input, and leaves.
    }
    ::close(st->in);
}

void read_messages(const StatePtr &st) {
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
}

void reader(StatePtr st) {
    try {
        read_messages(st);
    } catch (const std::bad_alloc &) {
        // The child cannot write any more, and leaves.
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
    if (watch) g_source_remove(watch);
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
    state->moved = g_get_monotonic_time();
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

void JsonPipe::send(json::Value message, std::string instead) {
    const size_t size = cost(message);
    if (over()) return;
    json::Value useless;
    bool much = false;
    {
        std::lock_guard guard(state->lock);
        if (state->stop || state->stalled) return;
        if (!instead.empty() && !state->outbox.empty() && state->outbox.back().instead == instead) {
            auto &last = state->outbox.back();
            state->waiting += size - last.size;
            useless = std::exchange(last.message, std::move(message));
            last.size = size;
        } else {
            state->waiting += size;
            state->outbox.push_back({std::move(message), size, std::move(instead)});
        }
        much = state->waiting > limits.waiting;
    }
    state->wake.notify_one();
    if (much && !watch)
        watch = g_timeout_add(static_cast<guint>(std::clamp<int64_t>(limits.still_us / 4000, 10, 1000)), [](gpointer data) -> gboolean {
            auto *pipe = static_cast<JsonPipe *>(data);
            bool more = !pipe->over();
            if (more) {
                std::lock_guard guard(pipe->state->lock);
                more = !pipe->state->stop && !pipe->state->exited && pipe->state->waiting > limits.waiting;
            }
            if (!more) pipe->watch = 0;
            return more;
        }, this);
}

bool JsonPipe::over() {
    std::deque<State::Waiting> dropped;
    {
        std::lock_guard guard(state->lock);
        if (state->stop || state->stalled) return state->stalled;
        // One message of any size gets through: only what waits already counts.
        const bool still = g_get_monotonic_time() - state->moved > limits.still_us;
        if (!(state->waiting > limits.waiting && still) && !(state->waiting > limits.most && state->outbox.size() > 1)) return false;
        state->stalled = true;
        state->waiting = 0;
        dropped.swap(state->outbox);
    }
    kill(SIGKILL);
    return true;
}

size_t JsonPipe::queued() const {
    std::lock_guard guard(state->lock);
    return state->outbox.size();
}

bool JsonPipe::stalled() const {
    std::lock_guard guard(state->lock);
    return state->stalled;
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
