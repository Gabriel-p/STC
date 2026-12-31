// The minimap: an overview of each group's document beside its text, with a
// shade over the lines the editor shows. Clicking or dragging in it scrolls
// the editor, and the wheel scrolls the editor too.
//
// It draws no text. Each run of characters that share a style becomes a
// small bar in that style's colour, read from the editor's own style bytes,
// over the selection and under the marks of the selected word, find highlights
// and diagnostics. Drawing the whole overview takes about a millisecond and
// needs no second Scintilla view, font or layout. The result is kept as a picture:
// while the editor scrolls, it only moves. A new document is attached
// after the frame that shows the editor's text, and large files get none.
#include "app/window.hpp"
#include "theme.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <tuple>

namespace stc {

namespace {
constexpr int kWidth = 110;         // Pixels, like Sublime's default.
constexpr int kLine = 3;            // Pixels per document line.
constexpr double kInk = 2;          // Height of a line's bars; the rest is the gap between lines.
constexpr double kColumn = 1.25;    // Pixels per column.
constexpr double kLeft = 4;         // Pixels before the first column.
constexpr double kStrength = 0.5;   // Of the text's colours, kept low so that marks stand out.
constexpr sptr_t kLineBytes = 400;  // Bytes read per line; columns past the width are not drawn.
constexpr sptr_t kStyledAtOnce = 32 << 10;  // Bytes, between looks at the clock.
constexpr int kNarrow = 420;        // Groups narrower than this show no overview.

struct Span {
    sptr_t total = 1, rows = 1, first = 0, lines = 1;
    sptr_t page = 1;  // Lines the editor has room for: `lines` shrinks as it scrolls past the end.

