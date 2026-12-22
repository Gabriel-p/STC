#include <algorithm>
#include "app/window.hpp"

#include <cstdio>
#include <set>

namespace stc {
namespace {
std::string key_for(const Buffer *b) {
    return "buffer " + std::to_string(b->serial);
}

void set_list(GKeyFile *key, const char *group, const char *name, const std::vector<std::string> &items) {
    std::vector<const char *> raw;
    for (const auto &item : items) raw.push_back(item.c_str());
    g_key_file_set_string_list(key, group, name, raw.data(), raw.size());
}

std::vector<std::string> get_list(GKeyFile *key, const char *group, const char *name) {
    std::vector<std::string> out;
    gsize count = 0;
    char **items = g_key_file_get_string_list(key, group, name, &count, nullptr);
    for (gsize i = 0; items && i < count; ++i) out.emplace_back(items[i]);
    g_strfreev(items);
    return out;
}
}  // namespace

void Window::schedule_session() {
    if (session_timer || quitting || !session_enabled) return;
    session_timer = g_timeout_add(2000, [](gpointer data) -> gboolean {
        auto *w = static_cast<Window *>(data);
        w->session_timer = 0;
        if (!w->quitting) w->journal->write_file(w->state_dir / "session.ini", w->session_data(false));
        return G_SOURCE_REMOVE;
    }, this);
}

std::string Window::session_data(bool final) {
    (void)final;
    GKeyFile *key = g_key_file_new();
    int width = 0, height = 0;
    gtk_window_get_size(GTK_WINDOW(window), &width, &height);
    g_key_file_set_integer(key, "window", "width", width);
    g_key_file_set_integer(key, "window", "height", height);
    g_key_file_set_boolean(key, "window", "maximized", gtk_window_is_maximized(GTK_WINDOW(window)));
    g_key_file_set_string(key, "window", "panes", layout_spec().c_str());
    g_key_file_set_integer(key, "window", "columns", columns);
    g_key_file_set_integer(key, "window", "focus", focus);
    g_key_file_set_boolean(key, "window", "minimap", minimap_visible);
    g_key_file_set_boolean(key, "window", "menu", menu_visible);
    std::set<const Buffer *> written;
    const bool everything = settings.remember_session;
    for (int gi = 0; gi < columns; ++gi) {
        Group &g = *groups[gi];
        save_state(g);
        const std::string section = "group " + std::to_string(gi);
        std::vector<std::string> names, states;
        int active = -1;
        for (size_t i = 0; i < g.tabs.size(); ++i) {
            const Tab &t = g.tabs[i];
            const Buffer *b = t.buf.get();
            const bool unsaved = b->dirty && b->gen > 0 && settings.hot_exit;
            if (!b->label.empty() || b->failed) continue;
            if (!unsaved && (b->path.empty() || !everything)) continue;
            if (static_cast<int>(i) == g.active) active = static_cast<int>(names.size());
            names.push_back(key_for(b));
            char state[128];
            std::snprintf(state, sizeof state, "%ld,%ld,%ld,%ld,%d", long(t.state.anchor),
                          long(t.state.caret), long(t.state.line), long(t.state.x), int(t.placed));
            states.emplace_back(state);
            if (!written.insert(b).second) continue;
            const auto bs = key_for(b);
            g_key_file_set_string(key, bs.c_str(), "path", b->path.c_str());
            g_key_file_set_integer(key, bs.c_str(), "untitled", b->untitled);
            g_key_file_set_boolean(key, bs.c_str(), "wrap", b->wrap);
            if (b->table_chosen) g_key_file_set_string(key, bs.c_str(), "separator", b->table.separator.c_str());
            if (unsaved) g_key_file_set_string(key, bs.c_str(), "journal", b->id.c_str());
        }
        set_list(key, section.c_str(), "tabs", names);
        set_list(key, section.c_str(), "states", states);
        g_key_file_set_integer(key, section.c_str(), "active", active);
        if (g.tabs.empty()) g_key_file_set_boolean(key, section.c_str(), "empty", true);
    }
    std::vector<std::string> recent, closed_list;
    for (const auto &p : recent_files) recent.push_back(p.string());
    for (const auto &p : closed_files) closed_list.push_back(p.string());
    if (everything) {
        set_list(key, "history", "recent", recent);
        set_list(key, "history", "closed", closed_list);
        std::vector<std::string> folders;
        for (const auto &p : recent_folders) folders.push_back(p.string());
        set_list(key, "history", "folders", folders);
        if (!project_root.empty()) g_key_file_set_string(key, "project", "folder", project_root.c_str());
        std::vector<std::string> more;
        for (const auto &f : more_folders) more.push_back(f->path.string());
        if (!more.empty()) set_list(key, "project", "more_folders", more);
        if (!tree_root.empty() && tree_root != project_root)
            g_key_file_set_string(key, "project", "browsing", tree_root.c_str());
    }
    g_key_file_set_boolean(key, "project", "sidebar", !sidebar_hidden);
    g_key_file_set_boolean(key, "project", "sidebar_right", sidebar_right);
    g_key_file_set_boolean(key, "project", "hidden_files", hidden_files);
    g_key_file_set_boolean(key, "project", "monitor", monitor_visible);
    g_key_file_set_integer(key, "project", "sidebar_width", sidebar_width);
    gsize length = 0;
    char *data = g_key_file_to_data(key, &length, nullptr);
    std::string text(data, length);
    g_free(data);
    g_key_file_free(key);
    return text;
}

void Window::restore_session(std::vector<Journal::Orphan> orphans, bool with_files) {
    std::map<std::string, Journal::Orphan> by_id;
    bool crashed = false;
    for (auto &o : orphans) {
        crashed = crashed || o.crashed;
        by_id[o.meta.id] = std::move(o);
    }
    auto from_journal = [&](const Journal::Orphan &o) {
        auto b = make_buffer();
        b->id = o.meta.id;
        b->meta = o.meta;
        b->path = o.meta.path;
        b->untitled = o.meta.untitled;
        b->gen = o.meta.gen;
        b->from_journal = true;
        b->crashed = o.crashed;
        b->dirty = true;
        b->lang = language_for(b->path);
        b->wrap = settings.get(b->lang).wrap;
        untitled_count = std::max(untitled_count, b->untitled);
        return b;
    };
    int missing = 0, restored = 0, recovered = 0;
    GKeyFile *key = g_key_file_new();
    const auto file = state_dir / "session.ini";
    if (session_enabled && g_key_file_load_from_file(key, file.c_str(), G_KEY_FILE_NONE, nullptr)) {
        const int width = g_key_file_get_integer(key, "window", "width", nullptr);
        const int height = g_key_file_get_integer(key, "window", "height", nullptr);
        if (width > 200 && height > 150) gtk_window_set_default_size(GTK_WINDOW(window), width, height);
        if (g_key_file_get_boolean(key, "window", "maximized", nullptr)) gtk_window_maximize(GTK_WINDOW(window));
        // Sessions before 0.6.3 name a preset instead of a tree of panes.
        Layout kind = Layout::Columns;
        if (char *name = g_key_file_get_string(key, "window", "layout", nullptr)) {
            if (std::string_view(name) == "rows") kind = Layout::Rows;
            else if (std::string_view(name) == "grid") kind = Layout::Grid;
            g_free(name);
        }
        if (g_key_file_has_key(key, "window", "minimap", nullptr))
            minimap_visible = g_key_file_get_boolean(key, "window", "minimap", nullptr);
        if (g_key_file_has_key(key, "window", "menu", nullptr))
            menu_visible = g_key_file_get_boolean(key, "window", "menu", nullptr);
        std::map<std::string, BufferPtr> made;
        const int wanted = std::clamp(g_key_file_get_integer(key, "window", "columns", nullptr), 1, kMaxGroups);
        for (int gi = 0; gi < wanted; ++gi) {
            const std::string section = "group " + std::to_string(gi);
            if (!g_key_file_has_group(key, section.c_str())) continue;
            Group &g = ensure_group(gi);
            const auto names = get_list(key, section.c_str(), "tabs");
            const auto states = get_list(key, section.c_str(), "states");
            const int active = g_key_file_get_integer(key, section.c_str(), "active", nullptr);
            int chosen = -1;
            if (gi == 0) left_empty = g_key_file_get_boolean(key, section.c_str(), "empty", nullptr);
            for (size_t i = 0; i < names.size(); ++i) {
                BufferPtr b;
                if (auto it = made.find(names[i]); it != made.end()) {
                    b = it->second;
                } else {
                    const char *bs = names[i].c_str();
                    char *path = g_key_file_get_string(key, bs, "path", nullptr);
                    char *journal_id = g_key_file_get_string(key, bs, "journal", nullptr);
                    const std::string id = journal_id ? journal_id : "";
                    const fs::path where = path ? path : "";
                    g_free(path);
                    g_free(journal_id);
                    // The session may predate the journal of a later edit, so a
                    // journal for the same path also claims the entry.
                    auto claim = by_id.find(id);
                    if (claim == by_id.end() && !where.empty())
                        claim = std::find_if(by_id.begin(), by_id.end(),
                                             [&](const auto &o) { return o.second.meta.path == where; });
                    if (claim != by_id.end()) {
                        b = from_journal(claim->second);
                        by_id.erase(claim);
                        ++restored;
                    } else if (!where.empty() && fs::exists(where)) {
                        b = make_buffer();
                        b->path = where;
                        b->lang = language_for(where);
                        b->wrap = settings.get(b->lang).wrap;
                    } else {
                        if (!where.empty()) ++missing;
                        continue;
                    }
                    b->wrap = g_key_file_get_boolean(key, bs, "wrap", nullptr);
                    if (char *separator = g_key_file_get_string(key, bs, "separator", nullptr)) {
                        if (*separator) {
                            b->table = csv::dialect_for(separator);
                            b->table_chosen = true;
                            b->lang = Language::Csv;
                        }
                        g_free(separator);
                    }
                    made[names[i]] = b;
                }
                const int index = add_tab(g, b);
                if (i < states.size()) {
                    long a = 0, c = 0, l = 0, x = 0;
                    int placed = 0;
                    if (std::sscanf(states[i].c_str(), "%ld,%ld,%ld,%ld,%d", &a, &c, &l, &x, &placed) == 5) {
                        g.tabs[index].state = {a, c, l, x};
                        g.tabs[index].placed = placed;
                    }
                }
                if (static_cast<int>(i) == active) chosen = index;
            }
            if (chosen < 0 && !g.tabs.empty()) chosen = 0;
            g.active = chosen;
        }
        if (wanted > 1) {
            for (int gi = 0; gi < wanted; ++gi) ensure_group(gi);
            columns = wanted;
            char *spec = g_key_file_get_string(key, "window", "panes", nullptr);
            if (!spec || !restore_layout(spec)) set_layout(kind, wanted, true);
            g_free(spec);
        }
        focus = std::clamp(g_key_file_get_integer(key, "window", "focus", nullptr), 0, columns - 1);
        for (const auto &p : get_list(key, "history", "recent")) recent_files.emplace_back(p);
        for (const auto &p : get_list(key, "history", "closed")) closed_files.emplace_back(p);
        for (const auto &p : get_list(key, "history", "folders")) recent_folders.emplace_back(p);
        if (g_key_file_has_key(key, "project", "sidebar", nullptr))
            sidebar_hidden = !g_key_file_get_boolean(key, "project", "sidebar", nullptr);
        sidebar_right = g_key_file_get_boolean(key, "project", "sidebar_right", nullptr);
        if (g_key_file_has_key(key, "project", "hidden_files", nullptr))
            hidden_files = g_key_file_get_boolean(key, "project", "hidden_files", nullptr);
        if (g_key_file_has_key(key, "project", "monitor", nullptr))
            monitor_visible = g_key_file_get_boolean(key, "project", "monitor", nullptr);
        const int side = g_key_file_get_integer(key, "project", "sidebar_width", nullptr);
        if (side > 60) sidebar_width = side;
        if (char *folder = g_key_file_get_string(key, "project", "folder", nullptr)) {
            std::error_code ec;
            if (*folder && fs::is_directory(folder, ec)) open_folder(folder);
            g_free(folder);
            for (const auto &p : get_list(key, "project", "more_folders"))
                if (fs::is_directory(p, ec)) add_folder(p);
        }
        if (char *browsing = g_key_file_get_string(key, "project", "browsing", nullptr)) {
            std::error_code ec;
            if (*browsing && !project_root.empty() && fs::is_directory(browsing, ec)) show_tree(browsing);
            g_free(browsing);
        }
    }
    g_key_file_free(key);
    // Unsaved buffers that no session entry claims, typically after a crash.
    for (auto &[id, orphan] : by_id) {
        Group &g = *groups[0];
        auto b = from_journal(orphan);
        add_tab(g, b);
        if (g.active < 0) g.active = 0;
        ++recovered;
    }
    for (auto &g : groups) {
        if (g->index >= columns) continue;
        const int active = g->active;
        g->active = -1;
        if (with_files && g->index == focus) {
            g->active = active;  // The requested file becomes active instead.
            for (size_t i = 0; i < g->tabs.size(); ++i) update_tab(*g, static_cast<int>(i));
        } else if (active >= 0) {
            show(*g, active);
        }  // A pane without files stays empty.
    }
    if (trace)
        std::fprintf(stderr, "session restored=%d recovered=%d missing=%d crashed=%d\n", restored, recovered,
                     missing, int(crashed));
    if (recovered || (crashed && restored))
        startup_notes.push_back("Recovered " + std::to_string(recovered + restored)
                                + " unsaved buffer(s) after STC closed unexpectedly.");
    else if (missing)
        startup_notes.push_back(std::to_string(missing) + " file(s) from the last session are no longer available.");
}

}  // namespace stc
