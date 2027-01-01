// Terminals below the editors. VTE, the library of GNOME's terminal, does the
// work. It is loaded when the first terminal opens, so a start does not pay for
// it and STC works without it.
#include "app/terminal.hpp"
#include "tools/spawn.hpp"

#include <dlfcn.h>
#include <gdk/gdkkeysyms.h>
#include <unistd.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <type_traits>

namespace stc {
const Vte *vte() {
    static const Vte *const api = []() -> const Vte * {
        static Vte v;
        void *lib = dlopen("libvte-2.91.so.0", RTLD_NOW | RTLD_LOCAL);
        if (!lib) return nullptr;
        bool ok = true;
        auto get = [&](auto &fn, const char *name) {
            fn = reinterpret_cast<std::remove_reference_t<decltype(fn)>>(dlsym(lib, name));
            ok &= fn != nullptr;
        };
        get(v.create, "vte_terminal_new");
        get(v.spawn, "vte_terminal_spawn_async");
        get(v.colours, "vte_terminal_set_colors");
        get(v.cursor, "vte_terminal_set_color_cursor");
        get(v.selection, "vte_terminal_set_color_highlight");
        get(v.font, "vte_terminal_set_font");
        get(v.keep_lines, "vte_terminal_set_scrollback_lines");
        get(v.bell, "vte_terminal_set_audible_bell");
        get(v.copy, "vte_terminal_copy_clipboard_format");
        get(v.paste, "vte_terminal_paste_clipboard");
        get(v.select_all, "vte_terminal_select_all");
        get(v.unselect_all, "vte_terminal_unselect_all");
        get(v.has_selection, "vte_terminal_get_has_selection");
        get(v.pty, "vte_terminal_get_pty");
        get(v.pty_fd, "vte_pty_get_fd");
        get(v.shell, "vte_get_user_shell");
        get(v.text_range, "vte_terminal_get_text_range");
        get(v.cursor_at, "vte_terminal_get_cursor_position");
        get(v.cell_width, "vte_terminal_get_char_width");
        get(v.cell_height, "vte_terminal_get_char_height");
        get(v.columns, "vte_terminal_get_column_count");
        get(v.rows, "vte_terminal_get_row_count");
        get(v.feed, "vte_terminal_feed_child");
        get(v.font_of, "vte_terminal_get_font");
        return ok ? &v : nullptr;
    }();
    return api;
}

namespace {
constexpr long kKeptLines = 10000;
constexpr guint kLiftMs = 160;  // A click is shorter.

GdkRGBA rgba(unsigned c) { return {(c >> 16 & 255) / 255.0, (c >> 8 & 255) / 255.0, (c & 255) / 255.0, 1}; }

unsigned mix(unsigned a, unsigned b, double part) {
    unsigned out = 0;
    for (const int shift : {16, 8, 0}) {
        const double x = a >> shift & 255, y = b >> shift & 255;
        out |= static_cast<unsigned>(std::lround(x + (y - x) * part)) << shift;
    }
    return out;
}

GtkWidget *small_button(const char *tip, GtkWidget *content) {
    auto *button = gtk_button_new();
    gtk_container_add(GTK_CONTAINER(button), content);
    gtk_widget_set_name(button, "terminal-button");
    gtk_widget_set_tooltip_text(button, tip);
    gtk_widget_set_focus_on_click(button, false);
    gtk_widget_set_valign(button, GTK_ALIGN_CENTER);
    return button;
}
}  // namespace

Window::Terminal::~Terminal() {
    if (look) g_source_remove(look);
    if (lift_timer) g_source_remove(lift_timer);
    if (lifted) g_object_unref(lifted);
    if (held_timer) g_source_remove(held_timer);
    if (held) cairo_surface_destroy(held);
    if (frame) g_signal_handlers_disconnect_by_data(frame, this);
    // Closing the terminal hangs up on what runs in it. VTE then says that
    // the shell ended, which must not close this one a second time.
    if (view) g_signal_handlers_disconnect_by_data(view, this);
    if (tab) gtk_widget_destroy(tab);
    if (page) gtk_widget_destroy(page);
}

// Only whole rows fit. With the text at the top edge, what a program shows at the
// bottom would drift with a divider that is dragged, and jump back with each row.
// So a full screen keeps to the bottom edge, and the part of a row is above it.
void Window::Terminal::place(GdkRectangle *where) {
    const int width = gtk_widget_get_allocated_width(frame), height = gtk_widget_get_allocated_height(frame);
    *where = {0, 0, width, height};
    const int high = static_cast<int>(vte()->cell_height(view)), wide = static_cast<int>(vte()->cell_width(view));
    if (high < 1 || wide < 1) return;
    GtkBorder edge{};
    auto *style = gtk_widget_get_style_context(view);
    gtk_style_context_get_padding(style, gtk_style_context_get_state(style), &edge);
    const int around = edge.top + edge.bottom, rows = (height - around) / high;
    if (rows < 1) return;
    where->height = around + rows * high;
    if (low) where->y = height - where->height;
    const int columns = (width - edge.left - edge.right) / wide;
    if (rows != vte()->rows(view) || columns != vte()->columns(view)) hold();
}

// VTE moves the text as soon as the size changes, and the program draws again a
// moment later. That one frame in between looks like a jump.
void Window::Terminal::hold() {
    if (!low || !gtk_widget_get_mapped(view)) return;
    if (const int group = front(); group <= 0 || group == pid) return;  // A shell keeps its lines.
    const gint64 now = g_get_monotonic_time();
    // In a fast drag the next size comes before the last picture was let go.
    if (held && drawn) cairo_surface_destroy(std::exchange(held, nullptr));
    if (!held) {
        const int width = gtk_widget_get_allocated_width(view), height = gtk_widget_get_allocated_height(view);
        if (width < 2 || height < 2) return;
        held = gdk_window_create_similar_surface(gtk_widget_get_window(view), CAIRO_CONTENT_COLOR, width, height);
        cairo_t *cr = cairo_create(held);
        gtk_widget_draw(view, cr);
        cairo_destroy(cr);
        held_until = now + 120000;  // Nothing is hidden for longer.
        drawn = false;
    }
    release_after(60);  // It may not draw at all.
}

void Window::Terminal::release_after(int ms) {
    if (held_timer) g_source_remove(held_timer);
    const gint64 left = (held_until - g_get_monotonic_time()) / 1000;
    held_timer = g_timeout_add(static_cast<guint>(std::clamp<gint64>(left, 0, ms)), [](gpointer data) -> gboolean {
        auto *t = static_cast<Terminal *>(data);
        t->held_timer = 0;
        t->release();
        return G_SOURCE_REMOVE;
    }, this);
}

void Window::Terminal::release() {
    if (!held) return;
    cairo_surface_destroy(std::exchange(held, nullptr));
    gtk_widget_queue_draw(frame);
}

// The row with the cursor, where what is pasted goes.
void Window::Terminal::show_end() {
    GtkAdjustment *scroll = gtk_scrollable_get_vadjustment(GTK_SCROLLABLE(view));
    gtk_adjustment_set_value(scroll, gtk_adjustment_get_upper(scroll) - gtk_adjustment_get_page_size(scroll));
}

void Window::Terminal::settle() {
    if (held) {
        drawn = true;
        release_after(5);  // What it draws can come in parts.
    }
    const glong last = static_cast<glong>(gtk_adjustment_get_upper(gtk_scrollable_get_vadjustment(GTK_SCROLLABLE(view)))) - 1;
    glong column = 0, row = 0;
    cursor(column, row);
    // A last row that comes and goes, as a status line does, changes nothing.
    const bool now = row >= last || text(low ? last - 2 : last, 0, last, vte()->columns(view)).find_first_not_of(" \n") != std::string::npos;
    if (now == low) return;
    low = now;
    gtk_widget_queue_allocate(frame);
}

int Window::Terminal::front() const {
    gpointer pty = pid ? vte()->pty(view) : nullptr;
    return pty ? tcgetpgrp(vte()->pty_fd(pty)) : -1;
}

std::string Window::Terminal::running() const {
    const int group = front();
    if (group <= 0 || group == pid) return {};
    std::string program;
    std::getline(std::ifstream("/proc/" + std::to_string(group) + "/comm"), program);
    return program.empty() ? "a program" : program;
}

void Window::Terminal::find_folder() {
    std::error_code ec;
    if (pid)
        if (const fs::path now = fs::read_symlink("/proc/" + std::to_string(pid) + "/cwd", ec); !ec) folder = now;
}

void Window::Terminal::rename() {
    const fs::path before = folder;
    find_folder();
    if (folder != before) win->schedule_session();
    std::string text = folder == fs::path(g_get_home_dir()) ? "~" : folder.filename().empty() ? folder.string() : folder.filename().string();
    if (const std::string program = running(); !program.empty()) text += " · " + program;
    // A chosen name takes the place of both, which the tooltip then says.
    gtk_widget_set_tooltip_text(tab, (home_path(folder) + (given.empty() ? "" : "\n" + text)).c_str());
    if (!given.empty()) text = given;
    if (text == name) return;
    name = text;
    gtk_label_set_text(GTK_LABEL(label), text.c_str());
    if (win->trace) std::fprintf(stderr, "terminal name %s\n", text.c_str());
}

// Out of line, where Terminal is known.
void Window::TerminalDelete::operator()(Terminal *t) const { delete t; }

Window::Terminal *Window::terminal_shown() const {
    return panel_showing(terminal_box) && terminal_at < terminals.size() ? terminals[terminal_at].get() : nullptr;
}

Window::Terminal *Window::terminal_focused() const {
    Terminal *t = terminal_shown();
    return t && gtk_window_get_focus(GTK_WINDOW(window)) == t->view ? t : nullptr;
}

// The project's folder that has the file being edited, or else the file's own.
fs::path Window::terminal_folder() {
    std::error_code ec;
    if (const Buffer *b = active_buffer()) {
        const fs::path at = b->repl ? b->repl->cwd : b->path.empty() ? b->origin.parent_path() : b->path.parent_path();
        const fs::path project = project_folder(at);
        for (const fs::path &dir : {project, at})
            if (!dir.empty() && fs::is_directory(dir, ec)) return dir;
    }
    if (!project_root.empty() && fs::is_directory(project_root, ec)) return project_root;
    return g_get_home_dir();
}

void Window::ensure_terminal_panel() {
    if (terminal_box) return;
    ensure_panel();
    terminal_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_name(terminal_box, "terminal-panel");
    // Two places for the tabs and the buttons, one of them empty and hidden.
    const auto place = [this](GtkOrientation way, const char *name) {
        auto *events = gtk_event_box_new();
        gtk_widget_set_no_show_all(events, true);
        auto *box = gtk_box_new(way, 4);
        gtk_widget_set_name(box, name);
        gtk_container_add(GTK_CONTAINER(events), box);
        g_signal_connect(events, "button-press-event", callback([](GtkWidget *, GdkEventButton *ev, Window *w) -> gboolean {
            if (ev->type != GDK_BUTTON_PRESS || ev->button != 3) return false;
            w->terminal_bar_menu(ev);
            return true;
        }), this);
        return events;
    };
    terminal_bar = place(GTK_ORIENTATION_HORIZONTAL, "terminal-bar");
    terminal_side = place(GTK_ORIENTATION_VERTICAL, "terminal-side");
    gtk_widget_set_size_request(terminal_side, 180, -1);
    // Many of them scroll out of sight instead of making the window larger.
    terminal_scroller = gtk_scrolled_window_new(nullptr, nullptr);
    terminal_tabs = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 2);
    gtk_container_add(GTK_CONTAINER(terminal_scroller), terminal_tabs);
    terminal_more = small_button("New Terminal", plus_icon());
    g_signal_connect(terminal_more, "clicked", callback([](GtkButton *, Window *w) { w->new_terminal(w->terminal_folder()); }), this);
    terminal_hide = small_button("Hide the terminals. What runs in them goes on.", gtk_label_new("×"));
    g_signal_connect(terminal_hide, "clicked", callback([](GtkButton *, Window *w) { w->show_panel(w->terminal_box, false); }), this);
    gtk_box_pack_start(GTK_BOX(terminal_box), terminal_bar, false, false, 0);
    auto *below = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_box_pack_start(GTK_BOX(below), terminal_side, false, false, 0);
    terminal_pages = gtk_stack_new();
    gtk_box_pack_start(GTK_BOX(below), terminal_pages, true, true, 0);
    gtk_box_pack_start(GTK_BOX(terminal_box), below, true, true, 0);
    gtk_paned_pack1(GTK_PANED(panel_split), terminal_box, true, true);
    place_terminal_tabs();
}

