// The git branch at the bottom, with how many files have changes that are not
// committed. A click runs the program that the settings name, if any.
#include "app/window.hpp"

#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <utility>

namespace stc {
namespace {
constexpr gint64 kEvery = 5;  // git runs at most this part of the time.
constexpr size_t kMostFolders = 1000, kMostRepositories = 32;  // Looked at, of those in the side bar.

gboolean draw_branch(GtkWidget *w, cairo_t *cr, gpointer) {
    GdkRGBA color;
    gtk_style_context_get_color(gtk_widget_get_style_context(w), gtk_widget_get_state_flags(w), &color);
    gdk_cairo_set_source_rgba(cr, &color);
    const double y = (gtk_widget_get_allocated_height(w) - 14) / 2.0;
    cairo_set_line_width(cr, 1.4);
    // Two commits on a line, and one on a branch that leaves it.
    for (const auto &[cx, cy] : {std::pair{3.0, 2.5}, {3.0, 11.5}, {9.0, 4.5}}) {
        cairo_new_sub_path(cr);
        cairo_arc(cr, cx, y + cy, 1.8, 0, 2 * G_PI);
    }
    cairo_move_to(cr, 3, y + 4.3);
    cairo_line_to(cr, 3, y + 9.7);
    cairo_move_to(cr, 9, y + 6.3);
    cairo_curve_to(cr, 9, y + 8.6, 3.4, y + 7.2, 3.1, y + 9.4);
    cairo_stroke(cr);
    return false;
}
}  // namespace

void Window::build_branch(GtkWidget *bar) {
    branch_box = gtk_event_box_new();
    gtk_widget_set_name(branch_box, "branch");
    gtk_event_box_set_visible_window(GTK_EVENT_BOX(branch_box), false);
    light_up(branch_box);
    auto *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 5);
    auto *icon = gtk_drawing_area_new();  // Drawn, like the gear.
    gtk_widget_set_size_request(icon, 12, 14);
    g_signal_connect(icon, "draw", G_CALLBACK(draw_branch), nullptr);
    branch_name = gtk_label_new("");
    gtk_label_set_ellipsize(GTK_LABEL(branch_name), PANGO_ELLIPSIZE_MIDDLE);
    gtk_label_set_max_width_chars(GTK_LABEL(branch_name), 32);
    branch_count = gtk_label_new("");
    gtk_widget_set_name(branch_count, "branch-count");
    gtk_widget_set_valign(branch_count, GTK_ALIGN_CENTER);
    for (GtkWidget *w : {icon, branch_name, branch_count}) {
        gtk_box_pack_start(GTK_BOX(row), w, false, false, 0);
        gtk_widget_show(w);
    }
    gtk_widget_show(row);
    gtk_container_add(GTK_CONTAINER(branch_box), row);
    gtk_widget_set_no_show_all(branch_box, true);
    gtk_box_pack_start(GTK_BOX(bar), branch_box, false, false, 0);
    g_signal_connect(branch_box, "button-press-event", callback([](GtkWidget *, GdkEventButton *ev, Window *w) -> gboolean {
        if (ev->type == GDK_BUTTON_PRESS && ev->button == 1 && !w->settings.git_click.empty()) w->open_git_program();
        return true;
    }), this);
}

// The folder whose repository the window shows.
fs::path Window::branch_folder() {
    const Buffer *b = active_buffer();
    if (b && !b->path.empty()) return b->path.parent_path();
    return project_root;
}

std::vector<std::string> Window::git_folders() {
    std::vector<std::string> out;
    if (const fs::path active = branch_folder(); !active.empty()) out.push_back(active.string());
    if (!tree || sidebar_hidden || tree_root.empty()) return out;
    out.push_back(tree_root.string());
    if (tree_root == project_root)
        for (const auto &f : more_folders) out.push_back(f->path.string());
    for (const auto &[rel, monitor] : monitors) {
        if (out.size() >= kMostFolders) break;
        if (!rel.empty()) out.push_back((tree_root / rel).string());
    }
    return out;
}

// stale: a file was saved, or another program may have changed the repository.
void Window::schedule_branch(bool stale, guint delay_ms) {
    if (closed) return;
    branch_stale |= stale;
    if (!first_paint) return;
    const gint64 due = g_get_monotonic_time() + delay_ms * 1000;
    if (branch_timer) {
        if (due >= branch_due) return;
        g_source_remove(branch_timer);
    }
    branch_due = due;
    branch_timer = g_timeout_add_full(G_PRIORITY_LOW, delay_ms, [](gpointer data) -> gboolean {
        auto *w = static_cast<Window *>(data);
        if (w->typing_recently() || g_get_monotonic_time() < w->branch_after) return G_SOURCE_CONTINUE;
        w->branch_timer = 0;
        w->update_branch();
        return G_SOURCE_REMOVE;
    }, this, nullptr);
}

