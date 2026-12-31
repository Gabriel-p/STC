// Dragging tabs: the space that opens in a tab bar where the tab would land,
// and the move when it is dropped. Files dragged from another program use the
// same space and open where they are dropped.
#include "app/window.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace stc {
namespace {
constexpr gint64 kSlideUs = 130000;
constexpr int kFileSlot = 130;  // Pixels of the space for dragged files.

// Tabs dragged within STC. The data is a placeholder: the window knows the tab.
GtkTargetEntry tab_target{const_cast<char *>("STC_TAB"), GTK_TARGET_SAME_APP, 0x57C};

GdkAtom tab_atom() {
    static const GdkAtom atom = gdk_atom_intern_static_string("STC_TAB");
    return atom;
}

GdkAtom file_atom() {
    static const GdkAtom atom = gdk_atom_intern_static_string("text/uri-list");
    return atom;
}

constexpr guint kFileInfo = 0x57D;
GtkTargetEntry file_target{const_cast<char *>("text/uri-list"), 0, kFileInfo};
constexpr auto kAnyAction = GdkDragAction(GDK_ACTION_COPY | GDK_ACTION_MOVE | GDK_ACTION_LINK);

// Files are copied or linked as far as the other program is told: a move
// would have it delete them.
GdkDragAction file_action(GdkDragContext *ctx) {
    const auto offered = gdk_drag_context_get_actions(ctx);
    return offered & GDK_ACTION_COPY ? GDK_ACTION_COPY : offered & GDK_ACTION_LINK ? GDK_ACTION_LINK : GDK_ACTION_COPY;
}

int index_of(const Group &g, const Buffer *b) {
    for (size_t i = 0; i < g.tabs.size(); ++i)
        if (g.tabs[i].buf.get() == b) return static_cast<int>(i);
    return -1;
}
// Closes the slot a moment after the pointer left the last bar or editor.
void tab_drag_leave(GtkWidget *widget, Window *window) {
    g_signal_connect(widget, "drag-leave", callback([](GtkWidget *w, GdkDragContext *, guint, Window *win) {
        // Entering another bar or editor, GTK tells it first and only then
        // leaves this one: the slot there stays.
        if (!(win->drag_group || win->drag_files) || win->slot_leave || win->drag_over != w) return;
        // GTK also leaves just before a drop, hence the moment to wait.
        win->slot_leave = g_timeout_add(60, [](gpointer data) -> gboolean {
            auto *win = static_cast<Window *>(data);
            win->slot_leave = 0;
            win->drag_files = false;
            win->close_tab_slots(true);
            if (win->trace) std::fprintf(stderr, "tab slot closing\n");
            if (!win->slot_tick)
                win->slot_tick = gtk_widget_add_tick_callback(win->window, [](GtkWidget *, GdkFrameClock *, gpointer d) -> gboolean {
                    return static_cast<Window *>(d)->slide_tab_slots() ? G_SOURCE_CONTINUE : G_SOURCE_REMOVE;
                }, win, nullptr);
            return G_SOURCE_REMOVE;
        }, win);
    }), window);
}

// Files arrived: open them once the drag is over.
void take_files(Window *win, Group &g, int at, GtkSelectionData *data) {
    struct Drop {
        Window *win;
        Group *to;
        int at;
        std::vector<std::string> uris;
    };
    auto *drop = new Drop{win, &g, at, {}};
    if (gchar **uris = gtk_selection_data_get_uris(data)) {
        for (gchar **u = uris; *u; ++u) drop->uris.emplace_back(*u);
        g_strfreev(uris);
    }
    win->drag_files = false;
    if (win->slot_leave) g_source_remove(std::exchange(win->slot_leave, 0));
    g_idle_add_full(G_PRIORITY_HIGH_IDLE, [](gpointer data) -> gboolean {
        auto *d = static_cast<Drop *>(data);
        if (!d->win->closed) {
            d->win->clear_tab_slots();
            d->win->drop_files(*d->to, d->at, d->uris);
        }
        delete d;
        return G_SOURCE_REMOVE;
    }, drop, nullptr);
}
}  // namespace

