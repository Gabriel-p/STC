#include "tools/spawn.hpp"

#include <glib.h>
#include <glib-unix.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cerrno>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <thread>

extern char **environ;

namespace stc {

bool spawn_in_group(const SpawnOptions &options, int in, int out, int err, pid_t &pid, std::string &error) {
    static const bool ignore_sigpipe = [] {
        signal(SIGPIPE, SIG_IGN);
        return true;
    }();
    (void)ignore_sigpipe;
    if (options.argv.empty()) {
        error = "no command";
        return false;
    }
    std::vector<std::string> env;
    std::vector<std::string> inherited = options.base;
    if (inherited.empty())
        for (char **e = environ; *e; ++e) inherited.emplace_back(*e);
    for (const auto &item : inherited) {
        const std::string name = item.substr(0, item.find('='));
        bool drop = false;
        for (const auto &u : options.unset) drop |= name == u;
        for (const auto &[k, v] : options.env) drop |= name == k;
        if (!drop) env.push_back(item);
    }
    for (const auto &[k, v] : options.env) env.push_back(k + "=" + v);
    std::vector<char *> envp, argv;
    for (auto &e : env) envp.push_back(e.data());
    envp.push_back(nullptr);
    std::vector<std::string> args = options.argv;
    for (auto &a : args) argv.push_back(a.data());
    argv.push_back(nullptr);

    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_adddup2(&actions, in, 0);
    posix_spawn_file_actions_adddup2(&actions, out, 1);
    posix_spawn_file_actions_adddup2(&actions, err, 2);
    if (!options.cwd.empty()) posix_spawn_file_actions_addchdir_np(&actions, options.cwd.c_str());
    posix_spawnattr_t attr;
    posix_spawnattr_init(&attr);
    sigset_t defaults, none;
    sigemptyset(&defaults);
    sigaddset(&defaults, SIGPIPE);
    sigaddset(&defaults, SIGINT);
    sigaddset(&defaults, SIGTERM);
    sigemptyset(&none);
    posix_spawnattr_setsigdefault(&attr, &defaults);
    posix_spawnattr_setsigmask(&attr, &none);
    posix_spawnattr_setpgroup(&attr, 0);
    posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETPGROUP | POSIX_SPAWN_SETSIGDEF | POSIX_SPAWN_SETSIGMASK);
    const int rc = posix_spawn(&pid, argv[0], &actions, &attr, argv.data(), envp.data());
    posix_spawn_file_actions_destroy(&actions);
    posix_spawnattr_destroy(&attr);
    if (rc != 0) {
        error = std::strerror(rc);
        return false;
    }
    return true;
}

bool is_executable(const std::filesystem::path &p) {
    return !p.empty() && g_file_test(p.c_str(), G_FILE_TEST_IS_EXECUTABLE) &&
           !g_file_test(p.c_str(), G_FILE_TEST_IS_DIR);
}

std::filesystem::path find_on_path(const std::string &name) {
    char *found = g_find_program_in_path(name.c_str());
    std::filesystem::path out = found ? found : "";
    g_free(found);
    return out;
}

std::string run_captured(const SpawnOptions &options, int timeout_ms, std::string &error) {
    error.clear();
    int out[2];
    if (pipe2(out, O_CLOEXEC) != 0) {
        error = std::strerror(errno);
        return {};
    }
    const int null = ::open("/dev/null", O_RDWR | O_CLOEXEC);
    pid_t pid = -1;
    const bool ok = spawn_in_group(options, null, out[1], null, pid, error);
    if (null >= 0) ::close(null);
    ::close(out[1]);
    if (!ok) {
        ::close(out[0]);
        return {};
    }
    std::string text;
    const gint64 deadline = g_get_monotonic_time() + timeout_ms * gint64(1000);
    bool ended = false;
    while (!ended) {
        const gint64 left = (deadline - g_get_monotonic_time()) / 1000;
        if (left <= 0) break;
        pollfd wait{out[0], POLLIN, 0};
        if (::poll(&wait, 1, static_cast<int>(left)) <= 0) continue;
        char buf[16384];
        const ssize_t n = ::read(out[0], buf, sizeof buf);
        if (n < 0 && errno == EINTR) continue;
        if (n > 0) text.append(buf, static_cast<size_t>(n));
        else ended = true;
    }
    ::close(out[0]);
    int status = 0;
    pid_t reaped = 0;
    while (ended && (reaped = ::waitpid(pid, &status, WNOHANG)) == 0) {
        if (g_get_monotonic_time() < deadline) g_usleep(1000);
        else ended = false;  // It closed its output but still runs.
    }
    if (reaped == 0) {
        ::kill(-pid, SIGKILL);
        while (::waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
    }
    if (!ended) error = "it did not finish in time";
    else if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) error = "it failed";
    return error.empty() ? text : std::string();
}

