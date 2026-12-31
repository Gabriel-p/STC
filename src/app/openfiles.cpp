// The files at the top of the side bar: those open in tabs that no folder
// below them has, under the number of their pane, as Sublime Text lists its
// groups.
#include "app/window.hpp"
#include "project/icons.hpp"

#include <algorithm>
#include <cstdio>

namespace stc {

// Whether the side bar's folders have no row for it.
bool Window::outside_folders(const Buffer *b) const {
    return b->path.empty() || b->repl || (!tree_key(b->path) && project_folder(b->path).empty());
}

void Window::open_files_soon() {
    if (closed || quitting || open_files_timer || kind == WindowKind::Settings) return;
    open_files_timer = g_timeout_add_full(G_PRIORITY_LOW, 40, [](gpointer data) -> gboolean {
        auto *w = static_cast<Window *>(data);
        if (!w->first_paint || w->typing_recently()) return G_SOURCE_CONTINUE;
        w->open_files_timer = 0;
        w->list_open_files();
        return G_SOURCE_REMOVE;
    }, this, nullptr);
}

void Window::list_open_files() {
    if (closed || !gtk_widget_get_visible(sidebar)) return;
    std::vector<OpenRow> rows;
    for (int i = 0; i < columns; ++i)
        for (const Tab &t : groups[i]->tabs)
            if (outside_folders(t.buf.get())) {
                const Buffer *b = t.buf.get();
                rows.push_back({i, b->serial, b->name(), b->repl ? b->repl->command : b->path.empty() ? "" : home_path(b->path), b->repl != nullptr});
            }
    const bool same = rows.size() == open_rows.size() && std::equal(rows.begin(), rows.end(), open_rows.begin(), [](const OpenRow &x, const OpenRow &y) {
        return x.pane == y.pane && x.serial == y.serial && x.name == y.name && x.tip == y.tip;
    });
    if (!same) {
        if (!open_files) {
            open_files = gtk_scrolled_window_new(nullptr, nullptr);
            gtk_widget_set_name(open_files, "open-files");
            gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(open_files), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
            gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(open_files), true);
            gtk_box_pack_start(GTK_BOX(sidebar), open_files, false, false, 0);
            gtk_box_reorder_child(GTK_BOX(sidebar), open_files, 0);
        }
        if (GtkWidget *old = gtk_bin_get_child(GTK_BIN(open_files))) gtk_widget_destroy(old);
        auto *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
        gtk_widget_set_margin_bottom(box, 10);  // Apart from the folders.
        open_rows = std::move(rows);
        int pane = -1;
        for (OpenRow &r : open_rows) {
            if (r.pane != pane) {
                pane = r.pane;
                auto *head = gtk_label_new(("PANE " + std::to_string(pane + 1)).c_str());
                gtk_label_set_xalign(GTK_LABEL(head), 0);
                gtk_style_context_add_class(gtk_widget_get_style_context(head), "stc-heading");
                gtk_box_pack_start(GTK_BOX(box), head, false, false, 0);
            }
            add_open_row(box, r);
        }
        gtk_container_add(GTK_CONTAINER(open_files), box);
        gtk_widget_show_all(open_files);
        gtk_widget_set_visible(open_files, !open_rows.empty());
    }
    mark_open_files(!same);
}