void Window::tab_drag_source(GtkWidget *tab) {
    gtk_drag_source_set(tab, GDK_BUTTON1_MASK, &tab_target, 1, GDK_ACTION_MOVE);
    g_signal_connect(tab, "drag-begin", callback([](GtkWidget *w, GdkDragContext *ctx, gpointer) {
        auto *grp = static_cast<Group *>(g_object_get_data(G_OBJECT(w), "group"));
        Window *win = grp->win;
        win->drag_group = grp;
        win->drag_buffer = nullptr;
        for (auto &t : grp->tabs)
            if (t.box == w) win->drag_buffer = t.buf.get();
        // The tab itself follows the pointer.
        const int width = gtk_widget_get_allocated_width(w), height = gtk_widget_get_allocated_height(w);
        cairo_surface_t *image = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width, height);
        cairo_t *cr = cairo_create(image);
        gtk_widget_draw(w, cr);
        cairo_destroy(cr);
        cairo_surface_set_device_offset(image, -width / 2.0, -height / 2.0);
        gtk_drag_set_icon_surface(ctx, image);
        cairo_surface_destroy(image);
        win->drag_width = width;
        if (win->trace) std::fprintf(stderr, "tab drag begin group=%d\n", grp->index);
        // An open slot takes the tab's place, so nothing moves yet.
        const int at = index_of(*grp, win->drag_buffer);
        if (at >= 0) {
            gtk_widget_hide(w);
            win->open_tab_slot(*grp, at, false);
        }
    }), nullptr);
    g_signal_connect(tab, "drag-data-get", callback([](GtkWidget *, GdkDragContext *, GtkSelectionData *data, guint, guint, gpointer) {
        gtk_selection_data_set(data, gtk_selection_data_get_target(data), 8, reinterpret_cast<const guchar *>("tab"), 3);
    }), nullptr);
    g_signal_connect(tab, "drag-failed", callback([](GtkWidget *w, GdkDragContext *, GtkDragResult, gpointer) -> gboolean {
        // Dropped nowhere: the tab is back at once, not after GTK's animation.
        auto *grp = static_cast<Group *>(g_object_get_data(G_OBJECT(w), "group"));
        grp->win->clear_tab_slots();
        gtk_widget_show(w);
        return false;
    }), nullptr);
    g_signal_connect(tab, "drag-end", callback([](GtkWidget *w, GdkDragContext *, gpointer) {
        auto *grp = static_cast<Group *>(g_object_get_data(G_OBJECT(w), "group"));
        Window *win = grp->win;
        win->drag_group = nullptr;
        win->drag_buffer = nullptr;
        if (win->drop_pending) return;  // The drop shows the tab where it goes.
        win->clear_tab_slots();
        gtk_widget_show(w);
    }), nullptr);
}

// ── The slot ────────────────────────────────────────────────────────────

// Opens a slot as wide as the dragged tab before tab `at`, and closes the one
// open elsewhere, so the tabs slide apart as the pointer moves along the bar.
void Window::open_tab_slot(Group &g, int at, bool slide) {
    for (auto &s : tab_slots)
        if (s.to > 0 && s.group == &g && s.at == at) return;
    const double width = drag_width;
    gboolean animate = true;
    g_object_get(gtk_widget_get_settings(window), "gtk-enable-animations", &animate, nullptr);
    slide = slide && animate;
    const gint64 now = g_get_monotonic_time();
    close_tab_slots(slide);
    TabSlot s;
    s.group = &g;
    s.at = at;
    s.box = gtk_event_box_new();
    gtk_widget_set_name(s.box, "tab-slot");
    s.from = slide ? 0 : width;
    s.width = s.from;
    s.to = width;
    s.start = now;
    gtk_widget_set_size_request(s.box, static_cast<int>(s.width), -1);
    gtk_box_pack_start(GTK_BOX(g.strip), s.box, false, false, 0);
    // Slots on their way out are still children: count to the tab's widget.
    int child = -1;
    if (at < static_cast<int>(g.tabs.size()))
        gtk_container_child_get(GTK_CONTAINER(g.strip), g.tabs[static_cast<size_t>(at)].box, "position", &child, nullptr);
    gtk_box_reorder_child(GTK_BOX(g.strip), s.box, child);
    gtk_widget_show(s.box);
    tab_slots.push_back(s);
    if (trace) std::fprintf(stderr, "tab slot group=%d at=%d\n", g.index, at);
    if (!slot_tick)
        slot_tick = gtk_widget_add_tick_callback(window, [](GtkWidget *, GdkFrameClock *, gpointer data) -> gboolean {
            return static_cast<Window *>(data)->slide_tab_slots() ? G_SOURCE_CONTINUE : G_SOURCE_REMOVE;
        }, this, nullptr);
}

