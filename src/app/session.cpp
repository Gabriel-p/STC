#include <algorithm>
#include "app/window.hpp"

#include <cmath>
#include <cstdio>

namespace stc {
namespace {
constexpr size_t kMostKeptTerminals = 30;  // A project file may come from anywhere.

void set_list(GKeyFile *key, const char *group, const char *name, const std::vector<std::string> &items) {
    std::vector<const char *> raw;
    for (const auto &item : items) raw.push_back(item.c_str());
    g_key_file_set_string_list(key, group, name, raw.data(), raw.size());
}

std::string numbers(const std::vector<sptr_t> &lines) {
    std::string out;
    for (const sptr_t line : lines) out += (out.empty() ? "" : ",") + std::to_string(line + 1);
    return out;
}

std::vector<sptr_t> lines_of(const std::string &list) {
    std::vector<sptr_t> out;
    for (size_t at = 0; at < list.size(); at = std::min(list.find(',', at), list.size() - 1) + 1)
        if (const long line = std::strtol(list.c_str() + at, nullptr, 10); line > 0) out.push_back(line - 1);
    return out;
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
    open_files_soon();
    if (session_timer || quitting || !session_enabled) return;
    session_timer = g_timeout_add(2000, [](gpointer data) -> gboolean {
        auto *w = static_cast<Window *>(data);
        w->session_timer = 0;
        if (!w->quitting) w->write_session();
        return G_SOURCE_REMOVE;
    }, this);
}

void Window::write_session() {
    if (!session_enabled) return;
    keep_repls(quitting);
    if (project_file.empty()) journal->write_file(own_state / "session.ini", session_data());
    else save_project(false);
}

// Without tabs it is what stays of the plain session once a project took them.
std::string Window::session_data(bool with_tabs) {
    GKeyFile *key = g_key_file_new();
    const bool project = !project_file.empty();
    const fs::path base = project ? project_file.parent_path() : fs::path();
    auto saved = [&](const fs::path &p) { return project_file::to_saved(p, base); };
    if (project) {
        g_key_file_set_integer(key, "project", "format", project_file::format);
        g_key_file_set_string(key, "project", "id", project_id.c_str());
    }
    int width = 0, height = 0;
    gtk_window_get_size(GTK_WINDOW(window), &width, &height);
    g_key_file_set_integer(key, "window", "width", width);
    g_key_file_set_integer(key, "window", "height", height);
    g_key_file_set_boolean(key, "window", "maximized", gtk_window_is_maximized(GTK_WINDOW(window)));
    if (with_tabs) {
        g_key_file_set_string(key, "window", "panes", layout_spec().c_str());
        g_key_file_set_integer(key, "window", "columns", columns);
        g_key_file_set_integer(key, "window", "focus", focus);
    }
    // Numbered in the order written, so an unchanged session is the same text.
    std::map<const Buffer *, std::string> written;
    const bool everything = settings.remember_session || project;
    for (int gi = 0; with_tabs && gi < columns; ++gi) {
        Group &g = *groups[gi];
        save_state(g);
        for (Group *side : g.sides) save_state(*side);
        std::vector<int> beside;
        const std::string section = "group " + std::to_string(gi);
        std::vector<std::string> names, states;
        int active = -1;
        for (size_t i = 0; i < g.tabs.size(); ++i) {
            const Tab &t = g.tabs[i];
            const Buffer *b = t.buf.get();
            const bool unsaved = b->unsaved() && b->gen > 0 && settings.hot_exit;
            const bool python = b->repl && everything;
            if ((!b->label.empty() && !python) || b->failed) continue;
            if (!python && !unsaved && (b->path.empty() || !everything)) continue;
            if (static_cast<int>(i) == g.active) active = static_cast<int>(names.size());
            const auto [entry, first] = written.emplace(b, "buffer " + std::to_string(written.size() + 1));
            const std::string &bs = entry->second;
            if (std::find(g.beside.begin(), g.beside.end(), b) != g.beside.end()) beside.push_back(static_cast<int>(names.size()));
            names.push_back(bs);
            char state[128];
            std::snprintf(state, sizeof state, "%ld,%ld,%ld,%ld,%d", long(t.state.anchor),
                          long(t.state.caret), long(t.state.line), long(t.state.x), int(t.placed));
            std::string all = state;  // Then the folded lines, which STC before 0.8.3 does not read.
            for (size_t k = 0; k < t.state.folds.size() && k < 2000; ++k) all += (k ? ":" : ",") + std::to_string(t.state.folds[k]);
            states.push_back(std::move(all));
            if (!first) continue;
            if (python) {  // Without a path, STC before 0.9.12 leaves it out.
                const Repl &r = *b->repl;
                g_key_file_set_string(key, bs.c_str(), "python", b->id.c_str());
                g_key_file_set_boolean(key, bs.c_str(), "prompt", r.interactive);
                g_key_file_set_boolean(key, bs.c_str(), "running", r.kept.empty() ? !r.ended : r.ran_on);
                g_key_file_set_string(key, bs.c_str(), "folder", saved(r.cwd).c_str());
                if (!r.file.empty()) g_key_file_set_string(key, bs.c_str(), "file", saved(r.file).c_str());
                g_key_file_set_boolean(key, bs.c_str(), "wrap", b->wrap);
                g_key_file_set_boolean(key, bs.c_str(), "minimap", b->minimap);
                continue;
            }
            g_key_file_set_string(key, bs.c_str(), "path", saved(b->path).c_str());
            g_key_file_set_integer(key, bs.c_str(), "untitled", b->untitled);
            g_key_file_set_boolean(key, bs.c_str(), "wrap", b->wrap);
            g_key_file_set_boolean(key, bs.c_str(), "minimap", b->minimap);
            if (b->hard_wrap) g_key_file_set_boolean(key, bs.c_str(), "hard_wrap", true);
            if (const std::string lines = numbers(bookmarks_of(t.buf.get())); !lines.empty()) g_key_file_set_string(key, bs.c_str(), "bookmarks", lines.c_str());
            if (b->table_chosen) g_key_file_set_string(key, bs.c_str(), "separator", b->table.separator.c_str());
            if (unsaved) g_key_file_set_string(key, bs.c_str(), "journal", b->id.c_str());
        }
        for (size_t i = 0; i < absent_tabs.size(); ++i) {
            const AbsentTab &t = absent_tabs[i];
            if (t.group != gi) continue;
            const std::string bs = "absent " + std::to_string(i + 1);
            names.push_back(bs);
            states.push_back(t.state);
            g_key_file_set_string(key, bs.c_str(), "path", saved(t.path).c_str());
            g_key_file_set_boolean(key, bs.c_str(), "wrap", t.wrap);
            g_key_file_set_boolean(key, bs.c_str(), "minimap", t.minimap);
            if (t.hard_wrap) g_key_file_set_boolean(key, bs.c_str(), "hard_wrap", true);
            if (!t.bookmarks.empty()) g_key_file_set_string(key, bs.c_str(), "bookmarks", t.bookmarks.c_str());
        }
        set_list(key, section.c_str(), "tabs", names);
        set_list(key, section.c_str(), "states", states);
        g_key_file_set_integer(key, section.c_str(), "active", active);
        if (beside.size() > 1) g_key_file_set_integer_list(key, section.c_str(), "beside", beside.data(), beside.size());
        if (g.tabs.empty()) g_key_file_set_boolean(key, section.c_str(), "empty", true);
    }
    std::vector<std::string> recent, closed_list;
    for (const auto &p : recent_files) recent.push_back(saved(p));
    for (const auto &p : closed_files) closed_list.push_back(saved(p));
    if (everything) {
        set_list(key, "history", "recent", recent);
        set_list(key, "history", "closed", closed_list);
        std::vector<std::string> folders;
        for (const auto &p : recent_folders) folders.push_back(p.string());
        if (!project) set_list(key, "history", "folders", folders);
    }
    if (everything && with_tabs) {
        if (!project_root.empty()) g_key_file_set_string(key, "project", "folder", saved(project_root).c_str());
        std::vector<std::string> more;
        for (const auto &f : more_folders) more.push_back(saved(f->path));
        for (const auto &f : absent_folders) more.push_back(saved(f));
        if (!more.empty()) set_list(key, "project", "more_folders", more);
        if (!tree_root.empty() && tree_root != project_root)
            g_key_file_set_string(key, "project", "browsing", saved(tree_root).c_str());
    }
    size_t front = 0;
    bool shown = false;
    if (const auto kept = terminals_to_keep(front, shown); everything && with_tabs && !kept.empty()) {
        std::vector<std::string> places, names;
        for (const auto &t : kept) {
            places.push_back(saved(t.folder));
            names.push_back(t.given);
        }
        set_list(key, "terminals", "folders", places);
        set_list(key, "terminals", "names", names);
        g_key_file_set_integer(key, "terminals", "active", static_cast<int>(front));
        g_key_file_set_boolean(key, "terminals", "shown", shown);
        if (kept_terminals.empty() ? shown && panel_showing(notes_box) : kept_messages) g_key_file_set_boolean(key, "terminals", "messages", true);
    }
    g_key_file_set_boolean(key, "project", "sidebar", !sidebar_hidden);
    g_key_file_set_boolean(key, "project", "sidebar_right", sidebar_right);
    g_key_file_set_boolean(key, "project", "hidden_files", hidden_files);
    g_key_file_set_boolean(key, "project", "monitor", monitor_visible);
    g_key_file_set_integer(key, "project", "sidebar_width", sidebar_width);
    // Only once they were seen or changed. The part of the width is in ten thousandths.
    if (panel_height) g_key_file_set_integer(key, "project", "panel_height", panel_height);
    if (messages_at != 0.5) g_key_file_set_integer(key, "project", "messages_at", static_cast<int>(std::lround(messages_at * 10000)));
    if (project)
        g_key_file_set_comment(key, nullptr, nullptr,
                               " An STC project. Open it with STC, which keeps it up to date.", nullptr);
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
        b->minimap = settings.get(b->lang).minimap;
        untitled_count = std::max(untitled_count, b->untitled);
        return b;
    };
    std::map<Group *, std::vector<int>> together;  // Tabs that were side by side.
    int missing = 0, restored = 0, recovered = 0;
    GKeyFile *key = g_key_file_new();
    const bool project = !project_file.empty();
    const bool loaded = project ? g_key_file_load_from_data(key, project_text.data(), project_text.size(), G_KEY_FILE_NONE, nullptr)
                                : session_enabled && g_key_file_load_from_file(key, (own_state / "session.ini").c_str(),
                                                                               G_KEY_FILE_NONE, nullptr);
    if (loaded) {
        fs::path base;
        if (project) {
            std::vector<std::string> named{};
            for (const char *name : {"folder", "browsing"})
                if (char *value = g_key_file_get_string(key, "project", name, nullptr)) {
                    named.emplace_back(value);
                    g_free(value);
                }
            for (auto &p : get_list(key, "project", "more_folders")) named.push_back(std::move(p));
            char **sections = g_key_file_get_groups(key, nullptr);
            for (char **s = sections; *s; ++s)
                if (char *value = g_key_file_get_string(key, *s, "path", nullptr)) {
                    named.emplace_back(value);
                    g_free(value);
                }
            g_strfreev(sections);
            base = project_file::base_folder(project_file, project_before, named);
        }
        auto resolve = [&](const std::string &text) { return project ? project_file::from_saved(text, base) : fs::path(text); };
        // A project's last start that stopped halfway may have been one of its tabs' fault.
        const bool tabs_skipped = project && start_attempts >= 1;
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
        // Up to 0.8.4 it was shown or hidden for the whole window.
        const bool hidden_minimap = g_key_file_has_key(key, "window", "minimap", nullptr) && !g_key_file_get_boolean(key, "window", "minimap", nullptr);
        const auto minimap_of = [&](const char *tab, bool otherwise) {
            if (!g_key_file_has_key(key, tab, "minimap", nullptr)) return otherwise && !hidden_minimap;
            return bool(g_key_file_get_boolean(key, tab, "minimap", nullptr));
        };
        std::map<std::string, BufferPtr> made;
        const int wanted = std::clamp(g_key_file_get_integer(key, "window", "columns", nullptr), 1, kMaxGroups);
        for (int gi = 0; gi < wanted; ++gi) {
            const std::string section = "group " + std::to_string(gi);
            if (!g_key_file_has_group(key, section.c_str())) continue;
            Group &g = ensure_group(gi);
            const auto names = tabs_skipped ? std::vector<std::string>() : get_list(key, section.c_str(), "tabs");
            const auto states = get_list(key, section.c_str(), "states");
            const int active = g_key_file_get_integer(key, section.c_str(), "active", nullptr);
            int chosen = -1;
            std::vector<std::pair<int, int>> placed_at;  // Tabs by their place in the file.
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
                    fs::path where = resolve(path ? path : "");
                    char *marked = g_key_file_get_string(key, bs, "bookmarks", nullptr);
                    const std::string bookmarks = marked ? marked : "";
                    g_free(marked);
                    if (where == config_dir / "settings.ini") where = settings_path();  // Its name up to 0.7.3.
                    g_free(path);
                    g_free(journal_id);
                    // The session may predate the journal of a later edit, so a
                    // journal for the same path also claims the entry.
                    auto claim = by_id.find(id);
                    std::string python[3];  // Its id, folder and file.
                    const char *const names_of[] = {"python", "folder", "file"};
                    for (size_t k = 0; k < 3; ++k)
                        if (char *value = g_key_file_get_string(key, bs, names_of[k], nullptr)) {
                            python[k] = value;
                            g_free(value);
                        }
                    if (claim == by_id.end() && !where.empty())
                        claim = std::find_if(by_id.begin(), by_id.end(),
                                             [&](const auto &o) { return o.second.meta.path == where; });
                    if (!python[0].empty()) {
                        b = bring_repl(python[0], g_key_file_get_boolean(key, bs, "prompt", nullptr), g_key_file_get_boolean(key, bs, "running", nullptr),
                                       resolve(python[1]), python[2].empty() ? fs::path() : resolve(python[2]));
                        if (!b) continue;
                    } else if (claim != by_id.end()) {
                        b = from_journal(claim->second);
                        by_id.erase(claim);
                        // The file may have moved along with its project.
                        if (project && !where.empty()) b->path = where;
                        ++restored;
                    } else if (std::error_code ec; !where.empty() && fs::exists(where, ec)) {
                        b = make_buffer();
                        b->path = where;
                        b->lang = language_for(where);
                    } else {
                        if (where.empty()) continue;
                        ++missing;
                        // Not deleted, but out of reach with its folder.
                        if (project && !fs::is_directory(where.parent_path(), ec))
                            absent_tabs.push_back({gi, where, i < states.size() ? states[i] : "",
                                                   bool(g_key_file_get_boolean(key, bs, "wrap", nullptr)),
                                                   bool(g_key_file_get_boolean(key, bs, "hard_wrap", nullptr)), minimap_of(bs, true), bookmarks});
                        continue;
                    }
                    b->wrap = g_key_file_get_boolean(key, bs, "wrap", nullptr);
                    b->minimap = minimap_of(bs, settings.get(b->lang).minimap);
                    if (!b->repl) b->kept_bookmarks = lines_of(bookmarks);
                    b->hard_wrap = g_key_file_get_boolean(key, bs, "hard_wrap", nullptr);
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
                placed_at.emplace_back(static_cast<int>(i), index);
                if (i < states.size()) {
                    long a = 0, c = 0, l = 0, x = 0;
                    int placed = 0;
                    int used = 0;
                    if (std::sscanf(states[i].c_str(), "%ld,%ld,%ld,%ld,%d%n", &a, &c, &l, &x, &placed, &used) == 5) {
                        g.tabs[index].state = {a, c, l, x};
                        for (size_t at = static_cast<size_t>(used); at < states[i].size(); at = std::min(states[i].find(':', at + 1), states[i].size()))
                            g.tabs[index].state.folds.push_back(std::strtol(states[i].c_str() + at + 1, nullptr, 10));
                        g.tabs[index].placed = placed;
                    }
                }
                if (static_cast<int>(i) == active) chosen = index;
            }
            if (chosen < 0 && !g.tabs.empty()) chosen = 0;
            g.active = chosen;
            gsize count = 0;
            if (int *list = g_key_file_get_integer_list(key, section.c_str(), "beside", &count, nullptr)) {
                for (gsize i = 0; i < count; ++i)
                    if (const auto it = std::find_if(placed_at.begin(), placed_at.end(), [&](const auto &p) { return p.first == list[i]; }); it != placed_at.end())
                        together[&g].push_back(it->second);
                g_free(list);
            }
        }
        if (wanted > 1) {
            for (int gi = 0; gi < wanted; ++gi) ensure_group(gi);
            columns = wanted;
            char *spec = g_key_file_get_string(key, "window", "panes", nullptr);
            if (!spec || !restore_layout(spec)) set_layout(kind, wanted, true);
            g_free(spec);
        }
        focus = std::clamp(g_key_file_get_integer(key, "window", "focus", nullptr), 0, columns - 1);
        for (const auto &p : get_list(key, "history", "recent")) recent_files.emplace_back(resolve(p));
        for (const auto &p : get_list(key, "history", "closed")) closed_files.emplace_back(resolve(p));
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
        if (const int high = g_key_file_get_integer(key, "project", "panel_height", nullptr); high > 60 && high < 20000) panel_height = high;
        if (const int at = g_key_file_get_integer(key, "project", "messages_at", nullptr); at > 0 && at < 10000) messages_at = at / 10000.0;
        if (project) {
            // The list of recent folders is the plain session's.
            GKeyFile *plain = g_key_file_new();
            if (g_key_file_load_from_file(plain, (state_dir / "session.ini").c_str(), G_KEY_FILE_NONE, nullptr))
                for (const auto &p : get_list(plain, "history", "folders")) recent_folders.emplace_back(p);
            g_key_file_free(plain);
        }
        const auto places = get_list(key, "terminals", "folders"), given = get_list(key, "terminals", "names");
        for (size_t i = 0; i < places.size() && i < kMostKeptTerminals; ++i)
            kept_terminals.push_back({resolve(places[i]), i < given.size() ? given[i] : ""});
        kept_front = static_cast<size_t>(std::max(0, g_key_file_get_integer(key, "terminals", "active", nullptr)));
        kept_messages = g_key_file_get_boolean(key, "terminals", "messages", nullptr);
        kept_shown = !tabs_skipped && g_key_file_get_boolean(key, "terminals", "shown", nullptr);
        const bool was_hidden = sidebar_hidden;
        std::vector<std::string> wanted_folders = get_list(key, "project", "more_folders");
        if (char *folder = g_key_file_get_string(key, "project", "folder", nullptr)) {
            wanted_folders.insert(wanted_folders.begin(), folder);
            g_free(folder);
        } else if (!project) {
            wanted_folders.clear();
        }
        for (const auto &p : wanted_folders) {
            std::error_code ec;
            const fs::path folder = resolve(p);
            if (folder.empty()) continue;
            if (fs::is_directory(folder, ec)) add_folder(folder);
            else if (project) absent_folders.push_back(folder);
        }
        sidebar_hidden = was_hidden;  // Adding a folder shows the side bar.
        if (char *browsing = g_key_file_get_string(key, "project", "browsing", nullptr)) {
            std::error_code ec;
            const fs::path where = resolve(browsing);
            if (!where.empty() && !project_root.empty() && fs::is_directory(where, ec)) show_tree(where);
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
    for (Group *g : every_group()) {
        if (g->index >= columns) continue;
        const int active = g->active;
        g->active = -1;
        if (with_files && g->index == focus) {
            g->active = active;  // The requested file becomes active instead.
        } else if (active >= 0) {
            show(*g, active);
            if (const auto it = together.find(g); it != together.end())
                for (const int index : it->second) show_beside(*g, index);
        }  // A pane without files stays empty.
    }
    mark_pane();
    if (trace)
        std::fprintf(stderr, "session restored=%d recovered=%d missing=%d crashed=%d\n", restored, recovered,
                     missing, int(crashed));
    if (!abandoned_projects.empty())
        startup_notes.push_back("Unsaved text of a project whose file is gone was opened here (" + abandoned_projects + ").");
    else if (recovered || (crashed && restored))
        startup_notes.push_back("Recovered " + std::to_string(recovered + restored)
                                + " unsaved buffer(s) after STC closed unexpectedly.");
    else if (missing)
        startup_notes.push_back(std::to_string(missing) + (project ? " file(s) of the project" : " file(s) from the last session") +
                                " are no longer available.");
    if (!absent_folders.empty())
        startup_notes.push_back("Not found: " + display_path(absent_folders.front()) +
                                (absent_folders.size() > 1 ? " and other folders of the project." : "."));
}

}  // namespace stc