// Moves the tabs and the buttons to where the settings say.
void Window::place_terminal_tabs() {
    if (!terminal_box) return;
    const bool vertical = settings.terminal_vertical;
    GtkWidget *to = vertical ? terminal_side : terminal_bar, *from = vertical ? terminal_bar : terminal_side;
    GtkWidget *box = gtk_bin_get_child(GTK_BIN(to));
    if (!gtk_widget_is_ancestor(terminal_scroller, to)) {
        for (GtkWidget *w : {terminal_scroller, terminal_more, terminal_hide}) {
            g_object_ref(w);
            if (GtkWidget *old = gtk_widget_get_parent(w)) gtk_container_remove(GTK_CONTAINER(old), w);
        }
        // What is left is the empty row of the buttons in the column.
        gtk_container_foreach(GTK_CONTAINER(gtk_bin_get_child(GTK_BIN(from))), [](GtkWidget *w, gpointer) { gtk_widget_destroy(w); }, nullptr);
        GtkWidget *row = box;
        if (vertical) {
            row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
            gtk_box_pack_start(GTK_BOX(box), row, false, false, 0);
        }
        gtk_box_pack_start(GTK_BOX(box), terminal_scroller, vertical, true, 0);
        gtk_box_pack_start(GTK_BOX(row), terminal_more, false, false, 0);
        gtk_box_pack_end(GTK_BOX(row), terminal_hide, false, false, 0);
        for (GtkWidget *w : {terminal_scroller, terminal_more, terminal_hide}) g_object_unref(w);
        gtk_orientable_set_orientation(GTK_ORIENTABLE(terminal_tabs), vertical ? GTK_ORIENTATION_VERTICAL : GTK_ORIENTATION_HORIZONTAL);
        gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(terminal_scroller), vertical ? GTK_POLICY_NEVER : GTK_POLICY_EXTERNAL,
                                       vertical ? GTK_POLICY_AUTOMATIC : GTK_POLICY_NEVER);
        gtk_scrolled_window_set_propagate_natural_width(GTK_SCROLLED_WINDOW(terminal_scroller), !vertical);
        if (trace) std::fprintf(stderr, "terminal tabs %s\n", vertical ? "vertical" : "horizontal");
    }
    // In a column the name takes the width that is left.
    for (auto &t : terminals)
        gtk_box_set_child_packing(GTK_BOX(t->tab), gtk_widget_get_parent(t->label), vertical, true, 0, GTK_PACK_START);
    gtk_widget_show_all(box);
    gtk_widget_show(to);
    gtk_widget_hide(from);
}