void Window::close_tab_slots(bool slide) {
    if (slot_leave) g_source_remove(std::exchange(slot_leave, 0));
    if (!slide) return clear_tab_slots();
    for (auto &s : tab_slots) {
        if (s.to <= 0) continue;
        s.from = s.width;
        s.to = 0;
        s.start = g_get_monotonic_time();
    }
}

void Window::clear_tab_slots() {
    if (slot_leave) g_source_remove(std::exchange(slot_leave, 0));
    for (auto &s : tab_slots) gtk_widget_destroy(s.box);
    tab_slots.clear();
}

// One frame. False when every slot has its final width.
bool Window::slide_tab_slots() {
    const gint64 now = g_get_monotonic_time();
    bool moving = false;
    for (size_t i = 0; i < tab_slots.size();) {
        TabSlot &s = tab_slots[i];
        const double t = std::clamp(double(now - s.start) / kSlideUs, 0.0, 1.0);
        const bool was = s.width != s.to;
        s.width = s.from + (s.to - s.from) * (1 - std::pow(1 - t, 3));
        if (t >= 1) s.width = s.to;
        if (t >= 1 && s.to <= 0) {
            gtk_widget_destroy(s.box);
            tab_slots.erase(tab_slots.begin() + static_cast<std::ptrdiff_t>(i));
            continue;
        }
        gtk_widget_set_size_request(s.box, static_cast<int>(s.width + 0.5), -1);
        if (t < 1) moving = true;
        else if (was && trace) std::fprintf(stderr, "tab slot open group=%d at=%d\n", s.group->index, s.at);
        ++i;
    }
    if (!moving) slot_tick = 0;
    return moving;
}

// Where the dragged tab goes when its middle is at x on `widget`: after the
// tabs whose middle its left edge has passed, measured as if no slot were
// open, so sliding tabs never move the answer. Over an editor, it goes last.
// The dragged tab's own place counts as one.
int Window::drop_index(Group &g, GtkWidget *widget, int x) {
    const int count = static_cast<int>(g.tabs.size());
    if (widget != g.bar)
        return count && !gtk_widget_get_visible(g.tabs.back().box) ? count - 1 : count;
    int sx = 0, sy = 0;
    gtk_widget_translate_coordinates(widget, g.strip, x, 0, &sx, &sy);
    const double left = sx - drag_width / 2.0;
    double at = 0;
    int own = -1;  // Before and after its own place are the same place.
    auto place = [&](int i) { return own >= 0 && own == i - 1 ? own : i; };
    for (int i = 0; i < count; ++i) {
        GtkWidget *box = g.tabs[static_cast<size_t>(i)].box;
        if (!gtk_widget_get_visible(box)) {
            own = i;
            continue;
        }
        const int width = gtk_widget_get_allocated_width(box);
        if (left < at + width / 2.0) return place(i);
        at += width;
    }
    return place(count);
}

// ── Dropping ────────────────────────────────────────────────────────────

