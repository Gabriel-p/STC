// The find bar's matches on the scrollbar, for the whole text at once, as in Sublime Text.
#include "app/window.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace stc {
namespace {
constexpr int kEdge = 1;  // The scrollbar's own margin on both sides of its handle.
constexpr sptr_t kNoPlace = std::numeric_limits<sptr_t>::max();

// The place in the text that a line of the screen starts at. In a wrapped line
// it is an estimate, as only the lines in view are laid out.
sptr_t place_of(const Editor &e, sptr_t row, sptr_t rows) {
    if (row >= rows) return e.send(SCI_GETLENGTH) + 1;
    const auto line = static_cast<uptr_t>(e.send(SCI_DOCLINEFROMVISIBLE, static_cast<uptr_t>(row)));
    const sptr_t start = e.send(SCI_POSITIONFROMLINE, line), below = row - e.send(SCI_VISIBLEFROMDOCLINE, line);
    if (below <= 0) return start;
    const sptr_t parts = std::max<sptr_t>(1, e.send(SCI_WRAPCOUNT, line));
    return start + (e.send(SCI_GETLINEENDPOSITION, line) - start) * std::min(below, parts) / parts;
}

// One look at the marks for each row of pixels: the time does not depend on how
// many matches there are, and the marks move with the text as it is edited.
void work_out(Group &g, int height, double lines) {
    const Editor &e = g.view->edit;
    Group::ScrollMarks &m = g.scroll_marks;
    m.found.clear();
    m.selected.clear();
    const sptr_t rows = e.send(SCI_VISIBLEFROMDOCLINE, static_cast<uptr_t>(e.send(SCI_GETLINECOUNT)));
    const auto next = [&](int indicator, sptr_t at) {
        if (e.send(SCI_INDICATORVALUEAT, static_cast<uptr_t>(indicator), at)) return at;
        const sptr_t end = e.send(SCI_INDICATOREND, static_cast<uptr_t>(indicator), at);
        return end > at && e.send(SCI_INDICATORVALUEAT, static_cast<uptr_t>(indicator), end) ? end : kNoPlace;
    };
    const bool gold = !g.shown->gold.empty();
    sptr_t found = 0, selected = gold ? 0 : kNoPlace, row = 0, from = 0;
    for (int y = 0; y < height && row < rows && (found != kNoPlace || selected != kNoPlace); ++y) {
        const auto below = std::min(rows, static_cast<sptr_t>(std::ceil((y + 1) * lines / height)));
        if (below <= row) continue;
        const sptr_t to = place_of(e, below, rows);
        if (found != kNoPlace && found <= from) found = next(find_indicator, from);
        if (selected != kNoPlace && selected <= from) selected = next(match_indicator, from);
        if (found < to) m.found.push_back(y);
        if (selected < to) m.selected.push_back(y);
        row = below;
        from = to;
    }
}

void paint(cairo_t *cr, const std::vector<int> &rows, const GdkRectangle &bar, sptr_t colour, double alpha) {
    if (rows.empty()) return;
    for (const int y : rows) cairo_rectangle(cr, bar.x + kEdge, bar.y + y, bar.width - 2 * kEdge, 1);
    cairo_set_source_rgba(cr, (colour & 255) / 255.0, (colour >> 8 & 255) / 255.0, (colour >> 16 & 255) / 255.0, alpha);
    cairo_fill(cr);
}
}  // namespace

void Window::build_scroll_marks(Group &group) {
    g_signal_connect_after(group.vbar, "draw", callback([](GtkWidget *bar, cairo_t *cr, Sheet *sheet) -> gboolean {
        Group *g = sheet->group;
        const Buffer *b = g->shown;
        if (!b || !b->highlighted || !g->win->find_showing()) return false;
        GdkRectangle area;
        gtk_range_get_range_rect(GTK_RANGE(bar), &area);
        const double lines = gtk_adjustment_get_upper(g->vadj);
        if (area.height < 1 || lines < 1) return false;
        Group::ScrollMarks &m = g->scroll_marks;
        if (m.serial != b->serial || m.version != g->win->marks_version || m.revision != b->revision || m.height != area.height || m.lines != lines) {
            m.serial = b->serial;
            m.version = g->win->marks_version;
            m.revision = b->revision;
            m.height = area.height;
            m.lines = lines;
            work_out(*g, area.height, lines);
        }
        const Editor &e = g->view->edit;
        const sptr_t teal = e.send(SCI_INDICGETFORE, find_indicator), gold = e.send(SCI_INDICGETFORE, match_indicator);
        // Fainter over the handle, so that this can still be seen.
        int top = 0, bottom = 0;
        gtk_range_get_slider_range(GTK_RANGE(bar), &top, &bottom);
        for (const bool handle : {false, true}) {
            cairo_save(cr);
            if (handle) {
                cairo_rectangle(cr, area.x, top, area.width, bottom - top);
            } else {
                cairo_rectangle(cr, area.x, area.y, area.width, std::max(0, top - area.y));
                cairo_rectangle(cr, area.x, bottom, area.width, std::max(0, area.y + area.height - bottom));
            }
            cairo_clip(cr);
            paint(cr, m.found, area, teal, handle ? 0.5 : 1);
            paint(cr, m.selected, area, gold, handle ? 0.85 : 1);
            cairo_restore(cr);
        }
        return false;
    }), group.sheet.get());
}

void Window::marks_changed() {
    ++marks_version;
    for (Group *g : every_group())
        if (g->vbar) gtk_widget_queue_draw(g->vbar);
}

}  // namespace stc