// The look of the page of code, and sixteen colours out of the theme.
void Window::style_terminal(Terminal &t) {
    const theme::Palette &c = theme::now;
    const bool light = c.light();
    // No theme names a magenta: the colour of code nearest to it.
    unsigned magenta = c.columns[3];
    double best = -1;
    for (const unsigned one : {c.keyword, c.constant, c.number, c.name, c.definition, c.columns[0], c.columns[1], c.columns[2], c.columns[3],
                               c.columns[4], c.columns[5], c.columns[6], c.columns[7], c.columns[8], c.columns[9]}) {
        const double r = one >> 16 & 255, g = one >> 8 & 255, b = one & 255;
        if (const double score = std::min(r, b) - g; score > best) {
            best = score;
            magenta = one;
        }
    }
    const unsigned text = c.page.text, back = c.page.back;
    const unsigned hues[] = {c.red, c.green, c.gold, c.blue, magenta, c.teal};
    unsigned all[16];
    // Black is the darkest and white the brightest, but on a light page white must be seen too.
    all[0] = light ? c.white : mix(back, 0, 0.35);
    all[7] = light ? mix(text, back, 0.25) : mix(text, back, 0.15);
    all[8] = mix(text, back, light ? 0.35 : 0.45);
    all[15] = light ? text : c.white;
    for (int i = 0; i < 6; ++i) {
        all[1 + i] = hues[i];
        all[9 + i] = mix(hues[i], light ? 0 : 0xffffff, 0.18);
    }
    GdkRGBA palette[16];
    for (int i = 0; i < 16; ++i) palette[i] = rgba(all[i]);
    const GdkRGBA front = rgba(text), behind = rgba(back), cursor = rgba(c.page.caret), selected = rgba(c.page.selected);
    vte()->colours(t.view, &front, &behind, palette, 16);
    vte()->cursor(t.view, &cursor);
    vte()->selection(t.view, &selected);
    const Look &look = settings.base.look;
    PangoFontDescription *font = pango_font_description_from_string(look.font.c_str());
    pango_font_description_set_size(font, std::max(2, look.size + zoom) * PANGO_SCALE);
    vte()->font(t.view, font);
    pango_font_description_free(font);
}

