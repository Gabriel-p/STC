#include "app/window.hpp"
#include "theme.hpp"

#include <algorithm>
#include <cstdio>
#include <utility>

namespace stc {
namespace {
constexpr size_t kRows = 50;          // Rows listed at most.
constexpr int kVisible = 12;          // Rows on screen; the rest scroll.
constexpr int kPad = 8;               // Horizontal padding inside a row.
constexpr size_t kSyncWork = 100000;  // Rank on the main loop up to this many candidates (~10 ms).
constexpr size_t kCached = 8;         // Recent rankings kept for refinement and Backspace.

// Escapes text for Pango, highlighting the bytes at the given positions
// (offsets from base) that fall within [from, from + text.size()).
std::string highlight(std::string_view text, const std::vector<uint16_t> &positions, size_t from) {
    std::string out;
    bool open = false;
    size_t p = 0;
    while (p < positions.size() && positions[p] < from) ++p;
    for (size_t i = 0; i < text.size();) {
        // Keep UTF-8 sequences whole.
        size_t n = 1;
        const auto c = static_cast<unsigned char>(text[i]);
        if (c >= 0xF0) n = 4;
        else if (c >= 0xE0) n = 3;
        else if (c >= 0xC0) n = 2;
        n = std::min(n, text.size() - i);
        bool hit = false;
        while (p < positions.size() && positions[p] < from + i + n) {
            hit = hit || positions[p] >= from + i;
            ++p;
        }
        if (hit != open) {
            const theme::Hex shade(theme::now.accent_bright);
            out += hit ? std::string("<span foreground=\"") + shade.text + "\" weight=\"bold\">" : "</span>";
            open = hit;
        }
        gchar *escaped = g_markup_escape_text(text.data() + i, static_cast<gssize>(n));
        out += escaped;
        g_free(escaped);
        i += n;
    }
    if (open) out += "</span>";
    return out;
}

// Splits "name:line[:column]" into the name and the position.
std::string split_location(const std::string &query, long &line, long &column) {
    line = column = 0;
    const auto colon = query.find(':');
    if (colon == std::string::npos) return query;
    const std::string rest = query.substr(colon + 1);
    if (rest.find_first_not_of("0123456789:") != std::string::npos) return query;
    std::sscanf(rest.c_str(), "%ld:%ld", &line, &column);
    return query.substr(0, colon);
}

void set_color(cairo_t *cr, uint32_t rgb) {
    cairo_set_source_rgb(cr, ((rgb >> 16) & 0xff) / 255.0, ((rgb >> 8) & 0xff) / 255.0, (rgb & 0xff) / 255.0);
}
}  // namespace

// GTK draws a widget's shadow around it on whatever is there, but clears and
// redraws only the widget's own window. What was under the old shadow and what
// is under the new one is drawn again here. `now` is in the overlay, and empty
// when the widget goes.
void Window::shadow_moved(GdkRectangle &last, const GdkRectangle &now) {
    constexpr int reach = 64;  // The widest shadow in the style sheet is 8 px down and fades out 54 px away.
    if (gdk_rectangle_equal(&last, &now)) return;
    // The overlay has no window of its own, so the area counts from the window's corner.
    GtkAllocation at{};
    if (!gtk_widget_get_has_window(overlay)) gtk_widget_get_allocation(overlay, &at);
    for (const GdkRectangle &r : {last, now})
        if (r.width > 0) gtk_widget_queue_draw_area(overlay, at.x + r.x - reach, at.y + r.y - reach, r.width + 2 * reach, r.height + 2 * reach);
    last = now;
    if (trace) std::fprintf(stderr, "shadow %d+%d %dx%d\n", now.x, now.y, now.width, now.height);
}

void Window::build_palette() {
    palette = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_widget_set_name(palette, "palette");
    // The overlay child is a holder that stays visible: showing a direct
    // child of the overlay would redraw the whole window.
    palette_holder = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_halign(palette_holder, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(palette_holder, GTK_ALIGN_START);
    gtk_widget_set_margin_top(palette_holder, 48);
    gtk_box_pack_start(GTK_BOX(palette_holder), palette, false, false, 0);
    gtk_widget_set_size_request(palette, 560, -1);
    palette_entry = gtk_entry_new();
    gtk_box_pack_start(GTK_BOX(palette), palette_entry, false, false, 0);
    // Drawn without a window of its own: resizing or showing one costs an
    // extra frame, waiting for the X server's expose. Input goes to an
    // input-only event box.
    palette_list = gtk_drawing_area_new();
    gtk_widget_set_has_window(palette_list, false);
    palette_events = gtk_event_box_new();
    gtk_event_box_set_visible_window(GTK_EVENT_BOX(palette_events), false);
    gtk_widget_add_events(palette_events, GDK_BUTTON_PRESS_MASK | GDK_SCROLL_MASK | GDK_SMOOTH_SCROLL_MASK);
    gtk_container_add(GTK_CONTAINER(palette_events), palette_list);
    gtk_box_pack_start(GTK_BOX(palette), palette_events, false, false, 0);
    {
        // Row height from the font: text plus 5 px above and below.
        PangoLayout *probe = gtk_widget_create_pango_layout(palette_list, "Ag");
        int w = 0, h = 0;
        pango_layout_get_pixel_size(probe, &w, &h);
        g_object_unref(probe);
        palette_row_height = h + 10;
    }
    g_signal_connect(palette_list, "draw", callback([](GtkWidget *, cairo_t *cr, Window *w) -> gboolean {
        w->draw_palette_list(cr);
        return true;
    }), this);
    g_signal_connect(palette_events, "button-press-event", callback([](GtkWidget *, GdkEventButton *ev, Window *w) -> gboolean {
        if (ev->button != 1 || ev->type != GDK_BUTTON_PRESS) return true;
        const int index = w->palette_top + static_cast<int>(ev->y) / std::max(1, w->palette_row_height);
        if (index < 0 || index >= static_cast<int>(w->palette_markup.size())) return true;
        w->palette_selected = index;
        gtk_widget_queue_draw(w->palette_list);
        w->activate_palette(ev->state & GDK_SHIFT_MASK);
        return true;
    }), this);
    g_signal_connect(palette_events, "scroll-event", callback([](GtkWidget *, GdkEventScroll *ev, Window *w) -> gboolean {
        double dy = 0;
        if (ev->direction == GDK_SCROLL_UP) dy = -1;
        else if (ev->direction == GDK_SCROLL_DOWN) dy = 1;
        else if (ev->direction == GDK_SCROLL_SMOOTH) dy = ev->delta_y;
        w->palette_scroll += dy * 3;
        const int rows = static_cast<int>(w->palette_scroll);
        w->palette_scroll -= rows;
        const int last = std::max(0, static_cast<int>(w->palette_markup.size()) - kVisible);
        const int top = std::clamp(w->palette_top + rows, 0, last);
        if (top != w->palette_top) {
            w->palette_top = top;
            gtk_widget_queue_draw(w->palette_list);
        }
        return true;
    }), this);
    palette_clipped = std::string_view(G_OBJECT_TYPE_NAME(gtk_widget_get_display(window))) == "GdkX11Display";
    gtk_overlay_add_overlay(GTK_OVERLAY(overlay), palette_holder);
    g_signal_connect(palette, "size-allocate", callback([](GtkWidget *w, GdkRectangle *a, Window *win) {
        GdkRectangle now{0, 0, a->width, a->height};
        gtk_widget_translate_coordinates(w, win->overlay, 0, 0, &now.x, &now.y);
        if (!win->palette_clipped) win->shadow_moved(win->palette_shadow, now);
    }), this);
    gtk_widget_set_no_show_all(palette, true);
    gtk_widget_show(palette_holder);

    g_signal_connect(palette_entry, "changed", callback([](GtkEntry *, Window *w) {
        if (w->palette_mode == PaletteMode::Line) w->preview_line();
        else w->filter_palette();
    }), this);
    g_signal_connect(palette_entry, "activate", callback([](GtkEntry *, Window *w) { w->activate_palette(); }), this);
    g_signal_connect(palette_entry, "key-press-event", callback([](GtkWidget *, GdkEventKey *ev, Window *w) -> gboolean {
        switch (ev->keyval) {
        case GDK_KEY_Return: case GDK_KEY_KP_Enter:
            if ((ev->state & gtk_accelerator_get_default_mod_mask()) != GDK_SHIFT_MASK) return false;
            w->activate_palette(true);
            return true;
        case GDK_KEY_Up: case GDK_KEY_KP_Up: w->move_palette(-1); return true;
        case GDK_KEY_Down: case GDK_KEY_KP_Down: w->move_palette(1); return true;
        // With Shift or Ctrl they are about the text that was typed.
        case GDK_KEY_Home: case GDK_KEY_KP_Home: case GDK_KEY_End: case GDK_KEY_KP_End: {
            if ((ev->state & (GDK_SHIFT_MASK | GDK_CONTROL_MASK | GDK_MOD1_MASK)) || w->palette_mode == PaletteMode::Line) return false;
            const int all = static_cast<int>(w->palette_markup.size());
            w->move_palette(ev->keyval == GDK_KEY_Home || ev->keyval == GDK_KEY_KP_Home ? -all : all);
            return true;
        }
        case GDK_KEY_Page_Up: w->move_palette(-8); return true;
        case GDK_KEY_Page_Down: w->move_palette(8); return true;
        default: return false;
        }
    }), this);
    g_signal_connect(palette_entry, "focus-out-event", callback([](GtkWidget *, GdkEvent *, Window *w) -> gboolean {
        if (gtk_widget_get_visible(w->palette) && !w->dialog_open && !w->quitting) w->hide_palette(false);
        return false;
    }), this);
}

// Shows `count` rows. Only the visible ones are laid out, when drawn.
void Window::set_rows(size_t count, const std::function<void(size_t, std::string &, std::string &)> &fill) {
    count = std::min(count, kRows);
    const size_t before = palette_markup.size();
    palette_markup.resize(count);
    for (size_t i = 0; i < count; ++i) {
        auto &[title, hint] = palette_markup[i];
        title.clear();
        hint.clear();
        fill(i, title, hint);
    }
    palette_selected = count ? 0 : -1;
    palette_top = 0;
    palette_scroll = 0;
    const int shown = std::min<int>(static_cast<int>(count), kVisible);
    if (std::min<int>(static_cast<int>(before), kVisible) != shown || !gtk_widget_get_visible(palette_events))
        gtk_widget_set_size_request(palette_list, -1, shown * palette_row_height);
    gtk_widget_set_visible(palette_list, true);
    gtk_widget_set_visible(palette_events, count > 0);
    gtk_widget_queue_draw(palette_list);
    palette_visible_rows = count;
    palette_changed = true;
}

void Window::draw_palette_list(cairo_t *cr) {
    const int width = gtk_widget_get_allocated_width(palette_list);
    const int rh = palette_row_height;
    set_color(cr, theme::now.chrome);
    cairo_paint(cr);
    PangoLayout *title = gtk_widget_create_pango_layout(palette_list, nullptr);
    PangoLayout *hint = gtk_widget_create_pango_layout(palette_list, nullptr);
    pango_layout_set_ellipsize(title, PANGO_ELLIPSIZE_END);
    pango_layout_set_ellipsize(hint, PANGO_ELLIPSIZE_START);
    pango_layout_set_single_paragraph_mode(title, true);
    pango_layout_set_single_paragraph_mode(hint, true);
    // Hints take at most 40 average characters from a long title.
    PangoFontMetrics *metrics = pango_context_get_metrics(gtk_widget_get_pango_context(palette_list), nullptr, nullptr);
    const int hint_max = std::min(width / 2, 40 * pango_font_metrics_get_approximate_char_width(metrics) / PANGO_SCALE);
    pango_font_metrics_unref(metrics);
    const int end = std::min<int>(static_cast<int>(palette_markup.size()), palette_top + kVisible + 1);
    for (int i = palette_top; i < end; ++i) {
        const int y = (i - palette_top) * rh;
        const bool selected = i == palette_selected;
        if (selected) {
            set_color(cr, theme::now.strip);
            cairo_rectangle(cr, 0, y, width, rh);
            cairo_fill(cr);
        }
        const auto &[t, h] = palette_markup[i];
        int hint_width = 0;
        if (!h.empty()) {
            pango_layout_set_markup(hint, h.c_str(), -1);
            pango_layout_set_width(hint, -1);
            int hw = 0, hh = 0;
            pango_layout_get_pixel_size(hint, &hw, &hh);
            hint_width = std::min(hw, hint_max);
            if (hw > hint_max) {
                // More of it when the title is short.
                int tw = 0;
                pango_layout_set_markup(title, t.c_str(), -1);
                pango_layout_set_width(title, -1);
                pango_layout_get_pixel_size(title, &tw, nullptr);
                hint_width = std::clamp(width - 2 * kPad - 12 - tw, hint_width, hw);
            }
            pango_layout_set_width(hint, hint_width * PANGO_SCALE);
            set_color(cr, theme::now.faint);
            cairo_move_to(cr, width - kPad - hint_width, y + (rh - hh) / 2);
            pango_cairo_show_layout(cr, hint);
        }
        pango_layout_set_markup(title, t.c_str(), -1);
        pango_layout_set_width(title, std::max(1, width - 2 * kPad - (hint_width ? hint_width + 12 : 0)) * PANGO_SCALE);
        int tw = 0, th = 0;
        pango_layout_get_pixel_size(title, &tw, &th);
        set_color(cr, selected ? theme::now.white : theme::now.ink);
        cairo_move_to(cr, kPad, y + (rh - th) / 2);
        pango_cairo_show_layout(cr, title);
    }
    // A thin scroll indicator when rows are hidden.
    const int total = static_cast<int>(palette_markup.size());
    if (total > kVisible) {
        const double height = gtk_widget_get_allocated_height(palette_list);
        const double thumb = std::max(16.0, height * kVisible / total);
        const double top = (height - thumb) * palette_top / std::max(1, total - kVisible);
        set_color(cr, theme::now.bar);
        cairo_rectangle(cr, width - 3, top, 3, thumb);
        cairo_fill(cr);
    }
    g_object_unref(title);
    g_object_unref(hint);
}

void Window::scroll_palette_to(int index) {
    if (index < palette_top) palette_top = index;
    else if (index >= palette_top + kVisible) palette_top = index - kVisible + 1;
    palette_top = std::clamp(palette_top, 0, std::max(0, static_cast<int>(palette_markup.size()) - kVisible));
}

void Window::show_items(const std::string &hint) {
    show_palette(PaletteMode::Items);
    gtk_entry_set_placeholder_text(GTK_ENTRY(palette_entry), hint.c_str());
}

void Window::show_palette(PaletteMode mode, const std::string &initial) {
    if (!palette) build_palette();
    if (gtk_widget_get_visible(palette)) hide_palette(false);
    palette_mode = mode;
    Group &g = current();
    palette_group = &g;
    palette_origin = g.active >= 0 ? g.tabs[g.active].buf.get() : nullptr;
    palette_preview = nullptr;
    if (g.shown) {
        palette_saved = {g.view->edit.send(SCI_GETANCHOR), g.view->edit.send(SCI_GETCURRENTPOS),
                         g.view->edit.send(SCI_GETFIRSTVISIBLELINE), g.view->edit.send(SCI_GETXOFFSET)};
    }
    if (mode == PaletteMode::Commands) {
        palette_items.clear();
        for (const auto &c : commands) {
            if (c.id.starts_with("select_tab_")) continue;
            const std::string id = c.id;
            palette_items.push_back({c.title, keymap.label(c.id), [this, id] { run_command(id); }});
            // As they were called up to 0.8.3.
            for (const auto &[command, before] : {std::pair{"python_repl", "Python: New REPL"}, {"python_interrupt", "Python: Interrupt REPL"},
                                                  {"python_kill", "Python: Kill REPL"}, {"repl_clear", "Python: Clear REPL Output"}})
                if (id == command) palette_items.back().also = before;
        }
        gtk_entry_set_placeholder_text(GTK_ENTRY(palette_entry), "Run a command");
    } else if (mode == PaletteMode::Goto) {
        collect_extras();
        goto_cache.clear();
        goto_shown.clear();
        symbol_items.clear();
        goto_kind = GotoKind::Files;
        gtk_entry_set_placeholder_text(GTK_ENTRY(palette_entry),
            project_root.empty() ? "Go to an open or recent file  ·  name:line  ·  @symbol  ·  :line"
                                 : "Go to a file  ·  name:line  ·  @symbol  ·  :line");
    } else if (mode == PaletteMode::Line) {
        gtk_entry_set_placeholder_text(GTK_ENTRY(palette_entry), "Line number, or line:column");
    }
    gtk_widget_set_no_show_all(palette, false);
    gtk_widget_show(palette);
    if (!palette_native) {
        // On X11 the palette gets a native window: redrawing it then does
        // not repaint the editor text underneath.
        palette_native = true;
        gtk_widget_realize(palette);
        GdkWindow *w = gtk_widget_get_parent_window(palette);
        const GType x11 = g_type_from_name("GdkX11Window");
        if (w && x11 && G_TYPE_CHECK_INSTANCE_TYPE(w, x11)) gdk_window_ensure_native(w);
    }
    gtk_widget_show(palette_entry);
    // set_text does not emit "changed" when the text is unchanged.
    g_signal_handlers_block_matched(palette_entry, G_SIGNAL_MATCH_DATA, 0, 0, nullptr, nullptr, this);
    gtk_entry_set_text(GTK_ENTRY(palette_entry), initial.c_str());
    g_signal_handlers_unblock_matched(palette_entry, G_SIGNAL_MATCH_DATA, 0, 0, nullptr, nullptr, this);
    if (mode == PaletteMode::Line) set_rows(0, {});
    else filter_palette();
    // The editor keeps its focused look: Scintilla repaints the whole view
    // when its focus changes, which would cost a frame on open and close.
    palette_kept = g.shown && gtk_widget_has_focus(g.view->edit.widget) ? g.view : nullptr;
    palette_grabbing = true;
    gtk_widget_grab_focus(palette_entry);
    palette_grabbing = false;
    gtk_editable_select_region(GTK_EDITABLE(palette_entry), static_cast<gint>(initial.size()), -1);
    if (trace)
        std::fprintf(stderr, "palette %d items=%zu\n", int(mode),
                     mode == PaletteMode::Goto ? goto_extras.size() : palette_items.size());
}

// The pane where Go to File opened shows what it had before the first preview.
void Window::leave_preview(Group &g) {
    // In this order, as a tab beside it would take the place of a closed one.
    for (size_t i = 0; i < g.tabs.size(); ++i)
        if (g.tabs[i].buf.get() == palette_origin && g.active != static_cast<int>(i)) show(g, static_cast<int>(i));
    if (Buffer *b = std::exchange(palette_preview, nullptr); b && b != palette_origin) close_preview(g, b);
}

// So does another pane, where the file of a preview was open already.
void Window::give_pane_back() {
    const LentPane lent = std::exchange(palette_lent, {});
    const auto all = every_group();
    if (!lent.group || std::find(all.begin(), all.end(), lent.group) == all.end()) return;
    Group &g = *lent.group;
    const auto here = [&](const Buffer *b) {
        return std::find_if(g.tabs.begin(), g.tabs.end(), [&](const Tab &t) { return t.buf.get() == b; });
    };
    const auto tab = here(lent.shown);
    if (tab == g.tabs.end()) return;
    if (const int index = static_cast<int>(tab - g.tabs.begin()); index != g.active) show(g, index);
    g.recent = lent.recent;
    std::erase_if(g.recent, [&](const Buffer *b) { return here(b) == g.tabs.end(); });
    if (trace) std::fprintf(stderr, "pane %d back to %s\n", g.index, lent.shown->name().c_str());
}

void Window::hide_palette(bool accept) {
    if (!palette || !gtk_widget_get_visible(palette) || palette_hiding) return;
    palette_hiding = true;
    gtk_widget_hide(palette);
    palette_hiding = false;
    shadow_moved(palette_shadow, {});
    if (preview_timer) {
        g_source_remove(preview_timer);
        preview_timer = 0;
    }
    ++*goto_generation;  // Drop background rankings.
    goto_pending.clear();
    Group &g = palette_group && palette_group->index < columns ? *palette_group : current();
    const bool moved_caret = palette_mode == PaletteMode::Line
        || (palette_mode == PaletteMode::Goto && goto_kind != GotoKind::Files);
    const bool showed = palette_mode == PaletteMode::Items && std::exchange(palette_moved, false);
    give_pane_back();
    if (!accept && palette_mode == PaletteMode::Goto && goto_kind == GotoKind::Files) {
        leave_preview(g);  // Escape.
    } else if (!accept && (moved_caret || showed) && g.shown && g.shown == palette_origin) {
        g.view->edit.select(palette_saved.caret, palette_saved.anchor);
        g.view->edit.send(SCI_SETFIRSTVISIBLELINE, palette_saved.line);
        g.view->edit.send(SCI_SETXOFFSET, palette_saved.x);
    }
    // Up and Down start from the column that was asked for, not from an earlier one.
    if (accept && moved_caret && g.shown) g.view->edit.send(SCI_CHOOSECARETX);
    if (!accept && !std::exchange(theme_tried, "").empty() && apply_theme()) restyle();
    palette_preview = nullptr;
    settle_beside(g);
    gtk_widget_grab_focus(current().view->edit.widget);
    if (View *kept = std::exchange(palette_kept, nullptr)) {
        // Tell the view it lost focus if focus did not come back to it.
        for (Group *grp : every_group())
            for (auto &v : grp->views)
                if (v.get() == kept && !gtk_widget_has_focus(kept->edit.widget)) kept->edit.send(SCI_SETFOCUS, 0);
    }
    note_place();
}

void Window::filter_palette() {
    const std::string query = gtk_entry_get_text(GTK_ENTRY(palette_entry));
    palette_query = query;
    if (key_time) palette_key = key_time;  // Traced when the rows are painted.
    if (palette_mode == PaletteMode::Goto) {
        filter_goto();
        return;
    }
    const FuzzyQuery q(query);
    std::vector<std::pair<int, size_t>> ranked;
    for (size_t i = 0; i < palette_items.size(); ++i) {
        int score = fuzzy_score(q, palette_items[i].title);
        if (score < 0 && !q.empty() && palette_mode == PaletteMode::Commands) {
            // Also find commands by a former name, and by their key binding, below title matches.
            score = palette_items[i].also.empty() ? -1 : fuzzy_score(q, palette_items[i].also);
            if (score < 0 && fuzzy_score(q, palette_items[i].hint) < 0) continue;
            score = std::max(score, 0);
        }
        if (score < 0) continue;
        ranked.emplace_back(score, i);
    }
    if (!q.empty()) std::stable_sort(ranked.begin(), ranked.end(), [](auto &a, auto &b) { return a.first > b.first; });
    palette_shown.clear();
    for (const auto &[score, index] : ranked) {
        if (palette_shown.size() >= kRows) break;
        palette_shown.push_back(index);
    }
    goto_shown.clear();
    set_rows(palette_shown.size(), [&](size_t i, std::string &title, std::string &hint) {
        const auto &item = palette_items[palette_shown[i]];
        title = highlight(item.title, fuzzy_positions(q, item.title), 0);
        hint = escape_markup(item.hint);
    });
    if (q.empty() && palette_mode == PaletteMode::Items)
        for (size_t i = 0; i < palette_shown.size(); ++i)
            if (palette_items[palette_shown[i]].start) scroll_palette_to(palette_selected = static_cast<int>(i));
    show_item_place();
}

// Goes to the selected problem, or shows the selected theme, while the list is
// open. Escape goes back.
void Window::show_item_place() {
    if (palette_mode != PaletteMode::Items || palette_selected < 0) return;
    const PaletteItem &item = palette_items[palette_shown[static_cast<size_t>(palette_selected)]];
    if (item.show) return item.show();
    const sptr_t at = item.at;
    Group &g = *palette_group;
    if (at < 0 || !g.shown || g.shown != palette_origin) return;
    palette_moved = true;
    Editor &e = g.view->edit;
    e.send(SCI_GOTOPOS, at);
    // Below the list, which covers the upper part of the window.
    int bottom = 0;
    const int height = gtk_widget_get_allocated_height(e.widget);
    const int rows = std::min<int>(static_cast<int>(palette_markup.size()), kVisible);
    gtk_widget_translate_coordinates(palette_holder, e.widget, 0, rows * palette_row_height + 60, nullptr, &bottom);
    const int line = std::max(1, static_cast<int>(e.send(SCI_TEXTHEIGHT, 0)));
    const int row = std::clamp((std::max(bottom, 0) + height) / 2, height / 2, std::max(height / 2, height - 3 * line)) / line;
    e.send(SCI_SETFIRSTVISIBLELINE, std::max<sptr_t>(0, e.send(SCI_VISIBLEFROMDOCLINE, e.line_of(at)) - row));
    if (trace) std::fprintf(stderr, "problem shown line=%ld\n", long(e.line_of(at) + 1));
}

void Window::collect_extras() {
    goto_extras.clear();
    goto_paths.clear();
    std::vector<Buffer *> order;
    Group &g = current();
    for (Buffer *b : g.recent) order.push_back(b);
    for (auto &b : buffers)
        if (std::find(order.begin(), order.end(), b.get()) == order.end()) order.push_back(b.get());
    auto add = [&](const fs::path &path, int bonus) {
        if (std::find(goto_paths.begin(), goto_paths.end(), path) != goto_paths.end()) return;
        FileExtra e;
        e.display = display_path(path);
        const auto slash = e.display.rfind('/');
        e.name = static_cast<uint16_t>(slash == std::string::npos ? 0 : slash + 1);
        e.bonus = bonus;
        const fs::path root = project_folder(path);
        e.in_project = !root.empty() && path != root;
        if (e.in_project && root != project_root) e.base = root.parent_path().string();
        goto_extras.push_back(std::move(e));
        goto_paths.push_back(path);
    };
    for (Buffer *b : order)
        if (!b->path.empty() && b->label.empty() && !b->failed) add(b->path, 30);
    for (const auto &path : recent_files) add(path, 15);
}

fs::path Window::goto_target(size_t row) const {
    if (row >= goto_shown.size()) return {};
    const auto &r = goto_shown[row];
    if (r.extra >= 0 && static_cast<size_t>(r.extra) < goto_paths.size()) return goto_paths[r.extra];
    return (r.base.empty() ? project_root : fs::path(r.base)) / r.path;
}

void Window::filter_goto() {
    const std::string text = gtk_entry_get_text(GTK_ENTRY(palette_entry));
    if (text.starts_with("@")) {
        if (goto_kind != GotoKind::Symbols || symbol_items.empty()) build_symbols();
        goto_kind = GotoKind::Symbols;
        filter_symbols(text.substr(1));
        return;
    }
    if (text.starts_with(":")) {
        goto_kind = GotoKind::Line;
        goto_shown.clear();
        set_rows(0, {});
        preview_line();
        return;
    }
    if (goto_kind != GotoKind::Files && palette_group && palette_group->shown == palette_origin && palette_origin) {
        // Leaving symbol or line mode: put the caret back first.
        Group &g = *palette_group;
        g.view->edit.select(palette_saved.caret, palette_saved.anchor);
        g.view->edit.send(SCI_SETFIRSTVISIBLELINE, palette_saved.line);
    }
    goto_kind = GotoKind::Files;
    long line = 0, column = 0;
    const FuzzyQuery q(split_location(text, line, column));
    const uint64_t version = files ? files->version : 0;
    // The same query again (typically after Backspace) needs no ranking.
    for (auto it = goto_cache.begin(); it != goto_cache.end(); ++it)
        if (it->query == q.text && it->version == version) {
            GotoCache hit = std::move(*it);
            goto_cache.erase(it);
            goto_cache.push_front(std::move(hit));
            show_goto(goto_cache.front());
            return;
        }
    // A longer query only matches within an earlier query's matches.
    const GotoCache *base = nullptr;
    for (const auto &c : goto_cache)
        if (c.version == version && !c.query.empty() && refines(c.query, q.text)
            && (!base || c.matched.size() < base->matched.size()))
            base = &c;
    const size_t work = base ? base->matched.size() : (files ? files->files : 0);
    if (work <= kSyncWork) {
        ++*goto_generation;  // Supersedes any background ranking.
        goto_pending.clear();
        auto r = rank_files(q, files.get(), goto_extras, kRows, base ? &base->matched : nullptr, nullptr, 0,
                            work > 8192 ? 4 : 1);
        goto_cache.push_front({q.text, version, std::move(r.top), std::move(r.matched)});
        if (goto_cache.size() > kCached) goto_cache.pop_back();
        show_goto(goto_cache.front());
        return;
    }
    // Large rankings run on worker threads; a newer query cancels them.
    if (goto_pending == q.text) return;
    goto_pending = q.text;
    struct Job {
        FuzzyQuery q;
        SnapshotPtr snap;
        std::vector<FileExtra> extras;
        std::vector<uint64_t> within;
        bool refine = false;
        RankResult result;
    };
    auto job = std::make_shared<Job>(Job{q, files, goto_extras, base ? base->matched : std::vector<uint64_t>{},
                                         base != nullptr, {}});
    const uint64_t generation = ++*goto_generation;
    auto counter = goto_generation;
    background([job, counter, generation] {
        job->result = rank_files(job->q, job->snap.get(), job->extras, kRows, job->refine ? &job->within : nullptr,
                                 counter.get(), generation, 4);
    }, [this, job, generation, version] {
        if (closed || generation != *goto_generation || job->result.cancelled) return;
        goto_pending.clear();
        if (!palette || !gtk_widget_get_visible(palette) || palette_mode != PaletteMode::Goto) return;
        goto_cache.push_front({job->q.text, version, std::move(job->result.top),
                               std::move(job->result.matched)});
        if (goto_cache.size() > kCached) goto_cache.pop_back();
        show_goto(goto_cache.front());
    });
}

void Window::show_goto(const GotoCache &result) {
    goto_shown = result.top;
    set_rows(goto_shown.size(), [&](size_t i, std::string &title, std::string &hint) {
        const auto &r = goto_shown[i];
        const std::string_view path = r.path;
        title = highlight(path.substr(r.name), r.positions, r.name);
        std::string_view dir = path.substr(0, r.name);
        if (dir.size() > 1 && dir.ends_with('/')) dir.remove_suffix(1);
        hint = highlight(dir, r.positions, 0);
    });
    if (!goto_shown.empty()) schedule_goto_preview(150);
}

void Window::schedule_goto_preview(int delay_ms) {
    if (preview_timer) g_source_remove(preview_timer);
    preview_timer = 0;
    if (goto_kind != GotoKind::Files) return;
    // Typing waits for a pause; moving the selection previews at once.
    preview_timer = g_timeout_add(delay_ms, [](gpointer data) -> gboolean {
        auto *w = static_cast<Window *>(data);
        w->preview_timer = 0;
        w->goto_preview();
        return G_SOURCE_REMOVE;
    }, this);
}

void Window::goto_preview() {
    if (!palette || !gtk_widget_get_visible(palette) || palette_mode != PaletteMode::Goto || goto_kind != GotoKind::Files)
        return;
    if (palette_selected < 0) return;
    const fs::path path = goto_target(static_cast<size_t>(palette_selected));
    if (path.empty()) return;
    std::error_code ec;
    if (!fs::is_regular_file(path, ec)) return;
    preview_file(path);
    Group &g = current();
    if (g.active >= 0 && g.tabs[g.active].transient) palette_preview = g.tabs[g.active].buf.get();
}

void Window::build_symbols() {
    symbol_items.clear();
    Group &g = palette_group ? *palette_group : current();
    Buffer *b = g.shown;
    if (!b) return;
    std::string text;
    with_doc(b, [&](Editor &e) {
        if (e.send(SCI_GETLENGTH) < 32 * 1024 * 1024) text = e.text();
    });
    const char *pattern = nullptr;
    switch (b->lang) {
    case Language::Python:
        pattern = R"(^([ \t]*)(?:async[ \t]+)?(def|class)[ \t]+([A-Za-z_]\w*))";
        break;
    case Language::LaTeX:
        pattern = R"(\\(part|chapter|section|subsection|subsubsection|paragraph|label)\*?(?:\[[^\]\n]*\])?\{([^}\n]*)\})";
        break;
    case Language::BibTeX:
        pattern = R"(^@(\w+)[ \t]*[{(][ \t]*([^,\s]+))";
        break;
    default:
        return;
    }
    // OPTIMIZE (JIT) also avoids re-validating the whole text on every match.
    GRegex *re = g_regex_new(pattern, static_cast<GRegexCompileFlags>(G_REGEX_MULTILINE | G_REGEX_OPTIMIZE),
                             static_cast<GRegexMatchFlags>(0), nullptr);
    if (!re) return;
    GMatchInfo *info = nullptr;
    g_regex_match_full(re, text.c_str(), static_cast<gssize>(text.size()), 0, static_cast<GRegexMatchFlags>(0), &info,
                       nullptr);
    sptr_t line = 0;
    size_t counted = 0;
    while (g_match_info_matches(info)) {
        int start = 0, end = 0;
        g_match_info_fetch_pos(info, 0, &start, &end);
        line += std::count(text.begin() + counted, text.begin() + start, '\n');
        counted = start;
        auto group = [&](int n) {
            gchar *s = g_match_info_fetch(info, n);
            std::string out = s ? s : "";
            g_free(s);
            return out;
        };
        PaletteItem item;
        item.line = line;
        if (b->lang == Language::Python) {
            const std::string indent = group(1);
            item.title = group(3);
            item.hint = group(2) + (indent.empty() ? "" : " · nested") + " · line " + std::to_string(line + 1);
        } else {
            item.title = group(2);
            item.hint = group(1) + " · line " + std::to_string(line + 1);
        }
        symbol_items.push_back(std::move(item));
        g_match_info_next(info, nullptr);
    }
    g_match_info_free(info);
    g_regex_unref(re);
}

void Window::filter_symbols(const std::string &query) {
    const FuzzyQuery q(query);
    std::vector<std::pair<int, size_t>> ranked;
    for (size_t i = 0; i < symbol_items.size(); ++i) {
        const int score = fuzzy_score(q, symbol_items[i].title);
        if (score >= 0) ranked.emplace_back(score, i);
    }
    if (!q.empty()) std::stable_sort(ranked.begin(), ranked.end(), [](auto &a, auto &b) { return a.first > b.first; });
    palette_shown.clear();
    for (const auto &[score, index] : ranked) {
        if (palette_shown.size() >= kRows) break;
        palette_shown.push_back(index);
    }
    goto_shown.clear();
    set_rows(palette_shown.size(), [&](size_t i, std::string &title, std::string &hint) {
        const auto &item = symbol_items[palette_shown[i]];
        title = highlight(item.title, fuzzy_positions(q, item.title), 0);
        hint = escape_markup(item.hint);
    });
    move_palette(0);
}

void Window::move_palette(int step) {
    if (palette_mode == PaletteMode::Line) return;
    const size_t count = palette_mode == PaletteMode::Goto && goto_kind == GotoKind::Files ? goto_shown.size()
                                                                                          : palette_shown.size();
    if (!count) return;
    const int last = static_cast<int>(count) - 1, from = std::max(palette_selected, 0);
    int index = std::clamp(from + step, 0, last);
    // A single step goes round at either end.
    if (step == 1 && from == last) index = 0;
    else if (step == -1 && !from) index = last;
    palette_selected = index;
    scroll_palette_to(index);
    gtk_widget_queue_draw(palette_list);
    if (step) show_item_place();
    if (palette_mode != PaletteMode::Goto) return;
    if (goto_kind == GotoKind::Files) {
        if (step) schedule_goto_preview(0);
    } else if (goto_kind == GotoKind::Symbols && index < static_cast<int>(palette_shown.size())) {
        Group &g = *palette_group;
        if (!g.shown) return;
        const sptr_t line = symbol_items[palette_shown[index]].line;
        g.view->edit.send(SCI_GOTOLINE, line);
        g.view->edit.send(SCI_VERTICALCENTRECARET);
    }
}

void Window::preview_line() {
    Group &g = palette_group ? *palette_group : current();
    if (!g.shown) return;
    std::string text = gtk_entry_get_text(GTK_ENTRY(palette_entry));
    if (text.starts_with(":")) text.erase(0, 1);
    long line = 0, column = 0;
    if (std::sscanf(text.c_str(), "%ld:%ld", &line, &column) < 1 || line < 1) return;
    const sptr_t pos = g.view->edit.send(SCI_FINDCOLUMN, line - 1, std::max(0L, column - 1));
    g.view->edit.send(SCI_GOTOPOS, pos);
    g.view->edit.send(SCI_VERTICALCENTRECARET);
}

// With `beside`, a file opens next to the one that was shown.
void Window::activate_palette(bool beside) {
    if (palette_mode == PaletteMode::Line || (palette_mode == PaletteMode::Goto && goto_kind == GotoKind::Line)) {
        preview_line();
        hide_palette(true);
        return;
    }
    const int index = palette_selected;
    if (palette_mode == PaletteMode::Goto && goto_kind == GotoKind::Symbols) {
        if (index >= 0) move_palette(0);
        if (trace && index >= 0 && index < static_cast<int>(palette_shown.size()))
            std::fprintf(stderr, "goto symbol line=%ld\n", long(symbol_items[palette_shown[index]].line + 1));
        hide_palette(true);
        return;
    }
    if (palette_mode == PaletteMode::Goto) {
        if (index < 0 || index >= static_cast<int>(goto_shown.size())) return;
        const fs::path path = goto_target(static_cast<size_t>(index));
        long line = 0, column = 0;
        split_location(gtk_entry_get_text(GTK_ENTRY(palette_entry)), line, column);
        Group &g = palette_group && palette_group->index < columns ? *palette_group : current();
        const BufferPtr known = text_of(path);
        const bool elsewhere = known && std::none_of(g.tabs.begin(), g.tabs.end(), [&](const Tab &t) { return t.buf == known; });
        if (elsewhere) leave_preview(g);  // Of another file, if this one had none yet.
        if (!beside || project_file::named(path)) {
            hide_palette(true);
            return open_path(path, line, column);
        }
        std::vector<Buffer *> shown = g.beside;
        if (shown.empty() && palette_origin) shown.push_back(palette_origin);
        if (shown.size() >= static_cast<size_t>(kMaxGroups) && std::find(shown.begin(), shown.end(), known.get()) == shown.end())
            return message("STC shows at most " + std::to_string(kMaxGroups) + " tabs side by side.");
        hide_palette(true);
        open_beside(path, line, column, shown);
        return;
    }
    if (index < 0 || index >= static_cast<int>(palette_shown.size())) return;
    const auto action = palette_items[palette_shown[index]].run;
    hide_palette(true);
    action();
}

}  // namespace stc
