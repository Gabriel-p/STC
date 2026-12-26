// The settings files of the language servers. The servers read them when they
// start and again when they are told of a change, so STC watches the folders
// where they look: those of the open Python files, the ones above them and the
// user's own settings.
#include "app/window.hpp"

#include <algorithm>
#include <cstdio>

namespace stc {
namespace {
constexpr const char *kNames[] = {"pyproject.toml", "ruff.toml", ".ruff.toml", "ty.toml", "pyrightconfig.json"};
constexpr guint kLookMs = 300;  // After a file is opened or closed.
constexpr guint kTellMs = 200;  // A program may write several, or one in steps.
constexpr int kCreated = 1, kChanged = 2, kDeleted = 3;  // The protocol's kinds of change.

bool is_config(const fs::path &path) {
    const std::string name = path.filename().string();
    return std::any_of(std::begin(kNames), std::end(kNames), [&](const char *n) { return name == n; });
}

bool there(const fs::path &path) {
    std::error_code ec;
    return fs::exists(path, ec);
}
}  // namespace

void Window::watch_configs_soon() {
    if (closed || config_timer) return;
    config_timer = g_timeout_add_full(G_PRIORITY_LOW, kLookMs, [](gpointer data) -> gboolean {
        auto *w = static_cast<Window *>(data);
        w->config_timer = 0;
        w->watch_configs();
        if (!w->config_changed.empty()) w->tell_configs();
        return G_SOURCE_REMOVE;
    }, this, nullptr);
}

void Window::watch_configs() {
    std::set<fs::path> wanted;
    for (const auto &b : buffers) {
        if (!b->workspace || general(b.get())) continue;
        for (fs::path dir = b->path.parent_path(); dir.has_relative_path() && wanted.insert(dir).second;) dir = dir.parent_path();
    }
    if (!wanted.empty())
        for (const char *tool : {"ruff", "ty"})
            if (const fs::path dir = fs::path(g_get_user_config_dir()) / tool; there(dir)) wanted.insert(dir);
    for (auto it = config_monitors.begin(); it != config_monitors.end();) {
        if (wanted.erase(it->first)) {
            ++it;
            continue;
        }
        g_file_monitor_cancel(it->second);
        g_object_unref(it->second);
        for (const char *name : kNames) config_files.erase(it->first / name);
        it = config_monitors.erase(it);
    }
    for (const fs::path &dir : wanted) {  // Those not watched yet.
        GFile *file = g_file_new_for_path(dir.c_str());
        GFileMonitor *monitor = g_file_monitor_directory(file, G_FILE_MONITOR_WATCH_MOVES, nullptr, nullptr);
        g_object_unref(file);
        if (!monitor) continue;
        for (const char *name : kNames) config_files[dir / name] = there(dir / name);
        g_signal_connect(monitor, "changed", callback([](GFileMonitor *, GFile *file, GFile *other, GFileMonitorEvent event, Window *w) {
            // A write is complete at its last event. Programs that write a new
            // file and rename it have the name in `other`.
            if (w->closed || event == G_FILE_MONITOR_EVENT_CHANGED || event == G_FILE_MONITOR_EVENT_ATTRIBUTE_CHANGED) return;
            for (GFile *f : {file, other}) {
                const char *path = f ? g_file_peek_path(f) : nullptr;
                if (path && is_config(path)) w->config_changed.insert(path);
            }
            if (w->config_changed.empty()) return;
            if (w->config_timer) g_source_remove(w->config_timer);
            w->config_timer = g_timeout_add(kTellMs, [](gpointer data) -> gboolean {
                auto *win = static_cast<Window *>(data);
                win->config_timer = 0;
                win->watch_configs();  // It may have been waiting for this.
                win->tell_configs();
                return G_SOURCE_REMOVE;
            }, w);
        }), this);
        config_monitors[dir] = monitor;
    }
    if (trace && !wanted.empty()) std::fprintf(stderr, "config folders watched=%zu\n", config_monitors.size());
}

void Window::unwatch_configs() {
    for (auto &[dir, monitor] : config_monitors) {
        g_file_monitor_cancel(monitor);
        g_object_unref(monitor);
    }
    config_monitors.clear();
}

// The servers read their settings again and check the open files with them.
void Window::tell_configs() {
    json::Value changes = json::Value::array();
    for (const fs::path &path : std::exchange(config_changed, {})) {
        const auto known = config_files.find(path);
        if (known == config_files.end()) continue;
        const bool was = known->second, is = known->second = there(path);
        if (!was && !is) continue;
        if (trace) std::fprintf(stderr, "config changed %s\n", path.c_str());
        changes.push(json::Value::object({{"uri", file_uri(path.string())}, {"type", !is ? kDeleted : was ? kChanged : kCreated}}));
    }
    if (changes.a.empty()) return;
    for (auto &ws : workspaces)
        for (auto &server : ws->servers)
            if (server && ws->general.empty()) server->notify("workspace/didChangeWatchedFiles", json::Value::object({{"changes", changes}}));
}

}  // namespace stc