void Window::style_terminals() {
    for (auto &t : terminals) style_terminal(*t);
}

Window::Terminal &Window::add_terminal(const fs::path &folder, const std::string &given) {
    ensure_terminal_panel();
    terminals.push_back(std::unique_ptr<Terminal, TerminalDelete>(new Terminal));
    Terminal &t = *terminals.back();
    t.win = this;
    t.folder = folder;
    t.given = given;
    t.view = vte()->create();
    vte()->keep_lines(t.view, kKeptLines);
    vte()->bell(t.view, false);
    style_terminal(t);
    t.page = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_set_name(t.page, "terminal-page");
    t.frame = gtk_overlay_new();
    gtk_widget_set_margin_start(t.frame, 9);
    gtk_widget_set_margin_top(t.frame, 4);
    gtk_overlay_add_overlay(GTK_OVERLAY(t.frame), t.view);
    g_signal_connect(t.frame, "get-child-position", callback([](GtkOverlay *, GtkWidget *, GdkRectangle *where, Terminal *t) -> gboolean {
        t->place(where);
        return true;
    }), &t);
    g_signal_connect_after(t.frame, "draw", callback([](GtkWidget *frame, cairo_t *cr, Terminal *t) -> gboolean {
        if (!t->held) return false;
        const int width = gtk_widget_get_allocated_width(frame), height = gtk_widget_get_allocated_height(frame);
        cairo_rectangle(cr, 0, 0, width, height);
        cairo_clip(cr);
        const GdkRGBA back = rgba(theme::now.page.back);
        gdk_cairo_set_source_rgba(cr, &back);
        cairo_paint(cr);
        double x = 0, y = 0, right = 0, high = 0;  // The bottom stays where it was.
        cairo_t *of = cairo_create(t->held);
        cairo_clip_extents(of, &x, &y, &right, &high);
        cairo_destroy(of);
        cairo_set_source_surface(cr, t->held, 0, height - high);
        cairo_paint(cr);
        return false;
    }), &t);
    gtk_box_pack_start(GTK_BOX(t.page), t.frame, true, true, 0);
    auto *bar = gtk_scrollbar_new(GTK_ORIENTATION_VERTICAL, gtk_scrollable_get_vadjustment(GTK_SCROLLABLE(t.view)));
    gtk_widget_set_name(bar, "vbar");
    gtk_box_pack_start(GTK_BOX(t.page), bar, false, false, 0);
    gtk_container_add(GTK_CONTAINER(terminal_pages), t.page);

    t.tab = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_set_name(t.tab, "terminal-tab");
    auto *choose = gtk_button_new();
    gtk_widget_set_name(choose, "terminal-name");
    gtk_widget_set_focus_on_click(choose, false);
    t.label = gtk_label_new("");
    gtk_label_set_ellipsize(GTK_LABEL(t.label), PANGO_ELLIPSIZE_MIDDLE);
    gtk_label_set_max_width_chars(GTK_LABEL(t.label), 32);
    gtk_label_set_xalign(GTK_LABEL(t.label), 0);
    gtk_container_add(GTK_CONTAINER(choose), t.label);
    g_signal_connect(choose, "clicked", callback([](GtkButton *, Terminal *t) { t->win->select_terminal(t); }), &t);
    terminal_tab_drag(t, choose);
    gtk_box_pack_start(GTK_BOX(t.tab), choose, settings.terminal_vertical, true, 0);
    auto *close = small_button("Close this terminal", gtk_label_new("×"));
    g_signal_connect(close, "clicked", callback([](GtkButton *, Terminal *t) { t->win->close_terminal(t, true); }), &t);
    gtk_box_pack_start(GTK_BOX(t.tab), close, false, false, 0);
    gtk_box_pack_start(GTK_BOX(terminal_tabs), t.tab, false, false, 0);
    t.rename();
    if (trace) g_signal_connect(t.tab, "size-allocate", callback([](GtkWidget *tab, GdkRectangle *a, Window *w) {
        int x = 0, y = 0;
        gtk_widget_translate_coordinates(tab, w->window, 12, a->height / 2, &x, &y);
        std::fprintf(stderr, "terminal tab at x=%d y=%d\n", x, y);
    }), this);
    gtk_widget_show_all(t.tab);
    gtk_widget_show_all(t.page);

    // Its commands may have changed files that are open.
    g_signal_connect(t.view, "focus-out-event", callback([](GtkWidget *, GdkEvent *, Window *w) -> gboolean {
        w->check_disk();
        return false;
    }), this);

    g_signal_connect(t.view, "child-exited", callback([](GtkWidget *, int status, Terminal *t) {
        if (t->win->trace) std::fprintf(stderr, "terminal ended status=%d\n", status);
        if (!t->win->closed) t->win->close_terminal(t, false);
    }), &t);
    // Output comes after a change of folder or program: then the name is looked at, a few times a second.
    t.watch_line();
    g_signal_connect(t.view, "contents-changed", callback([](GtkWidget *, Terminal *t) {
        t->settle();
        if (t->look) return;
        t->look = g_timeout_add_full(G_PRIORITY_LOW, 250, [](gpointer data) -> gboolean {
            auto *t = static_cast<Terminal *>(data);
            t->look = 0;
            t->rename();
            return G_SOURCE_REMOVE;
        }, t, nullptr);
    }), &t);
    g_signal_connect(t.view, "button-press-event", callback([](GtkWidget *, GdkEventButton *ev, Terminal *t) -> gboolean {
        if (ev->type == GDK_BUTTON_PRESS && ev->button == 2) {
            // VTE pastes what is selected elsewhere, and leaves the keyboard there:
            // the next letter would replace that text.
            gtk_widget_grab_focus(t->view);
            t->unpick();
            t->show_end();
            return false;
        }
        if (ev->type != GDK_BUTTON_PRESS || ev->button != 3) return false;
        t->win->terminal_menu(t, ev, false);
        return true;
    }), &t);
    // One made with the mouse takes the place of that of the keys.
    g_signal_connect(t.view, "selection-changed", callback([](GtkWidget *, Terminal *t) {
        if (!t->pick.own) t->pick.on = false;
    }), &t);
    return t;
}