// What can be known of the file shown without asking git, as soon as it is
// shown: whether it is in a repository, and the branch.
void Window::read_branch() {
    if (closed || !first_paint || !settings.git_status) return;
    const std::string folder = branch_folder().string();
    if (folder.empty() || repo_places.count(folder) || folder == branch_near) return show_branch(0);
    struct Look {
        git::Status status;
    };
    auto look = std::make_shared<Look>();
    background([look, folder] {
        std::error_code ec;
        const fs::path real = fs::canonical(folder, ec);
        if (!ec) look->status = git::head(real);
    }, [this, look, folder] {
        if (closed || folder != branch_folder().string()) return;
        if (!look->status.top.empty() && look->status.branch.empty()) return;  // Git will say.
        branch_near = folder;
        branch_read = std::move(look->status);
        show_branch(0);
    });
}

// Another program may commit, add files or change the branch, also in the
// terminal of STC. That changes few files of .git, once each.
void Window::watch_git(const fs::path &top) {
    const fs::path folder = top.empty() ? fs::path() : git::folder_of(top);
    if (folder == git_watched) return;
    git_watched = folder;
    if (git_monitor) {
        g_file_monitor_cancel(git_monitor);
        g_object_unref(std::exchange(git_monitor, nullptr));
    }
    if (folder.empty()) return;
    GFile *file = g_file_new_for_path(folder.c_str());
    git_monitor = g_file_monitor_directory(file, G_FILE_MONITOR_WATCH_MOVES, nullptr, nullptr);
    g_object_unref(file);
    if (!git_monitor) return;
    g_signal_connect(git_monitor, "changed", callback([](GFileMonitor *, GFile *one, GFile *to, GFileMonitorEvent, Window *w) {
        const auto matters = [](GFile *f) {
            if (!f) return false;
            char *name = g_file_get_basename(f);
            const std::string_view n = name ? name : "";
            const bool yes = n == "HEAD" || n == "index" || n == "packed-refs" || n == "COMMIT_EDITMSG";
            g_free(name);
            return yes;
        };
        if (!matters(one) && !matters(to)) return;
        // Once it is quiet, as one command writes several of them.
        if (w->git_timer) g_source_remove(w->git_timer);
        w->git_timer = g_timeout_add_full(G_PRIORITY_LOW, 150, [](gpointer data) -> gboolean {
            auto *win = static_cast<Window *>(data);
            win->git_timer = 0;
            if (win->trace) std::fputs("git changed\n", stderr);
            win->schedule_changes(true);
            win->schedule_branch(true, 0);
            return G_SOURCE_REMOVE;
        }, w, nullptr);
    }), this);
}

// Asks git about the repositories of the file shown and of the folders in the
// side bar, unless it has said so already.
void Window::update_branch() {
    if (closed || branch_busy) return;  // It looks again when it is done.
    if (!settings.git_status) {
        branch_near.clear();
        watch_git({});
        repo_places.clear();
        repos.clear();
        branch_stale = true;
        return show_branch(0);
    }
    struct Look {
        std::vector<std::string> folders;
        std::set<std::string> known;
        std::map<std::string, RepoPlace> places;
        std::map<std::string, git::Status> found;
    };
    auto look = std::make_shared<Look>();
    const bool all = std::exchange(branch_stale, false);
    for (auto &f : git_folders())
        if (all || !repo_places.count(f)) look->folders.push_back(std::move(f));
    if (look->folders.empty()) return show_branch(0);
    if (!all)
        for (const auto &[top, status] : repos) look->known.insert(top);
    branch_busy = true;
    background([look] {
        size_t asked = 0;
        for (const auto &f : look->folders) {
            RepoPlace &place = look->places[f];
            std::error_code ec;
            place.folder = fs::canonical(f, ec);
            if (ec) continue;
            place.top = git::top_of(place.folder);
            const std::string top = place.top.string();
            if (top.empty() || look->known.count(top) || look->found.count(top) || ++asked > kMostRepositories) continue;
            look->found[top] = git::status(place.top);
        }
    }, [this, look, all, began = g_get_monotonic_time()] {
        if (closed) return;
        branch_busy = false;
        const gint64 took = g_get_monotonic_time() - began;
        branch_after = g_get_monotonic_time() + kEvery * took;
        if (all) {
            repo_places = std::move(look->places);
            repos = std::move(look->found);
        } else {
            repo_places.merge(look->places);
            repos.merge(look->found);
        }
        show_branch(long(took));
        const auto wanted = git_folders();
        if (branch_stale || std::any_of(wanted.begin(), wanted.end(), [&](const auto &f) { return !repo_places.count(f); })) schedule_branch(false);
    });
}