// ── Process ─────────────────────────────────────────────────────────────

namespace {
constexpr size_t kMaxPending = 4u << 20;  // Output held for the main thread; older text is dropped.
constexpr size_t kMaxWaiting = 128u << 10;  // The same for an interactive child, which then waits.
}

struct Process::State {
    Process *owner = nullptr;  // Main thread only. Null once the process object is gone.
    pid_t pid = -1;
    int out = -1;
    std::mutex lock;
    std::string pending;
    bool dropped = false, scheduled = false, reader_done = false;
    bool interactive = false;
    std::condition_variable room;  // Interactive: output was taken, or nobody wants it.
    bool abandoned = false, child_gone = false;
    gint64 delivered = 0;  // When output last reached the main thread.
    // Main thread.
    bool exited = false, reported = false;
    int status = 0;
    int in = -1;            // An interactive child's stdin.
    std::string unwritten;  // Input its pipe has no room for yet.
    guint writable = 0;
};

namespace {
using StatePtr = std::shared_ptr<Process::State>;

void deliver(const StatePtr &st);

void schedule(const StatePtr &st, guint delay_ms) {
    // Caller holds the lock.
    if (st->scheduled) return;
    st->scheduled = true;
    g_timeout_add_full(G_PRIORITY_DEFAULT_IDLE, delay_ms, [](gpointer data) -> gboolean {
        deliver(*static_cast<StatePtr *>(data));
        return G_SOURCE_REMOVE;
    }, new StatePtr(st), [](gpointer data) { delete static_cast<StatePtr *>(data); });
}

void deliver(const StatePtr &st) {
    std::string chunk;
    bool done;
    {
        std::lock_guard guard(st->lock);
        st->scheduled = false;
        chunk.swap(st->pending);
        if (st->dropped) chunk = "[… earlier output dropped …]\n" + chunk;
        st->dropped = false;
        st->delivered = g_get_monotonic_time();
        done = st->reader_done;
    }
    st->room.notify_all();
    if (!chunk.empty() && st->owner && st->owner->on_output) st->owner->on_output(chunk);
    if (done && st->exited && !st->reported) {
        st->reported = true;
        if (st->owner && st->owner->on_exit) st->owner->on_exit(st->status);
    }
}

void interactive_reader(StatePtr st) {
    char buf[16384];
    for (;;) {
        pollfd wait{st->out, POLLIN, 0};
        const int ready = ::poll(&wait, 1, 100);
        if (ready < 0 && errno == EINTR) continue;
        if (ready == 0) {
            // Programs the child left behind may hold the pipe open.
            std::lock_guard guard(st->lock);
            if (!st->child_gone) continue;
        }
        const ssize_t n = ready > 0 ? ::read(st->out, buf, sizeof buf) : 0;
        if (n < 0 && errno == EINTR) continue;
        std::unique_lock guard(st->lock);
        if (n <= 0 || st->abandoned) {
            st->reader_done = true;
            schedule(st, 0);
            break;
        }
        st->pending.append(buf, static_cast<size_t>(n));
        // Answers show at once; a stream of output is gathered.
        const gint64 since = (g_get_monotonic_time() - st->delivered) / 1000;
        schedule(st, since >= 50 ? 1 : static_cast<guint>(50 - since));
        st->room.wait(guard, [&] { return st->pending.size() < kMaxWaiting || st->abandoned; });
    }
    ::close(st->out);
}

void reader(StatePtr st) {
    char buf[16384];
    for (;;) {
        const ssize_t n = ::read(st->out, buf, sizeof buf);
        if (n < 0 && errno == EINTR) continue;
        std::lock_guard guard(st->lock);
        if (n <= 0) {
            st->reader_done = true;
            schedule(st, 0);
            break;
        }
        st->pending.append(buf, static_cast<size_t>(n));
        if (st->pending.size() > kMaxPending) {
            st->pending.erase(0, st->pending.size() - kMaxPending / 2);
            st->dropped = true;
        }
        schedule(st, 50);
    }
    ::close(st->out);
}
}  // namespace