void Window::start_shell(Terminal &t) {
    if (std::exchange(t.started, true)) return;
    std::error_code ec;
    if (!fs::is_directory(t.folder, ec)) {  // Of one from the last session.
        t.folder = terminal_folder();
        t.rename();
    }
    // $SHELL, or that of the account.
    std::string program = g_getenv("SHELL") ? g_getenv("SHELL") : "";
    if (!is_executable(program)) {
        char *shell = vte()->shell();
        program = shell && *shell ? shell : "/bin/sh";
        g_free(shell);
    }
    char *argv[] = {program.data(), nullptr};
    // The answer may come after the terminal was closed, and then without a widget.
    vte()->spawn(t.view, 0, t.folder.c_str(), argv, nullptr, G_SPAWN_DEFAULT, nullptr, nullptr, nullptr, -1, nullptr,
                 [](GtkWidget *view, GPid pid, GError *error, gpointer data) {
                     if (!view) return;
                     auto *w = static_cast<Window *>(data);
                     for (auto &t : w->terminals) {
                         if (t->view != view) continue;
                         if (error) {
                             const std::string why = error->message;
                             w->close_terminal(t.get(), false);
                             return w->message("The terminal could not start: " + why);
                         }
                         t->pid = pid;
                         t->rename();
                         if (w->trace) std::fprintf(stderr, "terminal started pid=%d folder=%s\n", int(pid), t->folder.c_str());
                         return;
                     }
                 }, this);
}

void Window::new_terminal(const fs::path &folder) {
    if (!vte()) return message("The terminal needs the library VTE: sudo apt install libvte-2.91-0");
    const gint64 began = g_get_monotonic_time();
    bring_terminals();
    Terminal &t = add_terminal(folder);
    show_panel(terminal_box, true);
    select_terminal(&t);
    if (trace) std::fprintf(stderr, "terminal opened count=%zu us=%ld\n", terminals.size(), long(g_get_monotonic_time() - began));
}

void Window::select_terminal(Terminal *t) {
    for (size_t i = 0; i < terminals.size(); ++i) {
        auto *context = gtk_widget_get_style_context(terminals[i]->tab);
        if (terminals[i].get() != t) {
            gtk_style_context_remove_class(context, "on");
            continue;
        }
        terminal_at = i;
        gtk_style_context_add_class(context, "on");
    }
    gtk_stack_set_visible_child(GTK_STACK(terminal_pages), t->page);
    start_shell(*t);
    // A panel that was hidden is laid out later. The keys typed until then would be lost.
    gtk_widget_realize(t->view);
    gtk_widget_grab_focus(t->view);
    schedule_session();
}

// Ready to be moved: it lights up, and the pointer is a hand that holds it.
void Window::Terminal::lift() {
    if (lift_timer) g_source_remove(std::exchange(lift_timer, 0));
    auto *context = gtk_widget_get_style_context(tab);
    if (!lifted || gtk_style_context_has_class(context, "held")) return;
    gtk_style_context_add_class(context, "held");
    GdkCursor *hand = gdk_cursor_new_from_name(gdk_window_get_display(lifted), "grabbing");
    gdk_window_set_cursor(lifted, hand);
    if (hand) g_object_unref(hand);
    if (win->trace) std::fprintf(stderr, "terminal tab held\n");
}

void Window::Terminal::put_down() {
    drag = Drag::None;
    if (lift_timer) g_source_remove(std::exchange(lift_timer, 0));
    gtk_style_context_remove_class(gtk_widget_get_style_context(tab), "held");
    if (!lifted) return;
    if (!gdk_window_is_destroyed(lifted)) gdk_window_set_cursor(lifted, nullptr);
    g_object_unref(std::exchange(lifted, nullptr));
}