void Window::place_tab(Group *from, Buffer *b, Group &to, int at) {
    if (!from || !b || to.index >= columns) return;
    const int index = index_of(*from, b);
    if (index < 0) return;
    gtk_widget_show(from->tabs[static_cast<size_t>(index)].box);
    if (from == &to) {
        // Within the bar: the slot counts the tab's own place, which goes.
        const int last = static_cast<int>(to.tabs.size()) - 1;
        reorder_tab(to, index, at > index ? at - 1 : at);
        select(to, std::min(at > index ? at - 1 : at, last));
    } else {
        move_tab(from->index, index, to.index);
        if (const int now = index_of(to, b); now >= 0) reorder_tab(to, now, at);
        if (const int now = index_of(to, b); now >= 0) select(to, now);
    }
    if (trace)
        std::fprintf(stderr, "tab dropped group=%d index=%d from group=%d\n", to.index, index_of(to, b), from->index);
}

// ── Files from other programs ───────────────────────────────────────────

// The pane at a place in a widget, or the one with the focus.
Group &Window::group_at(GtkWidget *widget, int x, int y) {
    for (auto *g : shown_groups()) {
        if (g->home) continue;  // Part of a pane.
        int gx = 0, gy = 0;
        if (gtk_widget_translate_coordinates(widget, g->box, x, y, &gx, &gy) && gx >= 0 && gy >= 0 &&
            gx < gtk_widget_get_allocated_width(g->box) && gy < gtk_widget_get_allocated_height(g->box))
            return *g;
    }
    return current();
}

// Opens dropped files before tab `at` of a group, also when another pane
// shows them, and a dropped folder joins the project.
void Window::drop_files(Group &g, int at, const std::vector<std::string> &uris) {
    if (g.index >= columns) return;
    std::vector<fs::path> folders;
    int opened = 0, elsewhere = 0;
    for (const auto &uri : uris) {
        gchar *name = g_filename_from_uri(uri.c_str(), nullptr, nullptr);
        if (!name) {
            ++elsewhere;
            continue;
        }
        const fs::path path = fs::path(name).lexically_normal();
        g_free(name);
        std::error_code ec;
        if (fs::is_directory(path, ec)) {
            folders.push_back(path);
            continue;
        }
        if (!fs::exists(path, ec)) {
            ++elsewhere;
            continue;
        }
        BufferPtr b = find_buffer(path);
        int index = b ? index_of(g, b.get()) : -1;
        if (index >= 0) {
            keep_tab(b.get());
            select(g, index);
            at = index + 1;
        } else {
            if (b) {
                keep_tab(b.get());
                select(g, add_tab(g, b));
            } else {
                open_path(path, 0, 0, g.index);
                b = find_buffer(path);
            }
            index = b ? index_of(g, b.get()) : -1;
            if (index < 0) continue;  // It could not be opened, and says so.
            reorder_tab(g, index, std::min(at, index));
            at = std::min(at, index) + 1;
        }
        ++opened;
    }
    if (trace) std::fprintf(stderr, "files dropped group=%d opened=%d folder=%s\n", g.index, opened,
                            folders.empty() ? "" : folders.front().c_str());
    for (const auto &folder : folders) add_folder(folder);
    if (elsewhere) message("Only files on this computer can be opened by dropping them.");
    gtk_window_present(GTK_WINDOW(window));
}

// The rest of the window, such as the side bar and the minimaps.
void Window::file_drop_target(GtkWidget *widget) {
    // No highlight: it would frame the whole window.
    gtk_drag_dest_set(widget, GtkDestDefaults(GTK_DEST_DEFAULT_MOTION | GTK_DEST_DEFAULT_DROP), &file_target, 1, kAnyAction);
    g_signal_connect(widget, "drag-motion", callback([](GtkWidget *w, GdkDragContext *ctx, gint x, gint y, guint time, Window *win) -> gboolean {
        if (gtk_drag_dest_find_target(w, ctx, nullptr) != file_atom()) return false;
        gdk_drag_status(ctx, file_action(ctx), time);
        if (win->slot_leave) g_source_remove(std::exchange(win->slot_leave, 0));
        win->drag_over = w;
        win->drag_files = true;
        win->drag_width = kFileSlot;
        Group &g = win->group_at(w, x, y);
        win->open_tab_slot(g, win->drop_index(g, w, x), true);
        return true;
    }), this);
    tab_drag_leave(widget, this);
    g_signal_connect(widget, "drag-data-received", callback([](GtkWidget *w, GdkDragContext *, gint x, gint y, GtkSelectionData *data, guint, guint, Window *win) {
        Group &g = win->group_at(w, x, y);
        take_files(win, g, win->drop_index(g, w, x), data);
    }), this);
}

