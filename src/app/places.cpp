// Going back to where the caret was before, and forward again.
#include "app/window.hpp"

#include <algorithm>
#include <cstdio>
#include <utility>

namespace stc {
namespace {
constexpr size_t kPlaces = 100;
constexpr gint64 kRestUs = 250000;  // Where the caret passed by is not a place.
}  // namespace

// Called when the caret may have moved. Going to a line that is not next to
// the last one is a jump, unless typing or undoing did it.
void Window::note_place() {
    if (palette && gtk_widget_get_visible(palette)) return;  // It previews places.
    if (find_entry && gtk_widget_has_focus(find_entry)) return;  // So does typing there.
    Group &g = current();
    Buffer *b = g.shown;
    if (!b || !b->ready || b->repl) return;
    Editor &e = g.view->edit;
    CaretPlace now{b->serial, b->path, e.send(SCI_GETCURRENTPOS), 0, b->revision, g_get_monotonic_time()};
    now.line = e.line_of(now.pos);
    const bool same = now.serial == place.serial;
    const sptr_t moved = now.line - place.line;
    if (!same || (now.revision == place.revision && (moved > 1 || moved < -1))) {
        if (place.serial && now.since - place.since > kRestUs) {
            places_back.push_back(place);
            if (places_back.size() > kPlaces) places_back.erase(places_back.begin());
            places_forward.clear();
        }
        place = now;
        return;
    }
    // Small steps leave the time it came here alone only while it stays on the line.
    if (!moved) now.since = place.since;
    place = now;
}

// Text before a place came or went. Called for every edit, so it stays short.
void Window::shift_places(const Buffer *b, const SCNotification *n) {
    const bool insert = n->modificationType & SC_MOD_INSERTTEXT;
    for (auto *list : {&places_back, &places_forward})
        for (CaretPlace &p : *list) {
            if (p.serial != b->serial || p.pos <= n->position) continue;
            p.pos = insert ? p.pos + n->length : std::max<sptr_t>(n->position, p.pos - n->length);
        }
}

void Window::jump(bool back) {
    std::vector<CaretPlace> &from = back ? places_back : places_forward, &to = back ? places_forward : places_back;
    note_place();
    while (!from.empty()) {
        const CaretPlace p = from.back();
        from.pop_back();
        BufferPtr b;
        for (auto &other : buffers)
            if (other->serial == p.serial) b = other;
        if (!b && !p.path.empty()) b = find_buffer(p.path);  // Closed, and maybe opened again.
        std::error_code ec;
        if (!b && (p.path.empty() || !fs::exists(p.path, ec))) continue;
        if (b && b->serial == place.serial && b->ready) {
            const sptr_t line = current().view->edit.line_of(std::min(p.pos, current().view->edit.send(SCI_GETLENGTH)));
            if (line == place.line) continue;  // Text between them went.
        }
        if (place.serial) to.push_back(place);
        // Whatever moves the caret there is not a jump of its own.
        auto arrive = [this, pos = p.pos] {
            Group &g = current();
            if (!g.shown || !g.shown->ready) return;
            Editor &e = g.view->edit;
            const sptr_t at = std::min(pos, e.send(SCI_GETLENGTH)), line = e.line_of(at);
            const sptr_t top = e.send(SCI_GETFIRSTVISIBLELINE), row = e.send(SCI_VISIBLEFROMDOCLINE, line);
            e.select(at, at);
            if (row < top || row >= top + e.send(SCI_LINESONSCREEN)) e.send(SCI_VERTICALCENTRECARET);
            e.send(SCI_SCROLLCARET);
            e.send(SCI_CHOOSECARETX);
            place = {g.shown->serial, g.shown->path, at, line, g.shown->revision, g_get_monotonic_time()};
            if (trace) std::fprintf(stderr, "jumped to %s:%ld\n", g.shown->name().c_str(), long(line + 1));
        };
        if (!b || b.get() != current().shown) {
            bool shown = false;
            for (Group *g : shown_groups(&current()))
                for (size_t i = 0; i < g->tabs.size() && !shown; ++i)
                    if (b && g->tabs[i].buf == b) {
                        select(*g, static_cast<int>(i));
                        shown = true;
                    }
            if (!shown) {
                open_path(p.path);
                b = find_buffer(p.path);
            }
        }
        if (b && !b->ready) b->when_ready.push_back(arrive);
        else arrive();
        return;
    }
    message(back ? "There is no earlier place to go to." : "There is no later place to go to.");
}

}  // namespace stc