// Its tab goes along with the pointer that holds it.
void Window::terminal_tab_drag(Terminal &t, GtkWidget *name) {
    gtk_widget_add_events(name, GDK_BUTTON1_MOTION_MASK);
    g_signal_connect(name, "button-press-event", callback([](GtkWidget *, GdkEventButton *ev, Terminal *t) -> gboolean {
        if (ev->type != GDK_BUTTON_PRESS || ev->button != 1) return false;
        t->put_down();
        t->drag = Terminal::Drag::Pressed;
        t->pressed_x = ev->x, t->pressed_y = ev->y;
        t->lifted = GDK_WINDOW(g_object_ref(ev->window));
        t->lift_timer = g_timeout_add(kLiftMs, [](gpointer data) -> gboolean {
            auto *t = static_cast<Terminal *>(data);
            t->lift_timer = 0;
            t->lift();
            return G_SOURCE_REMOVE;
        }, t);
        return false;
    }), &t);
    g_signal_connect(name, "motion-notify-event", callback([](GtkWidget *name, GdkEventMotion *ev, Terminal *t) -> gboolean {
        if (t->drag == Terminal::Drag::None || !(ev->state & GDK_BUTTON1_MASK)) return false;
        if (t->drag == Terminal::Drag::Pressed) {
            if (!gtk_drag_check_threshold(name, int(t->pressed_x), int(t->pressed_y), int(ev->x), int(ev->y))) return false;
            t->drag = Terminal::Drag::Moves;
            t->lift();
            t->win->select_terminal(t);
        }
        int x = 0, y = 0;
        if (gtk_widget_translate_coordinates(name, t->win->terminal_tabs, int(ev->x), int(ev->y), &x, &y)) t->win->drag_terminal(*t, x, y);
        return false;
    }), &t);
    g_signal_connect(name, "button-release-event", callback([](GtkWidget *, GdkEventButton *ev, Terminal *t) -> gboolean {
        if (ev->button == 1) t->put_down();
        return false;
    }), &t);
    g_signal_connect(name, "grab-broken-event", callback([](GtkWidget *, GdkEvent *, Terminal *t) -> gboolean {
        t->put_down();
        return false;
    }), &t);
}

// It takes the place of another once the pointer is past the middle of that one.
// That one is then on the other side of the pointer, so the two do not change back.
void Window::drag_terminal(Terminal &t, double x, double y) {
    const bool vertical = settings.terminal_vertical;
    const double at = vertical ? y : x;
    // Those out of sight come in when the pointer goes to the edge.
    auto *scroller = GTK_SCROLLED_WINDOW(terminal_scroller);
    gtk_adjustment_clamp_page(vertical ? gtk_scrolled_window_get_vadjustment(scroller) : gtk_scrolled_window_get_hadjustment(scroller), at - 30, at + 30);
    size_t from = 0;
    while (from < terminals.size() && terminals[from].get() != &t) ++from;
    size_t to = from;
    for (size_t i = 0; i < terminals.size(); ++i) {
        GtkAllocation place;
        gtk_widget_get_allocation(terminals[i]->tab, &place);
        int left = 0, top = 0;
        gtk_widget_translate_coordinates(terminals[i]->tab, terminal_tabs, 0, 0, &left, &top);
        const double middle = vertical ? top + place.height / 2.0 : left + place.width / 2.0;
        if (i < from && at < middle) {
            to = i;
            break;
        }
        if (i > from && at > middle) to = i;
    }
    if (to == from) return;
    const auto first = terminals.begin();
    if (to < from) std::rotate(first + long(to), first + long(from), first + long(from) + 1);
    else std::rotate(first + long(from), first + long(from) + 1, first + long(to) + 1);
    terminal_at = to;  // It is in front since the drag began.
    gtk_box_reorder_child(GTK_BOX(terminal_tabs), t.tab, int(to));
    if (trace) std::fprintf(stderr, "terminal moved from=%zu to=%zu\n", from, to);
    schedule_session();
}

void Window::close_terminal(Terminal *t, bool ask_first) {
    if (ask_first)
        if (const std::string program = t->running();
            !program.empty() && !confirm("Close the terminal?", "“" + program + "” is still running in it and will be stopped.", "Close"))
            return;
    // It may have ended by itself while the question was there.
    const auto it = std::find_if(terminals.begin(), terminals.end(), [t](const auto &each) { return each.get() == t; });
    if (it == terminals.end()) return;
    const bool front = terminal_shown() == t, had = terminal_focused() == t;
    const auto gone = std::move(*it);
    const size_t at = static_cast<size_t>(it - terminals.begin());
    terminals.erase(it);
    if (trace) std::fprintf(stderr, "terminal closed count=%zu\n", terminals.size());
    schedule_session();
    if (terminals.empty()) return last_terminal_closed(had);
    if (terminal_at > at || terminal_at >= terminals.size()) --terminal_at;
    if (!front) return;
    GtkWidget *focused = gtk_window_get_focus(GTK_WINDOW(window));
    select_terminal(terminals[terminal_at].get());
    if (focused && !had) gtk_widget_grab_focus(focused);
}