    // The overview scrolls in proportion and reaches its end when the editor
    // shows the last line. Scrolling past that moves only the shade.
    bool scrolls() const { return total > rows && rows > page; }
    double place(double line) const {  // Rows from the top of the overview to the shade.
        if (!scrolls() || line > double(total - page)) return std::max(0.0, line - double(std::max<sptr_t>(0, total - rows)));
        return line * double(rows - page) / double(total - page);
    }
    double line_at(double place) const {  // The other way around.
        if (!scrolls() || place > double(rows - page)) return place + double(std::max<sptr_t>(0, total - rows));
        return place * double(total - page) / double(rows - page);
    }
};

// Document lines of the overview and of the editor's visible part.
Span measure(Group &g) {
    Editor &main = g.view->edit;
    Span s;
    s.total = std::max<sptr_t>(1, main.send(SCI_GETLINECOUNT));
    s.rows = std::max<sptr_t>(1, gtk_widget_get_allocated_height(g.map->area) / kLine);
    const sptr_t top = main.send(SCI_GETFIRSTVISIBLELINE);
    s.first = main.send(SCI_DOCLINEFROMVISIBLE, top);
    const sptr_t last = main.send(SCI_DOCLINEFROMVISIBLE, top + main.send(SCI_LINESONSCREEN));
    s.lines = std::max<sptr_t>(1, std::min(last, s.total) - s.first);
    // With wrapped lines, as many as a screen has on average.
    const sptr_t shown = main.send(SCI_VISIBLEFROMDOCLINE, s.total);
    const double share = double(s.total) / double(std::max(s.total, shown));
    s.page = std::clamp<sptr_t>(sptr_t(std::lround(double(main.send(SCI_LINESONSCREEN)) * share)), 1, s.total);
    return s;
}

// Shows document line `line` at the top of the editor.
void scroll_main(Group &g, double line) {
    Editor &main = g.view->edit;
    const sptr_t lines = main.send(SCI_GETLINECOUNT);
    const sptr_t target = std::clamp<sptr_t>(static_cast<sptr_t>(std::lround(line)), 0, std::max<sptr_t>(0, lines - 1));
    g.view->moved = true;
    main.send(SCI_SETFIRSTVISIBLELINE, main.send(SCI_VISIBLEFROMDOCLINE, target));
}

void source(cairo_t *cr, uint32_t bgr, double alpha) {
    cairo_set_source_rgba(cr, (bgr & 0xff) / 255.0, ((bgr >> 8) & 0xff) / 255.0, ((bgr >> 16) & 0xff) / 255.0, alpha);
}

void paint_with(cairo_t *cr, unsigned rgb) {
    cairo_set_source_rgb(cr, ((rgb >> 16) & 0xff) / 255.0, ((rgb >> 8) & 0xff) / 255.0, (rgb & 0xff) / 255.0);
}

bool live(Group &g) {
    const Minimap &m = *g.map;
    return m.buf && m.buf == g.shown && g.view->edit.send(SCI_GETDOCPOINTER) == m.buf->doc;
}

// The editor styles only the lines it shows. Lines below them that the
// overview shows are styled here. SCI_COLOURISE would also redraw the whole
// editor; asking for the last child of a line with a fold level no line can
// be under styles just through two lines after it, with no redraw. Scintilla
// 5.7's Document::GetLastChild is the reference for this.
// It stops after a few milliseconds; false says that there is more to style.
bool style_through(Editor &main, sptr_t line) {
    const sptr_t need = main.send(SCI_POSITIONFROMLINE, line + 1);
    if (need < 0 || main.send(SCI_GETENDSTYLED) >= need) return true;
    if (main.send(SCI_GETLEXER) == 0) return true;  // SCLEX_CONTAINER: no lexer to run, as for plain text.
    const gint64 until = g_get_monotonic_time() + 8000;
    for (sptr_t done = main.send(SCI_GETENDSTYLED); done < need;) {
        if (g_get_monotonic_time() > until) return false;
        const sptr_t next = std::min(line, main.line_of(done + kStyledAtOnce));
        main.send(SCI_GETLASTCHILD, std::max<sptr_t>(0, next - 1), SC_FOLDLEVELNUMBERMASK);
        const sptr_t now = main.send(SCI_GETENDSTYLED);
        if (now <= done) break;  // The lexer went as far as it does.
        done = now;
    }
    return true;
}

// The lines with selected text, or -1 for none.
std::pair<sptr_t, sptr_t> selected_lines(Editor &main) {
    sptr_t lo = -1, hi = -1;
    for (sptr_t i = 0, n = main.send(SCI_GETSELECTIONS); i < n; ++i) {
        const sptr_t a = main.send(SCI_GETSELECTIONNSTART, i), b = main.send(SCI_GETSELECTIONNEND, i);
        if (a == b) continue;
        const sptr_t la = main.send(SCI_LINEFROMPOSITION, a), lb = main.send(SCI_LINEFROMPOSITION, b);
        lo = lo < 0 ? la : std::min(lo, la);
        hi = std::max(hi, lb);
    }
    return {lo, hi};
}

// Draws the lines from `first` up to `last`, without it, on a picture that starts with line `top`.
void draw_lines(Group *g, cairo_t *cr, int width, sptr_t top, sptr_t first, sptr_t last) {
    Minimap &m = *g->map;
    Editor &main = g->view->edit;
    const theme::Page &page = page_for(g->view->paper);
    cairo_rectangle(cr, 0, double((first - top) * kLine), width, double((last - first) * kLine));
    cairo_clip(cr);
    paint_with(cr, page.back);
    cairo_paint(cr);
    const sptr_t total = main.send(SCI_GETLINECOUNT);
    last = std::min(last, total);
    if (last <= first) return;
    const int tab = std::max<int>(1, int(main.send(SCI_GETTABWIDTH)));
    const double columns = (width - kLeft) / kColumn;
    const sptr_t span_begin = main.send(SCI_POSITIONFROMLINE, first);
    const sptr_t span_end = last < total ? main.send(SCI_POSITIONFROMLINE, last) : main.send(SCI_GETLENGTH);
    // The column of a position, or `columns` for one that is right of the overview:
    // each is counted from the start of its line, and there may be thousands.
    const sptr_t farthest = 4 * (sptr_t(std::ceil(std::max(columns, 0.0))) + 1);  // In UTF-8.
    auto column_at = [&](sptr_t pos, sptr_t line) {
        if (pos - main.send(SCI_POSITIONFROMLINE, line) > farthest) return columns;
        return double(main.send(SCI_GETCOLUMN, pos));
    };
    // Adds one rectangle per overview line for the text from `a` to `b`,
    // clipped to the lines being drawn. A range running past a line's end
    // covers its line end too.
    auto span = [&](sptr_t a, sptr_t b, double y_off, double h, double min_w) {
        const sptr_t la = main.send(SCI_LINEFROMPOSITION, a), lb = main.send(SCI_LINEFROMPOSITION, b);
        for (sptr_t line = std::max(first, la); line <= std::min(last - 1, lb); ++line) {
            const double x0 = line == la ? column_at(a, line) : 0;
            double x1 = line == lb ? column_at(b, line)
                                   : column_at(main.send(SCI_GETLINEENDPOSITION, line), line) + 1;
            x1 = std::min(x1, columns);
            if (x1 <= x0 && !(line == la && line == lb && min_w > 0)) continue;
            const double w = std::max((x1 - x0) * kColumn, min_w);
            cairo_rectangle(cr, kLeft + x0 * kColumn, double((line - top) * kLine) + y_off, w, h);
        }
    };
    // Calls `fn` for each run of `indicator` among the lines being drawn.
    auto runs_of = [&](int indicator, auto &&fn) {
        sptr_t p = span_begin;
        while (p < span_end) {
            const sptr_t e = main.send(SCI_INDICATOREND, indicator, p);
            if (main.send(SCI_INDICATORVALUEAT, indicator, p)) fn(p, e > p ? std::min(e, span_end) : span_end);
            if (e <= p) break;
            p = e;
        }
    };
    // Selections first, under the text, as solid blocks like the editor's.
    const sptr_t selections = main.send(SCI_GETSELECTIONS);
    for (sptr_t i = 0; i < selections; ++i) {
        const sptr_t a = main.send(SCI_GETSELECTIONNSTART, i), b = main.send(SCI_GETSELECTIONNEND, i);
        if (a < b && b > span_begin && a < span_end) span(a, b, 0, kLine, 0);
    }
    paint_with(cr, page.overview_selected);
    cairo_fill(cr);
    for (auto &runs : m.marks) runs.clear();
    for (sptr_t line = first; line < last; ++line) {
        const sptr_t begin = main.send(SCI_POSITIONFROMLINE, line);
        const sptr_t end = std::min(main.send(SCI_GETLINEENDPOSITION, line), begin + kLineBytes);
        if (end <= begin) continue;
        m.styled.resize(size_t(2 * (end - begin) + 2));
        Sci_TextRangeFull range{{begin, end}, m.styled.data()};
        main.send(SCI_GETSTYLEDTEXTFULL, 0, reinterpret_cast<sptr_t>(&range));
        const float y = float((line - top) * kLine);
        int column = 0, run = -1;
        unsigned char run_style = 0;
        auto close = [&] {
            if (run >= 0) m.marks[run_style].push_back({float(run), y, float(column - run)});
            run = -1;
        };
        for (sptr_t i = 0; i < end - begin; ++i) {
            const auto ch = static_cast<unsigned char>(m.styled[size_t(2 * i)]);
            const auto st = static_cast<unsigned char>(m.styled[size_t(2 * i + 1)]);
            if ((ch & 0xc0) == 0x80) continue;  // A UTF-8 continuation byte adds no column.
            if (column >= columns) break;
            if (ch == '\t') {
                close();
                column = (column / tab + 1) * tab;
                continue;
            }
            if (ch == ' ' || ch == '\r') {
                close();
                ++column;
                continue;
            }
            if (run >= 0 && st != run_style) close();
            if (run < 0) {
                run = column;
                run_style = st;
            }
            ++column;
        }
        close();
    }
    for (int style = 0; style < 256; ++style) {
        const auto &runs = m.marks[size_t(style)];
        if (runs.empty()) continue;
        source(cr, m.ink[size_t(style)], kStrength);
        for (const auto &r : runs) cairo_rectangle(cr, kLeft + r[0] * kColumn, r[1], r[2] * kColumn, kInk);
        cairo_fill(cr);
    }
    // Find Results have no styles: file names and matches are indicators.
    if (g->shown->results) {
        paint_with(cr, page.back);
        runs_of(heading_indicator, [&](sptr_t a, sptr_t b) { span(a, b, 0, kInk, 0); });
        cairo_fill(cr);
        runs_of(heading_indicator, [&](sptr_t a, sptr_t b) { span(a, b, 0, kInk, 0); });
        source(cr, uint32_t(main.send(SCI_INDICGETFORE, heading_indicator)), 0.8);
        cairo_fill(cr);
        runs_of(result_indicator, [&](sptr_t a, sptr_t b) { span(a, b, 0, kInk, 2); });
        source(cr, m.match, 0.9);
        cairo_fill(cr);
    }
    // The selected word wherever it appears, as solid blocks.
    runs_of(word_indicator, [&](sptr_t a, sptr_t b) { span(a, b, 0, kLine, 3); });
    paint_with(cr, page.overview_words);
    cairo_fill(cr);
    // Find highlights over the text, at least 2 pixels wide so single
    // characters show. Diagnostics underline their text in the gap below the
    // line and mark the line at the left edge, errors drawn last.
    runs_of(find_indicator, [&](sptr_t a, sptr_t b) { span(a, b, 0, kInk, 2); });
    source(cr, uint32_t(main.send(SCI_INDICGETFORE, find_indicator)), 0.9);
    cairo_fill(cr);
    const std::pair<int, uint32_t> diagnostics[] = {{info_indicator, m.info}, {warning_indicator, m.warning}, {error_indicator, m.error}};
    for (const auto &[indicator, colour] : diagnostics) {
        runs_of(indicator, [&](sptr_t a, sptr_t b) {
            span(a, b, kInk, kLine - kInk, 3);
            const sptr_t la = std::max(first, main.send(SCI_LINEFROMPOSITION, a));
            const sptr_t lb = std::min(last - 1, main.send(SCI_LINEFROMPOSITION, b));
            for (sptr_t line = la; line <= lb; ++line) cairo_rectangle(cr, 0, double((line - top) * kLine), 3, kLine);
        });
        source(cr, colour, 1);
        cairo_fill(cr);
    }
}

// Brings the picture up to date: moves it, and draws what is new or has changed.
// Returns the lines drawn.
std::pair<sptr_t, sptr_t> draw_picture(GtkWidget *w, Group *g) {
    Minimap &m = *g->map;
    Editor &main = g->view->edit;
    const theme::Page &page = page_for(g->view->paper);
    const Minimap::Drawn now{gtk_widget_get_allocated_width(w), gtk_widget_get_allocated_height(w), gtk_widget_get_scale_factor(w),
                             std::max<int>(1, int(main.send(SCI_GETTABWIDTH))), page.back, page.overview_selected, page.overview_words, g->shown->results};
    const sptr_t top = std::max<sptr_t>(0, m.top);
    if (!m.picture || now != m.drawn) {
        if (!m.picture || now.width != m.drawn.width || now.height != m.drawn.height || now.scale != m.drawn.scale) {
            m.picture.reset(cairo_image_surface_create(CAIRO_FORMAT_RGB24, now.width * now.scale, now.height * now.scale));
            cairo_surface_set_device_scale(m.picture.get(), now.scale, now.scale);
        }
        m.drawn = now;
        m.stale(0, Minimap::kAllLines);
    }
    const sptr_t whole = now.height / kLine, rows = (now.height + kLine - 1) / kLine;  // The last row may be cut.
    const auto selected = selected_lines(main);
    if (selected != std::pair(m.drawn_first, m.drawn_last)) {
        if (m.drawn_first >= 0) m.stale(m.drawn_first, m.drawn_last + 1);
        if (selected.first >= 0) m.stale(selected.first, selected.second + 1);
        std::tie(m.drawn_first, m.drawn_last) = selected;
    }
    if (const sptr_t by = top - m.drawn_top; by != 0) {
        if (std::abs(by) < whole) {
            cairo_surface_flush(m.picture.get());
            unsigned char *data = cairo_image_surface_get_data(m.picture.get());
            const auto stride = static_cast<size_t>(cairo_image_surface_get_stride(m.picture.get()));
            const size_t all = static_cast<size_t>(now.height * now.scale) * stride, gone = static_cast<size_t>(std::abs(by) * kLine * now.scale) * stride;
            if (by > 0) std::memmove(data, data + gone, all - gone);
            else std::memmove(data + gone, data, all - gone);
            cairo_surface_mark_dirty(m.picture.get());
            if (by > 0) m.stale(m.drawn_top + whole, top + rows);
            else m.stale(top, m.drawn_top);
        } else {
            m.stale(0, Minimap::kAllLines);
        }
        m.drawn_top = top;
    }
    const sptr_t first = std::max(top, m.stale_first), last = std::min(top + rows, m.stale_end);
    m.stale_first = m.stale_end = 0;
    if (last <= first) return {top, top};
    cairo_t *cr = cairo_create(m.picture.get());
    draw_lines(g, cr, now.width, top, first, last);
    cairo_destroy(cr);
    return {first, last};
}

#ifdef __SANITIZE_ADDRESS__
// The picture must be what drawing all of it again gives.
void check_picture(Group *g) {
    Minimap &m = *g->map;
    const int wide = cairo_image_surface_get_width(m.picture.get()), high = cairo_image_surface_get_height(m.picture.get());
    cairo_surface_t *fresh = cairo_image_surface_create(CAIRO_FORMAT_RGB24, wide, high);
    cairo_surface_set_device_scale(fresh, m.drawn.scale, m.drawn.scale);
    cairo_t *cr = cairo_create(fresh);
    draw_lines(g, cr, m.drawn.width, m.drawn_top, m.drawn_top, m.drawn_top + (m.drawn.height + kLine - 1) / kLine);
    cairo_destroy(cr);
    cairo_surface_flush(fresh);
    cairo_surface_flush(m.picture.get());
    int differ = 0, from = -1, to = -1;
    for (int y = 0; y < high; ++y) {
        const auto row = [&](cairo_surface_t *s) { return cairo_image_surface_get_data(s) + y * cairo_image_surface_get_stride(s); };
        const unsigned char *a = row(fresh), *b = row(m.picture.get());
        bool same = true;
        for (int x = 0; x < 4 * wide; ++x) same &= x % 4 == 3 || std::abs(a[x] - b[x]) <= 1;
        if (same) continue;
        if (!differ++) from = y;
        to = y;
    }
    cairo_surface_destroy(fresh);
    // For all runs of a test together.
    if (const char *path = g_getenv("STC_PICTURES"))
        if (FILE *log = std::fopen(path, "a")) {
            std::fprintf(log, differ ? "differs in %d rows, %d-%d of %d: %s\n" : "right\n", differ, from, to, high, g->shown->name().c_str());
            std::fclose(log);
        }
}
#endif

gboolean draw(GtkWidget *w, cairo_t *cr, Sheet *sheet) {
    Group *g = sheet->group;
    Minimap &m = *g->map;
    Editor &main = g->view->edit;
    const theme::Page &page = page_for(g->view->paper);
    if (!live(*g)) {
        m.stale(0, Minimap::kAllLines);
        paint_with(cr, page.back);
        cairo_paint(cr);
        return true;
    }
    if (!m.inked) {
        for (int style = 0; style < 256; ++style) m.ink[style] = uint32_t(main.send(SCI_STYLEGETFORE, style));
        m.match = uint32_t(main.send(SCI_INDICGETFORE, match_indicator));
        m.info = uint32_t(main.send(SCI_INDICGETFORE, info_indicator));
        m.warning = uint32_t(main.send(SCI_INDICGETFORE, warning_indicator));
        m.error = uint32_t(main.send(SCI_INDICGETFORE, error_indicator));
        m.inked = true;
        m.stale(0, Minimap::kAllLines);
    }
    // Styled as far as GTK asks for: an edit redraws just the rows it touched.
    double clip_x0 = 0, clip_y0 = 0, clip_x1 = 0, clip_y1 = 0;
    cairo_clip_extents(cr, &clip_x0, &clip_y0, &clip_x1, &clip_y1);
    const sptr_t top = std::max<sptr_t>(0, m.top);
    const sptr_t first = top + std::max<sptr_t>(0, sptr_t(std::floor(clip_y0 / kLine)));
    const sptr_t end = top + std::min<sptr_t>(gtk_widget_get_allocated_height(w) / kLine, sptr_t(std::ceil(clip_y1 / kLine))) + 1;
    bool again = false;
    if (const sptr_t last = std::min(main.send(SCI_GETLINECOUNT), end); last > first) {
        m.styling = true;  // Lines styled here are drawn at once.
        again = !style_through(main, last - 1);
        m.styling = false;
    }
    const auto [from, to] = draw_picture(w, g);
    // The other colours come in the next frames, and so do changes outside of the rows of this one.
    if (again || (to > from && (from < first || to > end))) gtk_widget_queue_draw(w);
#ifdef __SANITIZE_ADDRESS__
    check_picture(g);
#endif
    cairo_save(cr);
    cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
    cairo_set_source_surface(cr, m.picture.get(), 0, 0);
    cairo_paint(cr);
    cairo_restore(cr);
    if (m.shade_h > 0) {
        const double tone = page.light() ? 0 : 1;
        cairo_set_source_rgba(cr, tone, tone, tone, m.hover || m.dragging ? 0.10 : 0.055);
        cairo_rectangle(cr, 0, m.shade_y, gtk_widget_get_allocated_width(w), m.shade_h);
        cairo_fill(cr);
    }
    return true;
}
}  // namespace

// The overview is a drawing area that also takes the pointer, so the
// editor never loses focus to it.
void Window::build_minimap(Group &g) {
    g.map = std::make_unique<Minimap>();
    Minimap &m = *g.map;
    m.frame = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_set_name(m.frame, "minimap");
    gtk_widget_set_size_request(m.frame, kWidth, -1);
    m.area = gtk_drawing_area_new();
    gtk_widget_add_events(m.area, GDK_BUTTON_PRESS_MASK | GDK_BUTTON_RELEASE_MASK | GDK_POINTER_MOTION_MASK |
                                      GDK_SCROLL_MASK | GDK_SMOOTH_SCROLL_MASK | GDK_ENTER_NOTIFY_MASK |
                                      GDK_LEAVE_NOTIFY_MASK);
    gtk_box_pack_start(GTK_BOX(m.frame), m.area, true, true, 0);
    Sheet *sheet = g.sheet.get();
    g_signal_connect(m.area, "draw", G_CALLBACK(draw), sheet);
    g_signal_connect(m.area, "size-allocate", callback([](GtkWidget *, GdkRectangle *, Sheet *sheet) {
        Group *gr = sheet->group;
        gr->win->minimap_sync(*gr);
    }), sheet);
    g_signal_connect(m.area, "button-press-event", callback([](GtkWidget *, GdkEventButton *ev, Sheet *sheet) -> gboolean {
        Group *gr = sheet->group;
        if (ev->button != 1 || ev->type != GDK_BUTTON_PRESS) return true;
        Window *w = gr->win;
        Minimap &mm = *gr->map;
        if (!live(*gr)) return true;
        if (gr->index != w->focus) w->focus_group(gr->index);
        gr = sheet->group;
        // Outside the shade, the clicked line moves to the middle first.
        if (ev->y < mm.shade_y || ev->y > mm.shade_y + mm.shade_h) w->minimap_scroll_to(*gr, ev->y);
        const Span s = measure(*gr);
        mm.dragging = true;
        mm.drag_y = ev->y;
        mm.drag_place = s.place(double(s.first));
        gtk_widget_queue_draw(mm.area);
        return true;
    }), sheet);
    g_signal_connect(m.area, "button-release-event", callback([](GtkWidget *, GdkEventButton *, Sheet *sheet) -> gboolean {
        Group *gr = sheet->group;
        gr->map->dragging = false;
        gtk_widget_queue_draw(gr->map->area);
        return true;
    }), sheet);
    g_signal_connect(m.area, "motion-notify-event", callback([](GtkWidget *, GdkEventMotion *ev, Sheet *sheet) -> gboolean {
        Group *gr = sheet->group;
        Minimap &mm = *gr->map;
        if (!mm.dragging || !live(*gr)) return true;
        // The shade stays under the pointer.
        scroll_main(*gr, measure(*gr).line_at(mm.drag_place + (ev->y - mm.drag_y) / kLine));
        return true;
    }), sheet);
    g_signal_connect(m.area, "scroll-event", callback([](GtkWidget *, GdkEventScroll *ev, Sheet *sheet) -> gboolean {
        Group *gr = sheet->group;
        Minimap &mm = *gr->map;
        Editor &main = gr->view->edit;
        double dx = 0, dy = 0;
        if (ev->direction == GDK_SCROLL_UP) dy = -1;
        else if (ev->direction == GDK_SCROLL_DOWN) dy = 1;
        else if (!gdk_event_get_scroll_deltas(reinterpret_cast<GdkEvent *>(ev), &dx, &dy)) return true;
        mm.wheel += dy * 3;
        const auto lines = static_cast<sptr_t>(mm.wheel);
        if (lines) {
            mm.wheel -= double(lines);
            gr->view->moved = true;
            main.send(SCI_LINESCROLL, 0, lines);
        }
        return true;
    }), sheet);
    for (const char *signal : {"enter-notify-event", "leave-notify-event"})
        g_signal_connect(m.area, signal, callback([](GtkWidget *, GdkEventCrossing *ev, Sheet *sheet) -> gboolean {
        Group *gr = sheet->group;
            gr->map->hover = ev->type == GDK_ENTER_NOTIFY;
            gtk_widget_queue_draw(gr->map->area);
            return false;
        }), sheet);
    gtk_widget_set_no_show_all(m.frame, !minimap_on(g));
    // Narrow groups, such as a 2x2 grid in a small window, give the text all their width.
    g_signal_connect(g.row, "size-allocate", callback([](GtkWidget *, GdkRectangle *a, Sheet *sheet) {
        Group *gr = sheet->group;
        Minimap &mm = *gr->map;
        if ((a->width < kNarrow) == mm.narrow || mm.narrow_idle) return;
        mm.narrow_idle = g_idle_add([](gpointer data) -> gboolean {
            Group *grp = static_cast<Sheet *>(data)->group;
            Minimap &map = *grp->map;
            map.narrow_idle = 0;
            if (grp->win->closed) return G_SOURCE_REMOVE;
            map.narrow = gtk_widget_get_allocated_width(grp->row) < kNarrow;
            grp->win->show_minimaps();
            return G_SOURCE_REMOVE;
        }, sheet);
    }), sheet);
}

bool Window::minimap_on(const Group &g) const {
    const Buffer *b = g.shown;
    if (!b && g.active >= 0 && g.active < static_cast<int>(g.tabs.size())) b = g.tabs[g.active].buf.get();  // Still loading.
    return g.map && !g.map->narrow && (b ? b->minimap : settings.base.minimap);
}

void Window::minimap_follow(Group &g) {
    if (!g.map) return;
    place_minimap(g);
    if (!minimap_on(g)) return;
    Minimap &m = *g.map;
    Buffer *want = g.shown && !g.shown->reduced ? g.shown : nullptr;
    const Language lang = want && !force_plain ? want->lang : Language::Plain;
    if (m.buf == want && m.lang == lang && m.look_version == look_version) {
        minimap_sync(g, true);
        return;
    }
    if (m.idle || m.waiting) return;
    // Wait for the frame that shows the editor, then attach in the idle
    // time after it, so the overview is drawn in the next frame.
    m.waiting = true;
    minimap_waiting = true;
    // Makes sure a frame comes without redrawing the overview in it, so the
    // switch's own frame draws only what the switch changed.
    if (GdkFrameClock *clock = gtk_widget_get_frame_clock(window))
        gdk_frame_clock_request_phase(clock, GDK_FRAME_CLOCK_PHASE_AFTER_PAINT);
}

void Window::minimap_after_paint() {
    if (!minimap_waiting) return;
    minimap_waiting = false;
    // Send the editor's frame to the display now: the attach below runs
    // before the main loop would otherwise flush it.
    gdk_display_flush(gtk_widget_get_display(window));
    for (Group *g : every_group()) {
        if (!g->map || !g->map->waiting) continue;
        g->map->waiting = false;
        g->map->idle = g_idle_add_full(G_PRIORITY_DEFAULT_IDLE, [](gpointer data) -> gboolean {
            Group *gr = static_cast<Sheet *>(data)->group;
            gr->map->idle = 0;
            if (!gr->win->closed) gr->win->minimap_attach(*gr);
            return G_SOURCE_REMOVE;
        }, g->sheet.get(), nullptr);
    }
}

void Window::minimap_attach(Group &g) {
    Minimap &m = *g.map;
    if (!minimap_on(g)) return;
    const gint64 began = g_get_monotonic_time();
    Buffer *want = g.shown && !g.shown->reduced ? g.shown : nullptr;
    m.buf = want;
    m.top = -1;
    m.selected_first = m.selected_last = -1;  // The whole overview is drawn again.
    const Language lang = want && !force_plain ? want->lang : Language::Plain;
    if (m.lang != lang || m.look_version != look_version) {
        m.inked = false;  // The editor's colours are read again at the next draw.
        m.lang = lang;
        m.look_version = look_version;
    }
    minimap_sync(g, true);
    if (trace) {
        // Where the overview is on the screen, so tests can click it.
        int x = 0, y = 0, root_x = 0, root_y = 0;
        gtk_widget_translate_coordinates(m.frame, window, 0, 0, &x, &y);
        if (GdkWindow *top = gtk_widget_get_window(window)) gdk_window_get_origin(top, &root_x, &root_y);
        std::fprintf(stderr, "minimap group=%d %s at x=%d y=%d w=%d h=%d us=%ld\n", g.index,
                     want ? want->name().c_str() : "(none)", x + root_x, y + root_y,
                     gtk_widget_get_allocated_width(m.frame), gtk_widget_get_allocated_height(m.frame),
                     long(g_get_monotonic_time() - began));
    }
}

// Called when the editor scrolls or its text changes; `redraw` asks for the
// bars to be drawn again even if neither the overview nor the shade moved.
void Window::minimap_sync(Group &g, bool redraw) {
    if (!minimap_on(g)) return;
    Minimap &m = *g.map;
    if (redraw) m.stale(0, Minimap::kAllLines);
    double y = 0, h = 0;
    if (live(g)) {
        const Span s = measure(g);
        const sptr_t top = std::clamp<sptr_t>(s.first - sptr_t(std::lround(s.place(double(s.first)))), 0,
                                              std::max<sptr_t>(0, s.total - s.rows));
        if (top != m.top) {
            m.top = top;
            redraw = true;
        }
        y = double(s.first - top) * kLine;
        h = std::max(4.0, double(s.lines) * kLine);
    }
    if (y != m.shade_y || h != m.shade_h) {
        const auto queue_shade = [&] {
            gtk_widget_queue_draw_area(m.area, 0, int(m.shade_y), gtk_widget_get_allocated_width(m.area), int(std::ceil(m.shade_h)) + 1);
        };
        if (!redraw) queue_shade();
        m.shade_y = y;
        m.shade_h = h;
        if (!redraw) queue_shade();
        if (trace && m.buf)
            std::fprintf(stderr, "minimap group=%d first=%ld top=%ld shade=%d+%d\n", g.index,
                         long(g.view->edit.send(SCI_DOCLINEFROMVISIBLE, g.view->edit.send(SCI_GETFIRSTVISIBLELINE))),
                         long(m.top), int(y), int(h));
    }
    if (redraw) gtk_widget_queue_draw(m.area);
}

// Queues the overview rows of document lines `first` to `last`.
void Window::minimap_rows(Group &g, sptr_t first, sptr_t last) {
    Minimap &m = *g.map;
    m.stale(first, last + 1);
    const sptr_t height = gtk_widget_get_allocated_height(m.area);
    const sptr_t y0 = std::max<sptr_t>(0, (first - m.top) * kLine);
    const sptr_t y1 = std::min<sptr_t>(height, (last - m.top + 1) * kLine);
    if (y1 > y0) gtk_widget_queue_draw_area(m.area, 0, int(y0), gtk_widget_get_allocated_width(m.area), int(y1 - y0));
}

// Queues the overview rows that a change to the text, its styling or its
// indicators touched. A change that adds or removes lines redraws every row below it.
void Window::minimap_changed(Group &g, const SCNotification &n) {
    if (!minimap_on(g)) return;
    Minimap &m = *g.map;
    if (m.top < 0 || !live(g)) return m.stale(0, Minimap::kAllLines);
    if (!(n.modificationType & (SC_MOD_INSERTTEXT | SC_MOD_DELETETEXT | SC_MOD_CHANGESTYLE | SC_MOD_CHANGEINDICATOR)))
        return;
    Editor &main = g.view->edit;
    const sptr_t line = main.send(SCI_LINEFROMPOSITION, n.position);
    sptr_t last = line;
    if (n.linesAdded != 0) last = Minimap::kAllLines;
    else if (n.modificationType & (SC_MOD_CHANGESTYLE | SC_MOD_CHANGEINDICATOR))
        last = main.send(SCI_LINEFROMPOSITION, n.position + n.length);
    if (m.styling) m.stale(line, last + 1);
    else minimap_rows(g, line, last);
}

// Queues the rows of the old and the new selected lines when the selection
// changes. Moving a caret with nothing selected redraws nothing.
void Window::minimap_selection(Group &g) {
    if (!minimap_on(g)) return;
    Minimap &m = *g.map;
    if (m.top < 0 || !live(g)) return;
    Editor &main = g.view->edit;
    const auto [lo, hi] = selected_lines(main);
    if (lo < 0 && m.selected_first < 0) return;
    if (m.selected_first >= 0) minimap_rows(g, m.selected_first, m.selected_last);
    if (lo >= 0) minimap_rows(g, lo, hi);
    if (trace && (lo != m.selected_first || hi != m.selected_last))
        std::fprintf(stderr, "minimap selection group=%d lines=%ld-%ld\n", g.index, long(lo), long(hi));
    m.selected_first = lo;
    m.selected_last = hi;
}

void Window::minimap_scroll_to(Group &g, double y) {
    scroll_main(g, double(std::max<sptr_t>(0, g.map->top)) + y / kLine - double(measure(g).lines) / 2);
}

// Shows or hides it as the tab in front says.
void Window::place_minimap(Group &g) {
    Minimap &m = *g.map;
    const bool show = minimap_on(g);
    gtk_widget_set_no_show_all(m.frame, !show);
    if (show == gtk_widget_get_visible(m.frame) && (show || !m.buf)) return;
    if (show) return gtk_widget_show_all(m.frame);
    gtk_widget_hide(m.frame);
    if (trace) std::fprintf(stderr, "minimap hidden group=%d%s\n", g.index, m.narrow ? " narrow" : "");
    if (m.idle) g_source_remove(std::exchange(m.idle, 0));
    m.waiting = false;
    m.buf = nullptr;
    m.shade_h = 0;
    m.picture.reset();
}

void Window::show_minimaps() {
    if (closed) return;
    for (Group *g : every_group()) minimap_follow(*g);
    update_menu_checks();
}

}  // namespace stc
