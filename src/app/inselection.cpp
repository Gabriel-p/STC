// The "Selection" button of the find bar (Alt+L): looks for and replaces only in
// the text that was selected. That text is light behind its letters while it is so,
// and its places are kept in its Buffer, as they move with what is typed or replaced.
#include "app/window.hpp"

#include <algorithm>
#include <cstdio>

namespace stc {
namespace {
constexpr size_t kMostParts = 5000;  // Each edit moves all of them.

void draw(Editor &e, const Editor::Spans &parts) {
    e.send(SCI_SETINDICATORCURRENT, scope_indicator);
    e.send(SCI_INDICATORCLEARRANGE, 0, e.send(SCI_GETLENGTH));
    for (const auto &[from, to] : parts)
        if (to > from) e.send(SCI_INDICATORFILLRANGE, static_cast<uptr_t>(from), to - from);
}
}  // namespace

// What is selected, unless that is only the match the find bar went to. It is
// remembered when its field gets the focus, as typing there moves the selection.
Editor::Spans Window::chosen_text(Group &g) const {
    const Buffer *b = g.shown;
    if (!b) return {};
    Editor::Spans parts = g.view->edit.spans();
    std::erase_if(parts, [](const Editor::Span &s) { return s.first == s.second; });
    if (parts.size() == 1 && b->found.revision == b->revision && parts[0] == Editor::Span{b->found.from, b->found.to}) return {};
    std::sort(parts.begin(), parts.end());
    Editor::Spans joined;
    for (const auto &part : parts) {
        if (!joined.empty() && part.first <= joined.back().second) joined.back().second = std::max(joined.back().second, part.second);
        else joined.push_back(part);
    }
    return joined;
}

void Window::offer_scope() {
    Group &g = current();
    if (Editor::Spans parts = chosen_text(g); !parts.empty()) offered = {g.shown->serial, g.shown->revision, std::move(parts)};
}

void Window::set_scope(Group &g, Editor::Spans parts) {
    Buffer *b = g.shown;
    b->scope = std::move(parts);
    b->scope_id = b->scope.empty() ? 0 : ++scopes;
    b->scope_moved = false;
    draw(g.view->edit, b->scope);
    sync_scope();
    trace_scope(*b);
}

void Window::trace_scope(const Buffer &b) const {
    if (!trace) return;
    std::string list;
    for (const auto &[from, to] : b.scope) list += " " + std::to_string(from) + "-" + std::to_string(to);
    std::fprintf(stderr, "in selection%s\n", list.empty() ? " off" : list.c_str());
}

// The button is that of the text on the screen.
void Window::sync_scope() {
    if (!scope_toggle) return;
    const Buffer *b = current().shown;
    const gboolean on = b && b->scope_id;
    if (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(scope_toggle)) == on) return;
    g_signal_handlers_block_matched(scope_toggle, G_SIGNAL_MATCH_DATA, 0, 0, nullptr, nullptr, this);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(scope_toggle), on);
    g_signal_handlers_unblock_matched(scope_toggle, G_SIGNAL_MATCH_DATA, 0, 0, nullptr, nullptr, this);
}

void Window::toggle_scope() {
    if (!find_bar || !gtk_widget_get_visible(find_bar)) show_find(false);
    Group &g = current();
    Buffer *b = g.shown;
    if (!b) return sync_scope();
    if (b->scope_id) {
        set_scope(g, {});
    } else {
        Editor::Spans parts = chosen_text(g);
        if (parts.empty() && offered.serial == b->serial && offered.revision == b->revision) parts = offered.parts;
        if (parts.empty() || parts.size() > kMostParts) {
            sync_scope();
            return message(parts.empty() ? "Select some text first, and Selection looks only there."
                                         : "Selection takes up to " + grouped(kMostParts) + " pieces of text.");
        }
        find_origin = parts.front().first;
        set_scope(g, std::move(parts));
    }
    find_incremental();
}

void Window::clear_scopes() {
    offered = {};
    for (auto &b : buffers) {
        if (!std::exchange(b->scope_id, 0)) continue;
        b->scope.clear();
        if (b->ready && b->doc) with_doc(b.get(), [](Editor &e) { draw(e, {}); });
    }
    sync_scope();
}

// Text at the edge of a part belongs to it if a replacement put it there, or Undo.
// What is typed there does not.
void Window::shift_scope(Buffer *b, const SCNotification *n) {
    if (b->scope.empty()) return;
    const bool within = replacing_here || (n->modificationType & (SC_PERFORMED_UNDO | SC_PERFORMED_REDO));
    const sptr_t at = n->position, length = n->length;
    if (n->modificationType & SC_MOD_DELETETEXT) {
        const auto moved = [&](sptr_t p) { return p <= at ? p : std::max(at, p - length); };
        for (auto &[from, to] : b->scope) from = moved(from), to = moved(to);
        b->scope_moved = true;
        return;
    }
    sptr_t end = 0;
    for (auto &[from, to] : b->scope) {
        const bool empty = from == to;
        if (within ? from > at : from >= at) from += length;
        if (to > at || (to == at && (within || empty))) to += length;
        from = std::max(from, end);  // Two parts met there: it went to the first.
        end = to = std::max(to, from);
    }
    b->scope_moved = true;
}

// Scintilla moves the marks too, but knows nothing of the edges.
void Window::redraw_scope(Group &g) {
    if (!g.shown || !std::exchange(g.shown->scope_moved, false) || !g.shown->scope_id) return;
    draw(g.view->edit, g.shown->scope);
    trace_scope(*g.shown);
}

}  // namespace stc