// Its own focus goes to the text. One that is elsewhere stays.
void Window::last_terminal_closed(bool had_focus) {
    terminal_at = 0;
    GtkWidget *focused = gtk_window_get_focus(GTK_WINDOW(window));
    show_panel(terminal_box, false);
    if (focused && !had_focus) gtk_widget_grab_focus(focused);
}

void Window::close_terminals() {
    if (terminals.empty() && kept_terminals.empty()) return message("No terminal is open.");
    int count = 0;
    if (const std::string programs = terminal_programs(count);
        count && !confirm("Close all terminals?", programs + (count > 1 ? " are" : " is") + " still running in them and will be stopped.", "Close _All"))
        return;
    const bool had = terminal_focused() != nullptr;
    kept_terminals.clear();
    const auto gone = std::exchange(terminals, {});
    if (trace) std::fprintf(stderr, "terminal closed count=0 all=%zu\n", gone.size());
    schedule_session();
    last_terminal_closed(had);
}

void Window::name_terminal(Terminal *t) {
    const auto name = ask_text("Change Name", "Name of the terminal, or nothing for its folder and program:", t->given.empty() ? t->name : t->given);
    // It may have ended by itself meanwhile.
    if (!name || std::none_of(terminals.begin(), terminals.end(), [t](const auto &each) { return each.get() == t; })) return;
    const size_t from = name->find_first_not_of(" \t"), to = name->find_last_not_of(" \t");
    const std::string given = from == std::string::npos ? "" : name->substr(from, to - from + 1);
    if (t->given.empty() && given == t->name) return;  // Accepted as it was: it goes on following the folder.
    t->given = given;
    t->rename();
    schedule_session();
}

// ── From one session to the next ────────────────────────────────────────

// Folders and names, not what ran in them.
std::vector<Window::KeptTerminal> Window::terminals_to_keep(size_t &front, bool &shown) {
    if (!kept_terminals.empty()) {
        front = kept_front;
        shown = kept_shown;
        return kept_terminals;
    }
    std::vector<KeptTerminal> out;
    for (auto &t : terminals) {
        t->find_folder();
        out.push_back({t->folder, t->given});
    }
    front = terminal_at;
    shown = panel_showing(terminal_box);
    return out;
}

// Their tabs come at once. Each shell starts when its tab is first in front.
void Window::bring_terminals() {
    if (kept_terminals.empty() || !vte()) return;
    const auto kept = std::exchange(kept_terminals, {});
    for (const KeptTerminal &one : kept) add_terminal(one.folder, one.given);
    terminal_at = std::min(kept_front, terminals.size() - 1);
    if (trace) std::fprintf(stderr, "terminals back count=%zu front=%zu\n", terminals.size(), terminal_at);
}

// If they were open when the window closed, they are again. Their panel is there from
// the first frame on, so that the text keeps its place, and they come after it: loading
// VTE must not delay that frame.
void Window::bring_terminals_soon() {
    if (kept_terminals.empty() || !kept_shown) return;
    if (panel_height) {
        ensure_terminal_panel();
        // Whatever size the window gets, all but this is for the text.
        panel_starting = true;
        gtk_widget_set_size_request(panel_stack, -1, panel_height);
        show_panel(terminal_box, true);
        if (kept_messages) show_messages(true);
    }
    kept_timer = g_timeout_add_full(G_PRIORITY_LOW, 30, [](gpointer data) -> gboolean {
        auto *w = static_cast<Window *>(data);
        if (!w->first_paint) return G_SOURCE_CONTINUE;
        w->settle_panel();
        // Hidden meanwhile, or a build has the place. They wait then until they are asked for.
        const bool shown = w->panel_showing(w->terminal_box), wanted = shown || !w->panel_height;
        if (wanted && w->typing_recently()) return G_SOURCE_CONTINUE;
        w->kept_timer = 0;
        if (!wanted) return G_SOURCE_REMOVE;
        // The keyboard stays in the text.
        GtkWidget *had = gtk_window_get_focus(GTK_WINDOW(w->window));
        w->bring_terminals();
        if (w->terminals.empty()) {  // VTE is not there.
            w->show_panel(w->terminal_box, false);
            w->kept_shown = true;
            return G_SOURCE_REMOVE;
        }
        if (!shown) {
            w->show_panel(w->terminal_box, true);
            if (w->kept_messages) w->show_messages(true);
        }
        w->select_terminal(w->terminals[w->terminal_at].get());
        gtk_widget_grab_focus(had ? had : w->current().view->edit.widget);
        return G_SOURCE_REMOVE;
    }, this, nullptr);
}

// Shows them and goes there, or hides them, wherever the focus is.
void Window::show_terminal() {
    if (panel_showing(terminal_box)) return show_panel(terminal_box, false);
    bring_terminals();
    if (terminals.empty()) return new_terminal(terminal_folder());
    show_panel(terminal_box, true);
    select_terminal(terminals[terminal_at].get());
}

// A terminal that waits there already will do.
void Window::open_terminal(const fs::path &folder) {
    std::error_code ec;
    if (!fs::is_directory(folder, ec)) return message(home_path(folder) + " is not there.");
    bring_terminals();
    for (auto &t : terminals) {
        if ((t->started && !t->pid) || !t->running().empty()) continue;
        t->rename();
        if (!fs::equivalent(t->folder, folder, ec)) continue;
        show_panel(terminal_box, true);
        return select_terminal(t.get());
    }
    new_terminal(folder);
}

std::string Window::terminal_programs(int &count) const {
    std::string programs;
    for (auto &t : terminals)
        if (const std::string one = t->running(); !one.empty()) {
            programs += (count++ ? ", “" : "“") + one + "”";
        }
    return programs;
}