Process::Process() : state(std::make_shared<State>()) {
    state->owner = this;
}

Process::~Process() {
    state->owner = nullptr;
    if (state->pid > 0 && !state->exited) ::kill(-state->pid, SIGKILL);
    if (state->writable) g_source_remove(state->writable);
    if (state->in >= 0) ::close(state->in);
    {
        std::lock_guard guard(state->lock);
        state->abandoned = true;
    }
    state->room.notify_all();
}

bool Process::start(const SpawnOptions &options, std::string &error, bool interactive) {
    int out[2], in[2] = {-1, -1};
    if (pipe2(out, O_CLOEXEC) != 0) {
        error = std::strerror(errno);
        return false;
    }
    if (interactive && pipe2(in, O_CLOEXEC) != 0) {
        error = std::strerror(errno);
        ::close(out[0]);
        ::close(out[1]);
        return false;
    }
    const int null = interactive ? in[0] : ::open("/dev/null", O_RDONLY | O_CLOEXEC);
    pid_t pid = -1;
    const bool ok = spawn_in_group(options, null, out[1], out[1], pid, error);
    if (null >= 0) ::close(null);
    ::close(out[1]);
    if (!ok) {
        ::close(out[0]);
        if (in[1] >= 0) ::close(in[1]);
        return false;
    }
    state->pid = pid;
    state->out = out[0];
    state->interactive = interactive;
    if (interactive) {
        state->in = in[1];
        ::fcntl(in[1], F_SETFL, ::fcntl(in[1], F_GETFL) | O_NONBLOCK);
    }
    std::thread(interactive ? interactive_reader : reader, state).detach();
    g_child_watch_add_full(G_PRIORITY_DEFAULT, pid, [](GPid pid, gint status, gpointer data) {
        StatePtr st = *static_cast<StatePtr *>(data);
        g_spawn_close_pid(pid);
        st->exited = true;
        st->status = status;
        // Helpers left in its group would keep the output open.
        if (!st->interactive) ::kill(-pid, SIGKILL);
        std::lock_guard guard(st->lock);
        st->child_gone = true;
        schedule(st, 0);
    }, new StatePtr(state), [](gpointer data) { delete static_cast<StatePtr *>(data); });
    return true;
}

// Writes what the pipe takes. False when some input is left for later.
static bool write_input(Process::State &st) {
    while (!st.unwritten.empty()) {
        const ssize_t n = ::write(st.in, st.unwritten.data(), st.unwritten.size());
        if (n < 0 && errno == EINTR) continue;
        if (n < 0 && errno == EAGAIN) return false;
        if (n < 0) st.unwritten.clear();  // The child closed its input.
        else st.unwritten.erase(0, static_cast<size_t>(n));
    }
    return true;
}

void Process::write(const std::string &text) {
    if (state->in < 0 || state->exited) return;
    state->unwritten += text;
    if (state->writable || write_input(*state)) return;
    // The source goes with this object, before the state does.
    state->writable = g_unix_fd_add(state->in, GIOCondition(G_IO_OUT | G_IO_ERR | G_IO_HUP),
                                    [](gint, GIOCondition, gpointer data) -> gboolean {
        auto *st = static_cast<State *>(data);
        if (!write_input(*st)) return G_SOURCE_CONTINUE;
        st->writable = 0;
        return G_SOURCE_REMOVE;
    }, state.get());
}

void Process::kill(int signal) {
    if (state->pid > 0 && !state->exited) ::kill(-state->pid, signal);
}

pid_t Process::pid() const {
    return state->pid;
}

bool Process::running() const {
    return state->pid > 0 && !state->exited;
}

}  // namespace stc
