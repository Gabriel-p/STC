// The git branch at the bottom, with how many files have changes that are not
// committed. A click runs the program that the settings name, if any.
#include "app/window.hpp"

#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <utility>

namespace stc {
namespace {
constexpr guint kPauseMs = 400;  // A file just opened is on the screen by then.
constexpr gint64 kEvery = 10;  // A slow repository takes at most this part of the time.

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

// stale: a file was saved, or another program may have changed the repository.
void Window::schedule_branch(bool stale) {
    if (closed) return;
    branch_stale |= stale;
    if (!first_paint || branch_timer) return;
    branch_timer = g_timeout_add_full(G_PRIORITY_LOW, kPauseMs, [](gpointer data) -> gboolean {
        auto *w = static_cast<Window *>(data);
        if (w->typing_recently() || g_get_monotonic_time() < w->branch_after) return G_SOURCE_CONTINUE;
        w->branch_timer = 0;
        w->update_branch();
        return G_SOURCE_REMOVE;
    }, this, nullptr);
}

void Window::update_branch() {
    if (closed || branch_busy) return;  // It looks again when it is done.
    const fs::path folder = settings.git_status ? branch_folder() : fs::path();
    if (folder.empty()) {
        if (trace && !branch_shown.empty()) std::fputs("branch none changes=0 top= us=0\n", stderr);
        return show_branch({}, {});
    }
    if (folder == branch_shown && !branch_stale) return;
    branch_busy = true;
    branch_stale = false;
    auto found = std::make_shared<git::Status>();
    background([found, folder] { *found = git::status(folder); }, [this, found, folder, began = g_get_monotonic_time()] {
        if (closed) return;
        branch_busy = false;
        const gint64 took = g_get_monotonic_time() - began;
        if (took > 300000) branch_after = g_get_monotonic_time() + kEvery * took;
        show_branch(*found, folder);
        if (trace) std::fprintf(stderr, "branch %s changes=%zu top=%s us=%ld\n", found->branch.empty() ? "none" : found->branch.c_str(),
                                found->changes, found->top.c_str(), long(took));
        if (branch_stale || folder != branch_folder()) schedule_branch(false);
    });
}

void Window::show_branch(const git::Status &now, const fs::path &folder) {
    branch_shown = folder;
    if (now == branch_status && !now.top.empty()) return;
    branch_status = now;
    gtk_widget_set_visible(branch_box, !now.top.empty());
    if (now.top.empty()) return;
    set_shrinking(branch_name, now.branch, 8);
    gtk_label_set_text(GTK_LABEL(branch_count), std::to_string(now.changes).c_str());
    gtk_widget_set_visible(branch_count, now.changes > 0);
    const std::string changes = !now.counted ? "" : now.changes == 1 ? ", 1 file with changes not committed"
                                : now.changes ? ", " + std::to_string(now.changes) + " files with changes not committed"
                                              : ", everything committed";
    gtk_widget_set_tooltip_text(branch_box, ((now.detached ? "Commit " : "Branch ") + now.branch + " of " + now.top.filename().string() + changes).c_str());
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