void Window::add_open_row(GtkWidget *box, OpenRow &r) {
    r.box = gtk_event_box_new();
    gtk_widget_set_name(r.box, "open-file");
    auto *line = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 5);
    gtk_widget_set_margin_start(line, 14);
    gtk_widget_set_margin_end(line, 10);
    gtk_widget_set_margin_top(line, 2);
    gtk_widget_set_margin_bottom(line, 3);
    const std::string kind = r.repl ? "a.py" : r.name;
    auto *picture = gtk_image_new_from_surface(tree_icon(std::string(icon_for(kind)), false, false, false));
    r.label = gtk_label_new(r.name.c_str());
    gtk_label_set_xalign(GTK_LABEL(r.label), 0);
    gtk_label_set_ellipsize(GTK_LABEL(r.label), PANGO_ELLIPSIZE_MIDDLE);
    r.mark = gtk_label_new("");
    gtk_widget_set_name(r.mark, "open-mark");
    gtk_box_pack_start(GTK_BOX(line), picture, false, false, 0);
    gtk_box_pack_start(GTK_BOX(line), r.label, true, true, 0);
    gtk_box_pack_start(GTK_BOX(line), r.mark, false, false, 0);
    gtk_container_add(GTK_CONTAINER(r.box), line);
    gtk_widget_set_tooltip_text(r.box, r.tip.empty() ? nullptr : r.tip.c_str());
    gtk_box_pack_start(GTK_BOX(box), r.box, false, false, 0);
    g_signal_connect(r.box, "button-press-event", callback([](GtkWidget *row, GdkEventButton *ev, Window *w) -> gboolean {
        for (const OpenRow &o : w->open_rows) {
            if (o.box != row || o.pane >= w->columns) continue;
            Group &g = *w->groups[o.pane];
            for (size_t i = 0; i < g.tabs.size(); ++i) {
                if (g.tabs[i].buf->serial != o.serial) continue;
                const int at = static_cast<int>(i);
                if (ev->type == GDK_2BUTTON_PRESS && ev->button == 1) w->keep_tab(g.tabs[i].buf.get());
                if (ev->type != GDK_BUTTON_PRESS) return true;
                if (ev->button == 1) w->select(g, at);
                else if (ev->button == 2) w->close_tab(g, at);
                else if (ev->button == 3) w->tab_menu(g, at, ev);
                return true;
            }
        }
        return true;
    }), this);
}

// Which one is shown, which have unsaved changes and which are previews.
void Window::mark_open_files(bool fresh) {
    const Buffer *now = active_buffer();
    const uint64_t serial = now ? now->serial : 0;
    const bool moved = serial != open_active || focus != open_focus;
    open_active = serial;
    open_focus = focus;
    std::string list;
    GtkWidget *shown = nullptr;
    for (const OpenRow &r : open_rows) {
        const Group &g = *groups[r.pane];
        const auto t = std::find_if(g.tabs.begin(), g.tabs.end(), [&](const Tab &tab) { return tab.buf->serial == r.serial; });
        if (t == g.tabs.end()) continue;
        const bool on = r.pane == focus && r.serial == serial;
        if (on) shown = r.box;
        gtk_widget_set_name(r.box, on ? "open-file-shown" : "open-file");
        const char *mark = t->buf->unsaved() ? "●" : "";
        if (std::string_view(gtk_label_get_text(GTK_LABEL(r.mark))) != mark) gtk_label_set_text(GTK_LABEL(r.mark), mark);
        auto *style = gtk_widget_get_style_context(r.label);
        if (t->transient) gtk_style_context_add_class(style, "transient");
        else gtk_style_context_remove_class(style, "transient");
        list += " " + std::to_string(r.pane + 1) + ":" + r.name + (t->buf->unsaved() ? "*" : "") + (on ? "<" : "");
    }
    // At most two fifths of the side bar; the folders have the rest.
    if (open_files) {
        const int room = std::max(110, gtk_widget_get_allocated_height(sidebar) * 2 / 5);
        if (gtk_scrolled_window_get_max_content_height(GTK_SCROLLED_WINDOW(open_files)) != room)
            gtk_scrolled_window_set_max_content_height(GTK_SCROLLED_WINDOW(open_files), room);
    }
    if (trace && list != open_listed) std::fprintf(stderr, "open files%s\n", list.c_str());
    open_listed = std::move(list);
    if (!shown || !(moved || fresh)) return;
    // The row of the file shown before does not stay selected below.
    if (tree) {
        tree_selecting = true;
        gtk_tree_selection_unselect_all(gtk_tree_view_get_selection(GTK_TREE_VIEW(tree)));
        tree_selecting = false;
        followed.clear();
    }
    g_idle_add_full(GDK_PRIORITY_REDRAW + 10, [](gpointer data) -> gboolean {
        auto *w = static_cast<Window *>(data);
        if (w->closed || !w->open_files) return G_SOURCE_REMOVE;
        for (const OpenRow &r : w->open_rows) {
            if (std::string_view(gtk_widget_get_name(r.box)) != "open-file-shown") continue;
            GtkAllocation a;
            gtk_widget_get_allocation(r.box, &a);
            GtkAdjustment *adj = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(w->open_files));
            gtk_adjustment_clamp_page(adj, a.y, a.y + a.height);
        }
        return G_SOURCE_REMOVE;
    }, this, nullptr);
}

}  // namespace stc
