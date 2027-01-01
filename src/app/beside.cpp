// Tabs of one pane shown side by side for a while, as Sublime Text's Tab
// Multi-Select: Ctrl+click on a tab adds it or takes it away, and a plain click
// shows one alone. The pane itself always is the one of these sheets that has the
// focus, so whatever acts on the current tab needs to know nothing of this. The
// others are groups without a tab bar. When one of them gets the focus, it and the
// pane trade their widgets, and nothing moves on the screen.
#include "app/window.hpp"

#include <algorithm>
#include <cstdio>
#include <utility>

namespace stc {
namespace {
constexpr int kFirstSide = 100;  // Their index: none that a pane can have.

int tab_index(const Group &g, const Buffer *b) {
    for (size_t i = 0; i < g.tabs.size(); ++i)
        if (g.tabs[i].buf.get() == b) return static_cast<int>(i);
    return -1;
}

bool holds(const std::vector<Buffer *> &list, const Buffer *b) { return std::find(list.begin(), list.end(), b) != list.end(); }
}  // namespace

std::vector<Group *> Window::every_group() const {
    std::vector<Group *> out;
    out.reserve(groups.size() + side_groups.size());
    for (auto &g : groups) out.push_back(g.get());
    for (auto &g : side_groups) out.push_back(g.get());
    return out;
}

// A group on the screen by its index, for answers that come later.
Group *Window::group_at_index(int index) {
    if (index >= 0 && index < columns) return groups[static_cast<size_t>(index)].get();
    for (auto &g : side_groups)
        if (g->index == index && g->home) return g.get();
    return nullptr;
}

// The tab that a group shows, which for a sheet beside another is one of its pane.
Tab *Window::tab_of(Group &g) {
    if (g.home) {
        const int at = tab_index(*g.home, g.want);
        return at < 0 ? nullptr : &g.home->tabs[static_cast<size_t>(at)];
    }
    return g.active >= 0 && g.active < static_cast<int>(g.tabs.size()) ? &g.tabs[static_cast<size_t>(g.active)] : nullptr;
}

// What the widgets of a group are told about: they may be another's by now.
void Window::own_sheet(Group &g) {
    g.sheet->group = &g;
    for (auto &v : g.views) {
        v->group = &g;
        g_object_set_data(G_OBJECT(v->edit.widget), "drop-group", &g);
    }
}

// In the order of their tabs.
void Window::arrange_sheets(Group &g) {
    if (g.sides.empty()) return;
    std::vector<std::pair<int, GtkWidget *>> rows{{g.active, g.row}};
    for (Group *side : g.sides) rows.emplace_back(tab_index(g, side->want), side->row);
    std::sort(rows.begin(), rows.end());
    for (size_t i = 0; i < rows.size(); ++i) gtk_box_reorder_child(GTK_BOX(g.area), rows[i].second, static_cast<int>(i));
}

void Window::beside_changed(Group &g) {
    arrange_sheets(g);
    mark_pane();
    schedule_session();
    if (!trace) return;
    std::string list;
    for (size_t i = 0; i < g.tabs.size(); ++i)
        if (holds(g.beside, g.tabs[i].buf.get())) list += (list.empty() ? "" : ",") + std::to_string(i + 1);
    std::fprintf(stderr, "beside group=%d tabs=%s front=%d\n", g.index, list.empty() ? "none" : list.c_str(), g.active + 1);
}

// Shows another tab beside those the pane shows. The focus stays where it is.
Group *Window::show_beside(Group &g, int index) {
    const Tab *front = tab_of(g);
    if (!front || index < 0 || index >= static_cast<int>(g.tabs.size()) || index == g.active) return nullptr;
    Buffer *b = g.tabs[static_cast<size_t>(index)].buf.get();
    if (holds(g.beside, b)) return nullptr;
    if (g.sides.size() + 1 >= static_cast<size_t>(kMaxGroups)) {
        message("STC shows at most " + std::to_string(kMaxGroups) + " tabs side by side.");
        return nullptr;
    }
    if (g.beside.empty()) g.beside.push_back(front->buf.get());
    g.beside.push_back(b);
    for (Buffer *each : {front->buf.get(), b}) keep_tab(each);  // The next preview would take its place.
    // A hidden view of it would keep the place it had until now.
    release_views(g, b);
    for (Group *side : g.sides) release_views(*side, b);
    Group *side = nullptr;
    for (auto &each : side_groups)
        if (!each->home && !side) side = each.get();
    if (!side) {
        side = side_groups.emplace_back(std::make_unique<Group>()).get();
        side->win = this;
        side->index = kFirstSide + static_cast<int>(side_groups.size()) - 1;
        build_sheet(*side);
    }
    side->home = &g;
    side->want = b;
    g.sides.push_back(side);
    gtk_box_pack_start(GTK_BOX(g.area), side->row, true, true, 0);
    gtk_widget_show_all(side->row);
    show_tab_in(*side);
    beside_changed(g);
    return side;
}

// Its tab stays, with the place it was at.
void Window::leave_beside(Group &side) {
    Group &g = *side.home;
    if (hover_card) hide_hover();
    save_state(side);
    attach(side, nullptr);
    release_views(side, nullptr);
    gtk_container_remove(GTK_CONTAINER(g.area), side.row);
    std::erase(g.beside, side.want);
    std::erase(g.sides, &side);
    if (g.sides.empty()) g.beside.clear();
    side.home = nullptr;
    side.want = nullptr;
    side.aside = false;
}

void Window::show_alone(Group &g) {
    if (g.sides.empty()) return;
    while (!g.sides.empty()) leave_beside(*g.sides.back());
    beside_changed(g);
}

// After another tab came to the front: it is alone, unless it was among these.
void Window::settle_beside(Group &g) {
    if (g.sides.empty()) return;
    const Tab *front = tab_of(g);
    if (!front || !holds(g.beside, front->buf.get())) show_alone(g);
}

Group *Window::side_showing(Group &g, const Buffer *b) {
    for (Group *side : g.sides)
        if (side->want == b) return side;
    return nullptr;
}

// Makes a sheet beside the pane the pane's own, and the one it had takes its place.
void Window::bring_forward(Group &side) {
    Group &g = *side.home;
    Tab *front = tab_of(g);
    const int index = tab_index(g, side.want);
    if (!front || index < 0) return;
    copilot_hide();
    hide_signature();
    hide_detail();
    if (hover_card) hide_hover();
    save_state(g);
    save_state(side);
    const bool focused = gtk_widget_has_focus(g.view->edit.widget);
    std::swap(g.views, side.views);
    std::swap(g.view, side.view);
    std::swap(g.row, side.row);
    std::swap(g.stack, side.stack);
    std::swap(g.vbar, side.vbar);
    std::swap(g.vadj, side.vadj);
    std::swap(g.vbar_busy, side.vbar_busy);
    std::swap(g.scroll_marks, side.scroll_marks);
    std::swap(g.map, side.map);
    std::swap(g.shown, side.shown);
    std::swap(g.sheet, side.sheet);
    own_sheet(g);
    own_sheet(side);
    side.want = front->buf.get();
    g.active = index;
    Buffer *b = g.tabs[static_cast<size_t>(index)].buf.get();
    std::erase(g.recent, b);
    g.recent.insert(g.recent.begin(), b);
    gtk_widget_queue_draw(g.row);
    gtk_widget_queue_draw(side.row);
    if (focused) gtk_widget_grab_focus(g.view->edit.widget);
    scroll_to_tab(g);
    beside_changed(g);
    if (g.index == focus) {
        title();
        refresh();
    }
}

// Ctrl+click on a tab.
void Window::toggle_beside(Group &g, int index) {
    if (index < 0 || index >= static_cast<int>(g.tabs.size())) return;
    if (g.active < 0) return select(g, index);
    if (g.index != focus) focus_group(g.index);
    Buffer *b = g.tabs[static_cast<size_t>(index)].buf.get();
    if (holds(g.beside, b)) {
        if (index == g.active) bring_forward(*last_side(g));
        if (Group *side = side_showing(g, b)) leave_beside(*side);
        beside_changed(g);
    } else if (Group *side = show_beside(g, index)) {
        bring_forward(*side);
    }
    gtk_widget_grab_focus(g.view->edit.widget);
}

// The one that had the focus last.
Group *Window::last_side(Group &g) {
    for (const Buffer *b : g.recent)
        if (Group *side = side_showing(g, b)) return side;
    return g.sides.front();
}

// The next tab on that side that is not shown yet.
void Window::show_neighbour_beside(int step) {
    Group &g = current();
    for (int i = g.active + step; g.active >= 0 && i >= 0 && i < static_cast<int>(g.tabs.size()); i += step)
        if (!holds(g.beside, g.tabs[static_cast<size_t>(i)].buf.get())) return toggle_beside(g, i);
    message(step > 0 ? "There is no other tab to the right." : "There is no other tab to the left.");
}

// Shift+Enter in Go to File: the file comes beside those that were shown before
// the list opened. Its preview may have taken their place meanwhile.
void Window::open_beside(const fs::path &path, sptr_t line, sptr_t column, const std::vector<Buffer *> &shown) {
    Group &g = current();
    const BufferPtr known = text_of(path);
    if (shown.empty() || holds(shown, known.get())) return open_path(path, line, column);
    if (known && tab_index(g, known.get()) < 0) add_tab(g, known, g.active + 1);  // It is in another pane, and stays there too.
    open_path(path, line, column);
    if (closed || &current() != &g || !tab_of(g) || holds(shown, tab_of(g)->buf.get())) return;
    for (const Buffer *each : shown)
        if (const int at = tab_index(g, each); at >= 0) show_beside(g, at);
}

}  // namespace stc