// The tab bar and the editors of a group take dropped tabs and files.
// Scintilla's own text drops keep working: only these targets are handled here.
void Window::tab_drop_target(GtkWidget *widget, Group &g, bool editor) {
    if (editor) {
        GtkTargetList *list = gtk_drag_dest_get_target_list(widget);
        if (!list) return;
        // Scintilla asks for text/uri-list before text, so files stay files.
        gtk_target_list_add(list, tab_atom(), GTK_TARGET_SAME_APP, tab_target.info);
    } else {
        const GtkTargetEntry both[] = {tab_target, file_target};
        gtk_drag_dest_set(widget, GTK_DEST_DEFAULT_ALL, both, 2, kAnyAction);
    }
    g_object_set_data(G_OBJECT(widget), "drop-group", &g);
    g_signal_connect(widget, "drag-motion", callback([](GtkWidget *w, GdkDragContext *ctx, gint x, gint, guint time, gpointer) -> gboolean {
        const GdkAtom target = gtk_drag_dest_find_target(w, ctx, nullptr);
        const bool files = target == file_atom();
        if (target != tab_atom() && !files) return false;  // Text for Scintilla.
        auto *grp = static_cast<Group *>(g_object_get_data(G_OBJECT(w), "drop-group"));
        if (grp->home) grp = grp->home;
        Window *win = grp->win;
        gdk_drag_status(ctx, files ? file_action(ctx) : GDK_ACTION_MOVE, time);
        if (win->slot_leave) g_source_remove(std::exchange(win->slot_leave, 0));
        win->drag_over = w;
        win->drag_files = files;
        if (files) win->drag_width = kFileSlot;
        if (win->drag_group || files) win->open_tab_slot(*grp, win->drop_index(*grp, w, x), true);
        return true;
    }), nullptr);
    tab_drag_leave(widget, this);
    g_signal_connect(widget, "drag-data-received", callback([](GtkWidget *w, GdkDragContext *, gint x, gint, GtkSelectionData *data, guint, guint, gpointer) {
        const GdkAtom target = gtk_selection_data_get_target(data);
        if (target != tab_atom() && target != file_atom()) return;
        g_signal_stop_emission_by_name(w, "drag-data-received");  // Not text to insert.
        auto *grp = static_cast<Group *>(g_object_get_data(G_OBJECT(w), "drop-group"));
        if (grp->home) grp = grp->home;
        Window *win = grp->win;
        if (target == file_atom()) return take_files(win, *grp, win->drop_index(*grp, w, x), data);
        // The dragged tab's widget goes with the move: move after the drag ends.
        struct Drop {
            Window *win;
            Group *from;
            Buffer *b;
            Group *to;
            int at;
        };
        auto *drop = new Drop{win, win->drag_group, win->drag_buffer, grp, win->drop_index(*grp, w, x)};
        win->drop_pending = true;
        if (win->slot_leave) g_source_remove(std::exchange(win->slot_leave, 0));
        g_idle_add_full(G_PRIORITY_HIGH_IDLE, [](gpointer data) -> gboolean {
            auto *d = static_cast<Drop *>(data);
            if (!d->win->closed) {
                d->win->drop_pending = false;
                d->win->clear_tab_slots();
                d->win->place_tab(d->from, d->b, *d->to, d->at);
            }
            delete d;
            return G_SOURCE_REMOVE;
        }, drop, nullptr);
    }), nullptr);
}

}  // namespace stc
