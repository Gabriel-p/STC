#include "app/process.hpp"

#include <glib.h>
#include <glib/gstdio.h>

#include <execinfo.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#include <climits>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>

namespace stc::process {
namespace {
Info facts;
std::string restart_target;
std::string restart_project;
bool restart_wanted = false;

// Filled before any crash, so the handler only calls async-signal-safe functions.
char crash_dir[PATH_MAX];
char crash_file[PATH_MAX];
char crash_head[PATH_MAX * 3];
char log_file[PATH_MAX];
alignas(16) char alt_stack[64 * 1024];

void put(int fd, const char *text) {
    size_t n = std::strlen(text);
    while (n) {
        const ssize_t w = ::write(fd, text, n);
        if (w <= 0) return;
        text += w;
        n -= static_cast<size_t>(w);
    }
}

void on_crash(int sig) {
    ::mkdir(crash_dir, 0700);
    const int fd = ::open(crash_file, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd >= 0) {
        put(fd, crash_head);
        char number[16];
        int i = sizeof number - 1;
        number[i] = '\0';
        int v = sig;
        do {
            number[--i] = static_cast<char>('0' + v % 10);
            v /= 10;
        } while (v && i > 0);
        put(fd, number + i);
        put(fd, "\nbacktrace:\n");
        void *frames[64];
        const int count = ::backtrace(frames, 64);
        ::backtrace_symbols_fd(frames, count, fd);
        ::fsync(fd);
        ::close(fd);
    }
    ::signal(sig, SIG_DFL);
    ::raise(sig);
}

// SIGXFSZ would end STC when a write passes the file size limit. With a
// handler instead, the write fails with EFBIG and the save reports it.
// Unlike SIG_IGN, a handler is reset for programs STC starts.
void on_file_size(int) {}

GLogWriterOutput write_log(GLogLevelFlags level, const GLogField *fields, gsize count, gpointer) {
    if (level & (G_LOG_LEVEL_ERROR | G_LOG_LEVEL_CRITICAL | G_LOG_LEVEL_WARNING)) {
        struct stat st {};
        if (::stat(log_file, &st) == 0 && st.st_size > 1024 * 1024) {
            const std::string old = std::string(log_file) + ".1";
            ::rename(log_file, old.c_str());
        }
        g_mkdir_with_parents(facts.state_dir.c_str(), 0700);
        const int fd = ::open(log_file, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0600);
        if (fd >= 0) {
            char *line = g_log_writer_format_fields(level, fields, count, FALSE);
            GDateTime *now = g_date_time_new_now_local();
            char *stamp = g_date_time_format(now, "%Y-%m-%d %H:%M:%S");
            const std::string text = std::string(stamp) + " STC " + facts.version + " " + line + "\n";
            put(fd, text.c_str());
            g_free(stamp);
            g_date_time_unref(now);
            g_free(line);
            ::close(fd);
        }
    }
    return g_log_writer_default(level, fields, count, nullptr);
}

void copy(char *out, size_t size, const std::string &text) {
    std::snprintf(out, size, "%s", text.c_str());
}
}  // namespace

void init(int argc, char **argv) {
    facts.version = STC_VERSION;
    char real[PATH_MAX];
    if (::realpath("/proc/self/exe", real)) facts.exe = real;
    if (argc > 0 && argv[0]) {
        const std::string first = argv[0];
        if (first.find('/') != std::string::npos) {
            char *absolute = g_canonicalize_filename(first.c_str(), nullptr);
            facts.relaunch = absolute;
            g_free(absolute);
        } else if (char *found = g_find_program_in_path(first.c_str())) {
            facts.relaunch = found;
            g_free(found);
        }
    }
    if (facts.relaunch.empty()) facts.relaunch = facts.exe;
    const char *state = g_getenv("STC_STATE_DIR");
    facts.state_dir = state && *state ? state : (std::filesystem::path(g_get_user_state_dir()) / "stc").string();
    if (const char *from = g_getenv("STC_RESTARTED_FROM")) {
        facts.restarted_from = from;
        g_unsetenv("STC_RESTARTED_FROM");  // Not for programs STC starts.
    }

    // Crash reports go to the state folder as new-crash-*.txt; the next start
    // reports and renames them.
    GDateTime *now = g_date_time_new_now_local();
    char *stamp = g_date_time_format(now, "%Y%m%d-%H%M%S");
    char *started = g_date_time_format(now, "%Y-%m-%d %H:%M:%S");
    const std::string dir = (std::filesystem::path(facts.state_dir) / "crashes").string();
    copy(crash_dir, sizeof crash_dir, dir);
    copy(crash_file, sizeof crash_file,
         dir + "/new-crash-" + stamp + "-" + std::to_string(::getpid()) + ".txt");
    copy(crash_head, sizeof crash_head,
         "STC " + facts.version + "\nexe: " + facts.exe + "\npid: " + std::to_string(::getpid()) +
             "\nstarted: " + started + "\nsignal: ");
    g_free(stamp);
    g_free(started);
    g_date_time_unref(now);
    copy(log_file, sizeof log_file, (std::filesystem::path(facts.state_dir) / "stc.log").string());

    void *warm[1];
    ::backtrace(warm, 1);  // Loads the unwinder now rather than inside the handler.
    stack_t stack {};
    stack.ss_sp = alt_stack;
    stack.ss_size = sizeof alt_stack;
    ::sigaltstack(&stack, nullptr);
    struct sigaction crash {};
    crash.sa_handler = on_crash;
    crash.sa_flags = SA_ONSTACK | SA_RESETHAND;
    sigemptyset(&crash.sa_mask);
    for (int sig : {SIGSEGV, SIGBUS, SIGFPE, SIGILL, SIGABRT}) ::sigaction(sig, &crash, nullptr);
    struct sigaction size {};
    size.sa_handler = on_file_size;
    sigemptyset(&size.sa_mask);
    ::sigaction(SIGXFSZ, &size, nullptr);

    g_log_set_writer_func(write_log, nullptr, nullptr);
}

const Info &info() { return facts; }

std::filesystem::path data_file(const std::string &name) {
    const auto dir = std::filesystem::path(facts.exe).parent_path();
    std::error_code ec;
    for (const auto &p : {dir / "data" / name, dir / "../data" / name})
        if (std::filesystem::exists(p, ec)) return p;
    return {};
}

std::string build_id() { return facts.version + "\n" + facts.exe + "\n" + facts.relaunch; }

void request_restart(const std::string &target, const std::string &project) {
    restart_wanted = true;
    restart_project = project;
    restart_target = target;
}

void cancel_restart() {
    restart_wanted = false;
    restart_target.clear();
}

bool restart_pending() { return restart_wanted; }

void start(const std::string &file) {
    std::string program = facts.relaunch, name = file, end = "--";
    char *args[] = {program.data(), end.data(), name.data(), nullptr};
    GError *error = nullptr;
    if (!g_spawn_async(nullptr, args, nullptr, G_SPAWN_DEFAULT, nullptr, nullptr, nullptr, &error)) {
        std::fprintf(stderr, "stc: could not start another STC: %s\n", error->message);
        g_error_free(error);
    }
}

void exec_restart() {
    std::string target = restart_target;
    if (target.empty() || ::access(target.c_str(), X_OK) != 0) target = facts.relaunch;
    g_setenv("STC_RESTARTED_FROM", facts.version.c_str(), TRUE);
    char *args[] = {target.data(), restart_project.empty() ? nullptr : restart_project.data(), nullptr};
    ::execv(target.c_str(), args);
    std::fprintf(stderr, "stc: could not restart %s: %s\n", target.c_str(), std::strerror(errno));
    std::_Exit(1);
}

}  // namespace stc::process