void Window::show_branch(long took_us) {
    mark_tree_soon();
    git::Status now;
    const std::string folder = branch_folder().string();
    const auto place = repo_places.find(folder);
    if (place == repo_places.end() && folder == branch_near && !folder.empty()) now = branch_read;
    else if (place == repo_places.end() && !folder.empty() && settings.git_status) return;  // Not known yet.
    if (const auto repo = repos.find(place == repo_places.end() ? now.top.string() : place->second.top.string()); repo != repos.end()) {
        const git::Status &s = repo->second;
        now = {s.top, s.branch, s.detached, s.counted, s.changes, {}};
    }
    watch_git(now.top);
    const bool same = now == branch_status;
    if (trace && (took_us || !same))
        std::fprintf(stderr, "branch %s changes=%zu top=%s us=%ld\n", now.branch.empty() ? "none" : now.branch.c_str(), now.changes, now.top.c_str(), took_us);
    if (same) return;
    branch_status = now;
    gtk_widget_set_visible(branch_box, !now.top.empty());
    if (now.top.empty()) return;
    set_shrinking(branch_name, now.branch, 8);
    gtk_label_set_text(GTK_LABEL(branch_count), std::to_string(now.changes).c_str());
    gtk_widget_set_visible(branch_count, now.changes > 0);
    const std::string changes = !now.counted ? "" : now.changes == 1 ? ", 1 file with changes not committed"
                                : now.changes ? ", " + std::to_string(now.changes) + " files with changes not committed"
                                              : ", everything committed";
    const std::string click = settings.git_click.empty() ? "" : "\nClick to open it in " + settings.git_click.substr(0, settings.git_click.find(' ')) + ".";
    gtk_widget_set_tooltip_text(branch_box, ((now.detached ? "Commit " : "Branch ") + now.branch + " of " + now.top.filename().string() + changes + click).c_str());
}

// Any program for git, such as Sublime Merge.
void Window::open_git_program() {
    if (settings.git_click.empty())
        return message("No program is set. Write one after click_command= under [git] in settings-user.ini, for example smerge {repo}.");
    const fs::path folder = branch_folder(), top = folder.empty() ? fs::path() : git::top_of(folder);
    if (top.empty()) return message("This file is not in a git repository.");
    const Buffer *b = active_buffer();
    run_program("click_command", settings.git_click, {{"{repo}", top.string()}, {"{file}", b ? b->path.string() : ""}, {"{branch}", branch_status.branch}}, top);
}

// Starts a program of the settings with its {placeholders} filled in. It
// outlives STC and writes nothing to its terminal.
bool Window::run_program(const char *setting, const std::string &command, const std::vector<std::pair<std::string, std::string>> &values,
                         const fs::path &folder) {
    gint count = 0;
    char **parts = nullptr;
    GError *error = nullptr;
    if (!g_shell_parse_argv(command.c_str(), &count, &parts, &error)) {
        message(std::string(setting) + ": " + error->message);
        g_clear_error(&error);
        return false;
    }
    std::vector<std::string> argv;
    for (gint i = 0; i < count; ++i) {
        std::string a = parts[i];
        if (!i && a.starts_with("~/")) a.replace(0, 1, g_get_home_dir());
        for (const auto &[from, to] : values)
            for (size_t at = a.find(from); at != std::string::npos; at = a.find(from, at + to.size())) a.replace(at, from.size(), to);
        argv.push_back(std::move(a));
    }
    g_strfreev(parts);
    std::vector<char *> args;
    for (auto &a : argv) args.push_back(a.data());
    args.push_back(nullptr);
    const bool ok = g_spawn_async(folder.c_str(), args.data(), nullptr,
                                  static_cast<GSpawnFlags>(G_SPAWN_SEARCH_PATH | G_SPAWN_STDOUT_TO_DEV_NULL | G_SPAWN_STDERR_TO_DEV_NULL),
                                  [](gpointer) { setsid(); }, nullptr, nullptr, &error);
    if (trace) {
        std::string joined;
        for (const auto &a : argv) joined += " " + a;
        std::fprintf(stderr, "program %s ok=%d argv=%s\n", setting, ok ? 1 : 0, joined.c_str());
    }
    if (!ok) {
        message(std::string(setting) + ": " + error->message);
        g_clear_error(&error);
    }
    return ok;
}

}  // namespace stc
