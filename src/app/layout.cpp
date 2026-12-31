// Editor group layout: a tree of dividers whose leaves are groups. A new pane
// splits the cell of the group it comes from in half, in a direction, as the
// Origami package does in Sublime Text. Panes are found by direction from
// where they are on the screen. Also where the side bar sits.
#include "app/window.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>

namespace stc {

namespace {
int handle_size(GtkWidget *paned) {
    int size = 1;
    gtk_widget_style_get(paned, "handle-size", &size, nullptr);
    return size;
}

std::unique_ptr<Pane> leaf(Group *g) {
    auto p = std::make_unique<Pane>();
    p->group = g;
    return p;
}

std::unique_ptr<Pane> split(bool vertical, std::unique_ptr<Pane> a, std::unique_ptr<Pane> b, double ratio) {
    auto p = std::make_unique<Pane>();
    p->vertical = vertical;
    p->ratio = ratio;
    a->parent = p.get();
    b->parent = p.get();
    p->first = std::move(a);
    p->second = std::move(b);
    return p;
}

// Columns (or rows, along `vertical`) that a part of the tree spans.
int units(const Pane &p, bool vertical) {
    if (p.group) return 1;
    const int a = units(*p.first, vertical), b = units(*p.second, vertical);
    return p.vertical == vertical ? a + b : std::max(a, b);
}

void leaves(Pane &p, std::vector<Pane *> &out) {
    if (p.group) return out.push_back(&p);
    leaves(*p.first, out);
    leaves(*p.second, out);
}

// The owning pointer that holds `p` in the tree.
std::unique_ptr<Pane> &slot(std::unique_ptr<Pane> &root, Pane *p) {
    if (!p->parent) return root;
    return p->parent->first.get() == p ? p->parent->first : p->parent->second;
}

struct Rect {
    int x = 0, y = 0, w = 0, h = 0;
};

const char *direction_name(Direction d) {
    switch (d) {
    case Direction::Left: return "left";
    case Direction::Right: return "right";
    case Direction::Up: return "up";
    default: return "down";
    }
}
}  // namespace

std::vector<Group *> Window::shown_groups(Group *first) {
    std::vector<Group *> out;
    if (first) out.push_back(first);
    for (int i = 0; i < columns && i < static_cast<int>(groups.size()); ++i)
        if (groups[i].get() != first) out.push_back(groups[i].get());
    for (auto &g : side_groups)
        if (g->home && g.get() != first) out.push_back(g.get());
    return out;
}

std::vector<Group *> Window::ordered_groups() {
    std::vector<Pane *> all;
    if (panes) leaves(*panes, all);
    std::vector<Group *> out;
    for (Pane *p : all) out.push_back(p->group);
    return out;
}

Pane *Window::pane_of(Group &g) {
    if (!panes) return nullptr;
    std::vector<Pane *> all;
    leaves(*panes, all);
    for (Pane *p : all)
        if (p->group == &g) return p;
    return nullptr;
}

// Builds the widgets for the tree. The group boxes leave the old dividers
// (the window keeps a reference to each), and the old dividers go.
void Window::build_layout() {
    layout_building = true;
    for (auto &g : groups)
        if (GtkWidget *parent = gtk_widget_get_parent(g->box)) gtk_container_remove(GTK_CONTAINER(parent), g->box);
    GList *old = gtk_container_get_children(GTK_CONTAINER(groups_area));
    for (GList *item = old; item; item = item->next) gtk_widget_destroy(GTK_WIDGET(item->data));
    g_list_free(old);
    std::function<GtkWidget *(Pane &)> make = [&](Pane &p) -> GtkWidget * {
        if (p.group) {
            p.paned = nullptr;
            return p.group->box;
        }
        p.paned = gtk_paned_new(p.vertical ? GTK_ORIENTATION_VERTICAL : GTK_ORIENTATION_HORIZONTAL);
        gtk_paned_pack1(GTK_PANED(p.paned), make(*p.first), true, false);
        gtk_paned_pack2(GTK_PANED(p.paned), make(*p.second), true, false);
        g_object_set_data(G_OBJECT(p.paned), "pane", &p);
        g_signal_connect(p.paned, "notify::position", callback([](GObject *obj, GParamSpec *, Window *w) {
            if (w->layout_building || w->ratios_pending) return;
            auto *pane = static_cast<Pane *>(g_object_get_data(obj, "pane"));
            GtkAllocation a;
            gtk_widget_get_allocation(pane->paned, &a);
            const int extent = (pane->vertical ? a.height : a.width) - handle_size(pane->paned);
            if (extent <= 1) return;
            // GTK moves it with the room, never quite in proportion. Only what was dragged counts.
            if (std::exchange(pane->extent, extent) != extent) return;
            pane->ratio = std::clamp(gtk_paned_get_position(GTK_PANED(pane->paned)) / double(extent), 0.02, 0.98);
            w->schedule_session();
        }), this);
        return p.paned;
    };
    GtkWidget *root = make(*panes);
    gtk_box_pack_start(GTK_BOX(groups_area), root, true, true, 0);
    gtk_widget_show_all(root);
    layout_building = false;
    apply_ratios();
}

// Sets every divider from its ratio, top down from the area's size, since
// inner dividers have no size of their own until the outer ones are placed.
void Window::apply_ratios() {
    GtkAllocation a;
    gtk_widget_get_allocation(groups_area, &a);
    if (!panes || panes->group || a.width <= 1 || a.height <= 1) {
        ratios_pending = panes && !panes->group;
        return;
    }
    ratios_pending = true;  // Positions set here are not read back as ratios.
    std::function<void(Pane &, int, int)> place = [&](Pane &p, int width, int height) {
        if (p.group) return;
        const int extent = (p.vertical ? height : width) - handle_size(p.paned);
        const int at = std::max(1, int(std::lround(p.ratio * extent)));
        p.extent = extent;
        gtk_paned_set_position(GTK_PANED(p.paned), at);
        const int rest = std::max(1, extent - at);
        if (p.vertical) {
            place(*p.first, width, at);
            place(*p.second, width, rest);
        } else {
            place(*p.first, at, height);
            place(*p.second, rest, height);
        }
    };
    place(*panes, a.width, a.height);
    ratios_pending = false;
}

// Common work after the tree changed shape.
void Window::layout_changed(bool quiet) {
    build_layout();
    // Wide-line checks wait for the panes' final sizes, then run once.
    layout_settle_us = g_get_monotonic_time() + 250000;
    g_timeout_add(300, [](gpointer data) -> gboolean {
        auto *w = static_cast<Window *>(data);
        if (!w->closed)
            for (int i = 0; i < w->columns; ++i) w->update_hscroll(*w->groups[i]);
        return G_SOURCE_REMOVE;
    }, this);
    if (focus >= columns) focus = columns - 1;
    mark_pane();
    for (int i = 0; i < columns; ++i) minimap_follow(*groups[i]);
    if (!quiet) gtk_widget_grab_focus(current().view->edit.widget);
    if (trace) std::fprintf(stderr, "layout %s groups=%d\n", layout_spec().c_str(), columns);
    update_menu_checks();
    schedule_session();
    title();
    refresh();
}

// The group on the screen next to `g` in direction `d`: the one sharing that
// edge with the longest overlap, as Origami picks.
Group *Window::neighbour(Group &g, Direction d) {
    auto rect = [&](Group &x) {
        Rect r;
        gtk_widget_translate_coordinates(x.box, groups_area, 0, 0, &r.x, &r.y);
        r.w = gtk_widget_get_allocated_width(x.box);
        r.h = gtk_widget_get_allocated_height(x.box);
        return r;
    };
    const Rect from = rect(g);
    if (from.w <= 1) return nullptr;
    const int slack = 12;  // The divider's handle and rounding.
    Group *best = nullptr;
    int best_overlap = 0;
    for (int i = 0; i < columns; ++i) {
        Group &o = *groups[i];
        if (&o == &g) continue;
        const Rect r = rect(o);
        bool touches = false;
        int overlap = 0;
        switch (d) {
        case Direction::Right: touches = std::abs(r.x - (from.x + from.w)) <= slack; break;
        case Direction::Left: touches = std::abs((r.x + r.w) - from.x) <= slack; break;
        case Direction::Down: touches = std::abs(r.y - (from.y + from.h)) <= slack; break;
        case Direction::Up: touches = std::abs((r.y + r.h) - from.y) <= slack; break;
        }
        if (d == Direction::Left || d == Direction::Right)
            overlap = std::min(from.y + from.h, r.y + r.h) - std::max(from.y, r.y);
        else
            overlap = std::min(from.x + from.w, r.x + r.w) - std::max(from.x, r.x);
        if (touches && overlap > best_overlap) {
            best = &o;
            best_overlap = overlap;
        }
    }
    return best;
}

// Splits the cell of `from` in half. The new group goes on side `d` and, when
// `with_tab`, starts with an empty untitled tab. Focus stays on `from`.
Group *Window::create_pane(Group &from, Direction d, bool with_tab) {
    if (columns >= kMaxGroups) {
        message("STC shows at most " + std::to_string(kMaxGroups) + " panes. Layout: Close Pane removes one.");
        return nullptr;
    }
    Pane *at = pane_of(from);
    if (!at) return nullptr;
    Group &g = ensure_group(columns);
    ++columns;
    std::unique_ptr<Pane> &holder = slot(panes, at);
    Pane *parent = at->parent;
    std::unique_ptr<Pane> old = std::move(holder);
    const bool vertical = d == Direction::Up || d == Direction::Down;
    const bool before = d == Direction::Left || d == Direction::Up;
    holder = before ? split(vertical, leaf(&g), std::move(old), 0.5) : split(vertical, std::move(old), leaf(&g), 0.5);
    holder->parent = parent;
    if (with_tab) new_file(&g);
    focus = from.index;
    if (trace) std::fprintf(stderr, "pane created group=%d %s of group=%d\n", g.index, direction_name(d), from.index);
    layout_changed(false);
    return &g;
}

// Takes `from` out of the tree: its tabs join `into`, its sibling takes its
// space, and it moves past the shown groups.
void Window::merge_group(Group &from, Group &into) {
    show_alone(from);
    save_state(from);
    while (!from.tabs.empty()) {
        BufferPtr b = from.tabs.front().buf;
        const bool present = std::any_of(into.tabs.begin(), into.tabs.end(), [&](const Tab &t) { return t.buf == b; });
        if (!present) {
            const int at = add_tab(into, b);
            into.tabs[at].state = from.tabs.front().state;
            into.tabs[at].placed = from.tabs.front().placed;
        }
        gtk_widget_destroy(from.tabs.front().box);
        from.tabs.erase(from.tabs.begin());
    }
    from.active = -1;
    from.recent.clear();
    attach(from, nullptr);
    release_views(from, nullptr);
    if (into.active < 0 && !into.tabs.empty()) show(into, 0);
    if (Pane *p = pane_of(from); p && p->parent) {
        Pane *parent = p->parent;
        std::unique_ptr<Pane> sibling = std::move(parent->first.get() == p ? parent->second : parent->first);
        sibling->parent = parent->parent;
        slot(panes, parent) = std::move(sibling);
    }
    const int index = from.index;
    std::rotate(groups.begin() + index, groups.begin() + index + 1, groups.begin() + columns);
    for (size_t i = 0; i < groups.size(); ++i) groups[i]->index = static_cast<int>(i);
    --columns;
    focus = into.index;
}

void Window::close_group(int index) {
    if (columns == 1 || index < 0 || index >= columns) return message("There is only one pane.");
    Group &from = *groups[index];
    Pane *p = pane_of(from);
    if (!p || !p->parent) return;
    // The group nearest to it in the part that takes its space.
    const bool was_first = p->parent->first.get() == p;
    Pane *near = was_first ? p->parent->second.get() : p->parent->first.get();
    while (!near->group) near = was_first ? near->first.get() : near->second.get();
    Group &into = *near->group;
    Buffer *shown = from.active >= 0 ? from.tabs[from.active].buf.get() : nullptr;
    merge_group(from, into);
    layout_changed(true);
    if (shown) {
        for (size_t i = 0; i < into.tabs.size(); ++i)
            if (into.tabs[i].buf.get() == shown) return select(into, static_cast<int>(i));
    }
    focus_group(into.index);
}

// Origami's destroy_pane: the pane next to this one in that direction goes,
// and its tabs join this one.
void Window::destroy_pane(Direction d) {
    Group &g = current();
    Group *other = neighbour(g, d);
    if (!other) return message(std::string("No pane ") + direction_name(d) + " of this one.");
    merge_group(*other, g);
    layout_changed(false);
    focus_group(g.index);
}

// Origami's travel_to_pane, which makes a pane there when there is none.
void Window::travel_to_pane(Direction d) {
    Group &g = current();
    Group *to = neighbour(g, d);
    if (!to) to = create_pane(g, d, true);
    if (to) focus_group(to->index);
}

// Origami's carry_file_to_pane and clone_file_to_pane. Carrying moves the
// active tab; cloning shows the same file there too, at the same place.
void Window::carry_file_to_pane(Direction d, bool clone) {
    Group &g = current();
    if (g.active < 0) return travel_to_pane(d);
    Group *to = neighbour(g, d);
    if (!to) to = create_pane(g, d, false);
    if (!to) return;
    if (!clone) return move_tab(g.index, g.active, to->index);
    save_state(g);
    const Tab copy = g.tabs[g.active];
    for (size_t i = 0; i < to->tabs.size(); ++i)
        if (to->tabs[i].buf == copy.buf) return select(*to, static_cast<int>(i));
    const int at = add_tab(*to, copy.buf);
    to->tabs[at].state = copy.state;
    to->tabs[at].placed = copy.placed;
    select(*to, at);
}

// Origami's create_pane_with_file: a new pane in that direction, and the
// active file moves into it.
void Window::create_pane_with_file(Direction d) {
    Group &g = current();
    if (g.active < 0) {
        if (Group *made = create_pane(g, d, true)) focus_group(made->index);
        return;
    }
    if (Group *made = create_pane(g, d, false)) move_tab(g.index, g.active, made->index);
}

// The focused pane takes `fraction` of the width and height it can; the rest
// keep their proportions. Even Out undoes it.
void Window::zoom_pane(double fraction) {
    Pane *p = pane_of(current());
    if (!p || !p->parent) return;
    for (bool vertical : {false, true}) {
        std::vector<std::pair<Pane *, bool>> path;  // Ancestor and whether the pane is in its first part.
        for (Pane *c = p; c->parent; c = c->parent)
            if (c->parent->vertical == vertical) path.emplace_back(c->parent, c->parent->first.get() == c);
        if (path.empty()) continue;
        const double share = std::pow(fraction, 1.0 / double(path.size()));
        for (auto &[ancestor, in_first] : path) ancestor->ratio = in_first ? share : 1 - share;
    }
    apply_ratios();
    schedule_session();
}

void Window::even_out_panes() {
    if (!panes) return;
    std::function<void(Pane &)> even = [&](Pane &p) {
        if (p.group) return;
        const int a = units(*p.first, p.vertical), b = units(*p.second, p.vertical);
        p.ratio = double(a) / double(a + b);
        even(*p.first);
        even(*p.second);
    };
    even(*panes);
    apply_ratios();
    schedule_session();
}

// Presets: columns, rows or a 2x2 grid, evenly spaced. Tabs of groups that
// go away join the last group that stays.
void Window::set_layout(Layout kind, int count, bool quiet) {
    if (kind == Layout::Grid) count = 4;
    count = std::clamp(count, 1, kMaxGroups);
    const int before = columns;
    while (columns > count) merge_group(*groups[columns - 1], *groups[count - 1]);
    for (int i = 0; i < count; ++i) ensure_group(i);
    columns = count;
    std::vector<std::unique_ptr<Pane>> parts;
    for (int i = 0; i < count; ++i) parts.push_back(leaf(groups[i].get()));
    auto chain = [&](bool vertical, size_t from, size_t to) {
        std::unique_ptr<Pane> tree = std::move(parts[to - 1]);
        for (size_t i = to - 1; i-- > from;) tree = split(vertical, std::move(parts[i]), std::move(tree), 0.5);
        return tree;
    };
    if (kind == Layout::Grid)
        panes = split(true, chain(false, 0, 2), chain(false, 2, 4), 0.5);
    else
        panes = chain(kind == Layout::Rows, 0, size_t(count));
    std::function<void(Pane &)> even = [&](Pane &p) {
        if (p.group) return;
        const int a = units(*p.first, p.vertical), b = units(*p.second, p.vertical);
        p.ratio = double(a) / double(a + b);
        even(*p.first);
        even(*p.second);
    };
    even(*panes);
    // Added groups start with an empty tab, as new panes do; a restored
    // session fills its groups itself.
    if (!quiet) {
        const int keep = focus;
        for (int i = before; i < count; ++i)
            if (groups[i]->tabs.empty()) new_file(groups[i].get());
        focus = keep;
    }
    layout_changed(quiet);
}

void Window::ensure_groups(int count, bool with_tabs) {
    count = std::min(count, kMaxGroups);
    while (columns < count) {
        const int before = focus;
        if (!create_pane(*groups[columns - 1], Direction::Right, with_tabs)) break;
        focus = before;
    }
}

// The tree as text for the session: "g<index>" for a group,
// "h<ratio>(first,second)" or "v<ratio>(first,second)" for a divider.
std::string Window::layout_spec() const {
    std::function<std::string(const Pane &)> spec = [&](const Pane &p) -> std::string {
        if (p.group) return "g" + std::to_string(p.group->index);
        char ratio[G_ASCII_DTOSTR_BUF_SIZE];
        g_ascii_formatd(ratio, sizeof ratio, "%.3f", p.ratio);  // A point whatever the locale.
        return std::string(p.vertical ? "v" : "h") + ratio + "(" + spec(*p.first) + "," + spec(*p.second) + ")";
    };
    return panes ? spec(*panes) : "g0";
}

bool Window::restore_layout(const std::string &text) {
    size_t at = 0;
    int most = -1;
    std::vector<int> seen;
    std::function<std::unique_ptr<Pane>()> parse = [&]() -> std::unique_ptr<Pane> {
        if (at >= text.size()) return nullptr;
        const char kind = text[at++];
        if (kind == 'g') {
            const size_t end = text.find_first_not_of("0123456789", at);
            const int index = std::atoi(text.substr(at, end - at).c_str());
            at = end == std::string::npos ? text.size() : end;
            if (index < 0 || index >= kMaxGroups || std::count(seen.begin(), seen.end(), index)) return nullptr;
            seen.push_back(index);
            most = std::max(most, index);
            return leaf(&ensure_group(index));
        }
        if (kind != 'h' && kind != 'v') return nullptr;
        const size_t open = text.find('(', at);
        if (open == std::string::npos) return nullptr;
        const double ratio = std::clamp(g_ascii_strtod(text.substr(at, open - at).c_str(), nullptr), 0.02, 0.98);
        at = open + 1;
        auto a = parse();
        if (!a || at >= text.size() || text[at++] != ',') return nullptr;
        auto b = parse();
        if (!b || at >= text.size() || text[at++] != ')') return nullptr;
        return split(kind == 'v', std::move(a), std::move(b), ratio);
    };
    auto tree = parse();
    // Every group from 0 to the highest, once each.
    if (!tree || at != text.size() || int(seen.size()) != most + 1) return false;
    while (columns > most + 1) merge_group(*groups[columns - 1], *groups[0]);
    columns = most + 1;
    panes = std::move(tree);
    layout_changed(true);
    return true;
}

// The side bar is the first child of side_paned on the left and the second
// on the right; either way the editors take the window's extra width.
void Window::place_sidebar() {
    GtkPaned *pane = GTK_PANED(side_paned);
    if (trace && !sidebar_place_pending) std::fprintf(stderr, "sidebar side=%s\n", sidebar_right ? "right" : "left");
    GtkWidget *first = sidebar_right ? body_paned : sidebar, *second = sidebar_right ? sidebar : body_paned;
    if (gtk_paned_get_child1(pane) != first) {
        std::vector<GtkWidget *> held;
        for (GtkWidget *child : {sidebar, body_paned})
            if (gtk_widget_get_parent(child)) {
                held.push_back(GTK_WIDGET(g_object_ref(child)));
                gtk_container_remove(GTK_CONTAINER(side_paned), child);
            }
        gtk_paned_pack1(pane, first, first == body_paned, false);
        gtk_paned_pack2(pane, second, second == body_paned, false);
        for (GtkWidget *child : held) g_object_unref(child);
    }
    // Its button is on the same side of the bar at the bottom.
    if (GtkWidget *side = sidebar_right ? bottom_bar : gear_box; sidebar_button && side && gtk_widget_get_parent(sidebar_button) != side) {
        g_object_ref(sidebar_button);
        if (GtkWidget *now = gtk_widget_get_parent(sidebar_button)) gtk_container_remove(GTK_CONTAINER(now), sidebar_button);
        auto *style = gtk_widget_get_style_context(sidebar_button);
        if (sidebar_right) {
            gtk_box_pack_end(GTK_BOX(side), sidebar_button, false, false, 0);
            gtk_style_context_add_class(style, "right");
        } else {
            gtk_box_pack_start(GTK_BOX(side), sidebar_button, false, false, 0);
            gtk_box_reorder_child(GTK_BOX(side), sidebar_button, 0);
            gtk_style_context_remove_class(style, "right");
        }
        g_object_unref(sidebar_button);
    }
    const bool alone = sidebar_right || kind == WindowKind::Settings;
    for (GtkWidget *w : {gear, sidebar_button}) {
        if (!w) continue;  // The window is still being made.
        auto *style = gtk_widget_get_style_context(w);
        if ((w == gear) == alone) gtk_style_context_add_class(style, "first");
        else gtk_style_context_remove_class(style, "first");
    }
    if (!sidebar_right) {
        gtk_paned_set_position(pane, sidebar_width);
        sidebar_place_pending = false;
        return;
    }
    GtkAllocation a;
    gtk_widget_get_allocation(side_paned, &a);
    if (a.width <= 1) {
        sidebar_place_pending = true;  // At the first allocation.
        return;
    }
    sidebar_place_pending = false;
    gtk_paned_set_position(pane, std::max(100, a.width - sidebar_width - handle_size(side_paned)));
}

}  // namespace stc
