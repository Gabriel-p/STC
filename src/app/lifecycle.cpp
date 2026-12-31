// Restarts, notices about other builds, crash reports and the start guard.

#include "app/process.hpp"
#include "app/window.hpp"


#include <algorithm>
#include <cstdio>
#include <fstream>
#include <regex>
#include <sstream>
#include <thread>

namespace stc {
extern const gint64 process_started;

namespace {
constexpr int kGuardMs = 200;
constexpr gint64 kGuardLimitUs = 10'000'000;
constexpr size_t kCrashReports = 20;

std::string read_text(const fs::path &path) {
    std::ifstream in(path, std::ios::binary);
    std::stringstream s;
    s << in.rdbuf();
    return s.str();
}

std::string field(const std::string &report, const std::string &name) {
    const auto at = report.find(name + ": ");
    if (at == std::string::npos) return "";
    const auto start = at + name.size() + 2;
    return report.substr(start, report.find('\n', start) - start);
}

std::string signal_name(const std::string &number) {
    if (number == "11") return "a memory fault";
    if (number == "6") return "an abort";
    if (number == "7") return "a bus error";
    if (number == "8") return "an arithmetic fault";
    if (number == "4") return "an illegal instruction";
    return "signal " + number;
}

// Adds source lines to a crash report with addr2line, when it is installed
// and the binary is still there. Runs on its own thread.
void symbolize(fs::path report) {
    const std::string text = read_text(report);
    const std::string exe = field(text, "exe");
    gchar *tool = g_find_program_in_path("addr2line");
    std::error_code ec;
    if (!tool || exe.empty() || !fs::exists(exe, ec)) {
        g_free(tool);
        return;
    }
    std::vector<std::string> argv{tool, "-C", "-f", "-i", "-p", "-e", exe};
    g_free(tool);
    // glibc writes frames as "/path/stc(+0x5aa0a)[0x58190d233a0a]".
    static const std::regex frame(R"(\(\+(0x[0-9a-f]+)\) ?\[0x[0-9a-f]+\])");
    std::istringstream lines(text);
    for (std::string line; std::getline(lines, line);) {
        std::smatch m;
        // Only frames in STC itself; library frames name their own file.
        if (line.starts_with(exe + "(") && std::regex_search(line, m, frame)) argv.push_back(m[1]);
    }
    if (argv.size() == 7) return;
    std::vector<char *> raw;
    for (auto &a : argv) raw.push_back(a.data());
    raw.push_back(nullptr);
    gchar *out = nullptr;
    gint status = 0;
    if (g_spawn_sync(nullptr, raw.data(), nullptr, G_SPAWN_STDERR_TO_DEV_NULL, nullptr, nullptr, &out, nullptr,
                     &status, nullptr) &&
        out && *out) {
        std::ofstream(report, std::ios::app) << "\nsource:\n" << out;
    }
    g_free(out);
}
}  // namespace

void Window::build_notice(const std::string &build) {
    std::vector<std::string> parts;
    std::istringstream in(build);
    for (std::string line; std::getline(in, line);) parts.push_back(line);
    if (parts.size() < 3) return;
    restart_target = parts[2];
    const std::string mine = process::info().version;
    const std::string what = parts[0] == mine ? "A different STC " + mine + " build (" + parts[1] + ")"
                                              : "STC " + parts[0];
    if (trace) std::fprintf(stderr, "build notice version=%s exe=%s\n", parts[0].c_str(), parts[1].c_str());
    message(what + " was started while STC " + mine +
            " is running. Run \"STC: Restart\" to switch to it; unsaved text is kept.");
}

void Window::restart() {
    if (!session_enabled) {
        message("Only a window that keeps its session or project can restart. Close this one and open it again.");
        return;
    }
    if (!settings.hot_exit || !journal_works()) {
        for (auto &b : buffers)
            if (b->unsaved()) {
                message(std::string("Save or close the unsaved files first. ") +
                        (settings.hot_exit ? "Without its recovery folder a restart would not keep them."
                                           : "With hot_exit=false a restart would not keep them."));
                return;
            }
    }
    process::request_restart(restart_target, project_file.string());
    request_quit(false);
    if (!quit_requested) process::cancel_restart();
}

void Window::start_guard(std::vector<std::string> &notes) {
    // A marker lives from the start of the session restore until the restored
    // tabs are painted. Finding it means the last start stopped before that.
    const fs::path marker = own_state / "starting";
    const std::string old = read_text(marker);
    int attempts = 0;
    std::sscanf(old.c_str(), "attempts=%d", &attempts);
    start_attempts = std::max(0, attempts);
    if (start_attempts >= 1) {
        const bool project = !project_file.empty();
        const fs::path kept = own_state / (project ? "skipped.project.stc" : "session-skipped.ini");
        std::error_code ec;
        if (project) {
            // Later starts may already have written the file without its tabs.
            if (start_attempts == 1) std::ofstream(kept, std::ios::binary) << project_text;
        } else if (fs::exists(own_state / "session.ini", ec)) {
            fs::rename(own_state / "session.ini", kept, ec);
        }
        std::string note = std::string("The last start of ") + (project ? "this project" : "STC") +
                           " stopped before it finished, so this start skipped the previous " +
                           (project ? "tabs" : "session") + " (kept as " + display_path(kept) + ")";
        note += start_attempts >= 2 ? " and left unsaved text in " + display_path(own_state / "recovery") +
                                          " for the next start."
                                    : ".";
        notes.push_back(note);
    }
    journal->write_file(marker, "attempts=" + std::to_string(start_attempts + 1) + "\n");
    start_guard_timer = g_timeout_add(kGuardMs, [](gpointer data) -> gboolean {
        auto *w = static_cast<Window *>(data);
        // Settled once the active tabs have loaded and one more check has
        // passed, which leaves time to paint them.
        bool settled = w->first_paint && !w->kept_timer;
        for (Group *g : w->every_group()) {
            if (g->index >= w->columns || g->active < 0 || g->active >= static_cast<int>(g->tabs.size())) continue;
            const Buffer *b = g->tabs[g->active].buf.get();
            if (!b->ready && !b->failed) settled = false;
        }
        w->start_settled = settled ? w->start_settled + 1 : 0;
        if (w->start_settled < 2 && g_get_monotonic_time() - process_started < kGuardLimitUs)
            return G_SOURCE_CONTINUE;
        w->start_guard_timer = 0;
        w->start_guard_done();
        return G_SOURCE_REMOVE;
    }, this);
}

void Window::start_guard_done() {
    if (start_guard_timer) g_source_remove(std::exchange(start_guard_timer, 0));
    if (journal && session_enabled) journal->remove_file(own_state / "starting");
    if (trace) std::fprintf(stderr, "start guard cleared\n");
}

void Window::crash_reports(std::vector<std::string> &notes) {
    const fs::path dir = state_dir / "crashes";
    std::error_code ec;
    if (!fs::is_directory(dir, ec)) return;
    std::vector<fs::path> fresh, old;
    for (const auto &entry : fs::directory_iterator(dir, ec)) {
        const std::string name = entry.path().filename().string();
        if (name.starts_with("new-crash-")) fresh.push_back(entry.path());
        else if (name.starts_with("crash-")) old.push_back(entry.path());
    }
    std::sort(fresh.begin(), fresh.end());
    for (const auto &path : fresh) {
        const fs::path seen = dir / path.filename().string().substr(4);
        fs::rename(path, seen, ec);
        if (ec) continue;
        old.push_back(seen);
        const std::string text = read_text(seen);
        notes.push_back("STC stopped after " + signal_name(field(text, "signal")) + " (started " +
                        field(text, "started") + "). The report is in " + display_path(seen) + ".");
        std::thread(symbolize, seen).detach();
    }
    std::sort(old.begin(), old.end());
    while (old.size() > kCrashReports) {
        fs::remove(old.front(), ec);
        old.erase(old.begin());
    }
}

}  // namespace stc