// What runs in the terminals would end with the window.
bool Window::leave_terminals() {
    int count = 0;
    const std::string programs = terminal_programs(count);
    if (!count) return true;
    return ask("Programs still run in the terminal", programs + " will be stopped if you quit.",
               {{"_Cancel", 0}, {"_Quit Anyway", 1}}, 0) == 1;
}

// Its programs get the keys, but for a few that lead out of it.
bool Window::terminal_key(Terminal &t, GdkEventKey *event) {
    const unsigned mods = event->state & (GDK_CONTROL_MASK | GDK_SHIFT_MASK | GDK_MOD1_MASK | GDK_SUPER_MASK);
    if (mods == (GDK_CONTROL_MASK | GDK_SHIFT_MASK)) {
        const guint key = gdk_keyval_to_lower(event->keyval);
        if (key == GDK_KEY_c) return vte()->copy(t.view, 1), true;
        if (key == GDK_KEY_v) return terminal_edit("paste");
    }
    const std::string id = keymap.alone(event);
    static constexpr std::string_view ours[] = {"show_terminal", "new_terminal", "command_palette", "focus_group_1", "focus_group_2",
                                                "focus_group_3", "focus_group_4", "zoom_in", "zoom_out", "zoom_reset"};
    const bool own = std::find(std::begin(ours), std::end(ours), id) != std::end(ours);
    if (!own && t.pick_key(event, mods)) return true;
    if (!t.ghost.empty()) {
        const guint key = event->keyval;
        const bool right = key == GDK_KEY_Right || key == GDK_KEY_KP_Right, end = key == GDK_KEY_End || key == GDK_KEY_KP_End;
        if ((!mods && (right || end)) || (mods == GDK_CONTROL_MASK && right)) return t.take(mods != 0);
    }
    if (!own) return false;
    run_command(id);
    return true;
}

bool Window::terminal_edit(const char *what) {
    Terminal *t = terminal_focused();
    if (!t) return false;
    const std::string_view action = what;
    if (action == "copy") vte()->copy(t->view, 1);
    else if (action == "paste") t->erase_pick(), t->show_end(), vte()->paste(t->view);
    else if (action == "select_all") vte()->select_all(t->view);
    return true;
}

// On a tab it is about that one, which comes to the front.
void Window::terminal_bar_menu(GdkEventButton *event) {
    GtkWidget *on = gtk_get_event_widget(reinterpret_cast<GdkEvent *>(event));
    Terminal *clicked = nullptr;
    for (auto &t : terminals)
        if (on && (on == t->tab || gtk_widget_is_ancestor(on, t->tab))) clicked = t.get();
    if (clicked) select_terminal(clicked);
    terminal_menu(clicked, event, true);
}

// The menu of the text of a terminal, or of the bar with its tab, if any.
void Window::terminal_menu(Terminal *t, GdkEventButton *event, bool bar) {
    if (t) gtk_widget_grab_focus(t->view);
    auto *menu = gtk_menu_new();
    gtk_menu_attach_to_widget(GTK_MENU(menu), terminal_box, nullptr);
    auto add = [&](const char *title, const char *id, bool enabled = true) {
        auto *item = gtk_menu_item_new_with_label(title);
        gtk_widget_set_sensitive(item, enabled);
        g_object_set_data(G_OBJECT(item), "do", const_cast<char *>(id));
        g_signal_connect(item, "activate", callback([](GtkMenuItem *item, Window *w) {
            const std::string_view id = static_cast<const char *>(g_object_get_data(G_OBJECT(item), "do"));
            if (id == "fresh") return w->new_terminal(w->terminal_folder());
            if (id == "close all") return w->close_terminals();
            Terminal *t = w->terminal_shown();
            if (!t) return;
            if (id == "new") w->new_terminal(t->folder);
            else if (id == "name") w->name_terminal(t);
            else if (id == "close") w->close_terminal(t, true);
            else gtk_widget_grab_focus(t->view), w->terminal_edit(id.data());
        }), this);
        gtk_menu_shell_append(GTK_MENU_SHELL(menu), item);
    };
    auto rule = [&] { gtk_menu_shell_append(GTK_MENU_SHELL(menu), gtk_separator_menu_item_new()); };
    if (!bar) {
        add("Copy", "copy", vte()->has_selection(t->view));
        add("Paste", "paste");
        add("Select All", "select_all");
        rule();
    }
    if (t) {
        add("Duplicate", "new");
        if (bar) add("Change Name…", "name");
        add("Close Terminal", "close");
    } else {
        add("New Terminal", "fresh");
    }
    if (bar) {
        add("Close All Tabs", "close all");
        rule();
        auto *stack = gtk_check_menu_item_new_with_label("Stack Tabs Vertically");
        gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(stack), settings.terminal_vertical);
        g_signal_connect(stack, "activate", callback([](GtkMenuItem *, Window *w) { w->run_command("toggle_terminal_tabs"); }), this);
        gtk_menu_shell_append(GTK_MENU_SHELL(menu), stack);
    }
    gtk_widget_show_all(menu);
    destroy_once_closed(menu);
    if (trace) std::fprintf(stderr, "terminal menu bar=%d tab=%d\n", int(bar), int(t != nullptr));
    gtk_menu_popup_at_pointer(GTK_MENU(menu), reinterpret_cast<GdkEvent *>(event));
}

}  // namespace stc
