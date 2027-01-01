// Selects text in a terminal with the keyboard: Shift with the arrows, Home and
// End, from the cursor on.
//
// VTE has no call to select a part, and the shell knows nothing of this. So STC
// keeps the two ends and has VTE select between them as a drag of the mouse
// would. The cursor of the shell stays where it is. If all that is selected is in
// the command being typed, keys replace it: the cursor is moved and the letters
// are deleted with the keys that the user would press.
#include "app/terminal.hpp"

#include <gdk/gdkkeysyms.h>
#include <termios.h>

#include <algorithm>
#include <cstdio>
#include <fstream>

namespace stc {
namespace {
constexpr int kMostLetters = 5000;  // That are deleted.

bool in_word(gunichar c) { return g_unichar_isalnum(c) || c == '_'; }

std::string times(const char *what, int n) {
    std::string out;
    for (int i = 0; i < n; ++i) out += what;
    return out;
}

GtkAdjustment *scroll_of(GtkWidget *view) { return gtk_scrollable_get_vadjustment(GTK_SCROLLABLE(view)); }
}  // namespace

// The letters of a row and where each one starts. Spaces at the end count only
// before the cursor, or if the row goes on in the next one.
Window::Terminal::Row Window::Terminal::row_of(glong row) const {
    const glong width = vte()->columns(view);
    Row out;
    std::string s = text(row, 0, row + 1, 1);
    out.joined = s.find('\n') == std::string::npos && row + 1 < static_cast<glong>(gtk_adjustment_get_upper(scroll_of(view)));
    s = text(row, 0, row, width);
    s.resize(std::min(s.find('\n'), s.size()));
    glong column = 0, at = 0, in = 0;
    cursor(at, in);
    // What the shell shows at the right edge is no part of the command.
    if (line.on && row == line.row && !line.right.empty() && !out.joined) {
        while (!s.empty() && s.back() == ' ') s.pop_back();
        if (s.ends_with(line.right)) s.resize(s.size() - line.right.size());
    }
    for (const char *p = s.c_str(); *p; p = g_utf8_next_char(p)) {
        const gunichar c = g_utf8_get_char(p);
        if (g_unichar_iszerowidth(c)) continue;
        out.letters.emplace_back(column, c);
        column += c == '\t' ? 8 - column % 8 : g_unichar_iswide(c) ? 2 : 1;
    }
    out.end = column;
    if (!out.joined)
        while (!out.letters.empty() && out.letters.back().second == ' ') out.end = out.letters.back().first, out.letters.pop_back();
    if (row == in)
        for (; out.end < at; ++out.end) out.letters.emplace_back(out.end, ' ');
    return out;
}

// Where the command being typed starts and ends, if that is known.
bool Window::Terminal::command_ends(Cell &first, Cell &last) {
    if (!line.on || !waits() || !find_line(false)) return false;
    first = {line.row, line.column};
    cursor(last.column, last.row);
    Row row = row_of(last.row);
    while (row.joined) row = row_of(++last.row);
    last.column = row.end;
    return first <= last;
}

Window::Terminal::Cell Window::Terminal::left_of(Cell c) const {
    const Row row = row_of(c.row);
    for (auto it = row.letters.rbegin(); it != row.letters.rend(); ++it)
        if (it->first < c.column) return {c.row, it->first};
    if (c.row <= static_cast<glong>(gtk_adjustment_get_lower(scroll_of(view)))) return {c.row, 0};
    const Row before = row_of(--c.row);
    return {c.row, before.joined && !before.letters.empty() ? before.letters.back().first : before.end};
}

Window::Terminal::Cell Window::Terminal::right_of(Cell c) const {
    const Row row = row_of(c.row);
    const bool more = c.row + 1 < static_cast<glong>(gtk_adjustment_get_upper(scroll_of(view)));
    if (c.column >= row.end) return more ? Cell{c.row + 1, 0} : c;
    glong next = row.end;
    for (const auto &[at, letter] : row.letters)
        if (at > c.column) {
            next = at;
            break;
        }
    return next == row.end && row.joined ? Cell{c.row + 1, 0} : Cell{c.row, next};
}

gunichar Window::Terminal::letter_at(Cell c) const {
    for (const auto &[at, letter] : row_of(c.row).letters)
        if (at == c.column) return letter;
    return 0;
}

// Still the one that the keys made, with the cursor where it was.
bool Window::Terminal::picked() {
    Cell now;
    cursor(now.column, now.row);
    pick.on = pick.on && pick.from == now && pick.width == vte()->columns(view) && vte()->has_selection(view);
    return pick.on;
}

void Window::Terminal::unpick() {
    if (!pick.on) return;
    pick.on = false;
    vte()->unselect_all(view);
    if (win->trace) std::fprintf(stderr, "terminal selected nothing\n");
}

// A drag from one end to the other, as VTE knows no other way.
void Window::Terminal::show_pick() {
    GdkWindow *on = nullptr;
    for (GList *l = gdk_window_peek_children(gtk_widget_get_window(view)); l && !on; l = l->next) {
        gpointer owner = nullptr;
        gdk_window_get_user_data(GDK_WINDOW(l->data), &owner);
        if (owner == view) on = GDK_WINDOW(l->data);
    }
    if (!on) on = gtk_widget_get_window(view);
    GtkAdjustment *scroll = scroll_of(view);
    GtkBorder edge{};
    auto *style = gtk_widget_get_style_context(view);
    gtk_style_context_get_padding(style, gtk_style_context_get_state(style), &edge);
    const glong wide = vte()->cell_width(view), high = vte()->cell_height(view), rows = vte()->rows(view), width = vte()->columns(view);
    const auto reveal = [&](glong row) {
        const double top = gtk_adjustment_get_value(scroll);
        if (double(row) < top) gtk_adjustment_set_value(scroll, double(row));
        else if (double(row) > top + double(rows) - 1) gtk_adjustment_set_value(scroll, double(row - rows + 1));
    };
    const auto send = [&](GdkEventType type, double x, glong row) {
        GdkEvent *event = gdk_event_new(type);
        const double y = edge.top + (double(row) - gtk_adjustment_get_value(scroll) + 0.5) * double(high);
        if (type == GDK_MOTION_NOTIFY) {
            event->motion.window = GDK_WINDOW(g_object_ref(on));
            event->motion.time = gtk_get_current_event_time();
            event->motion.x = x, event->motion.y = y;
            event->motion.state = GDK_BUTTON1_MASK;
        } else {
            event->button.window = GDK_WINDOW(g_object_ref(on));
            event->button.time = gtk_get_current_event_time();
            event->button.x = x, event->button.y = y;
            event->button.button = 1;
            event->button.state = type == GDK_BUTTON_RELEASE ? GDK_BUTTON1_MASK : 0;
        }
        gdk_event_set_device(event, gdk_seat_get_pointer(gdk_display_get_default_seat(gtk_widget_get_display(view))));
        gtk_widget_event(view, event);
        gdk_event_free(event);
    };
    // The left half of a cell is before its letter, the right half after it.
    const auto at = [&](const Cell &c) { return edge.left + double(c.column * wide) + (c.column >= width ? -1 : 1); };
    pick.own = true;
    vte()->unselect_all(view);
    reveal(pick.from.row);
    send(GDK_BUTTON_PRESS, at(pick.from), pick.from.row);
    // VTE takes the first steps of a drag for a click.
    send(GDK_MOTION_NOTIFY, pick.from.column > width / 2 ? edge.left + 1 : edge.left + double(width * wide) - 1, pick.from.row);
    reveal(pick.to.row);
    send(GDK_MOTION_NOTIFY, at(pick.to), pick.to.row);
    send(GDK_BUTTON_RELEASE, at(pick.to), pick.to.row);
    pick.own = false;
    if (win->trace) {
        const auto [a, b] = std::minmax(pick.from, pick.to);
        std::fprintf(stderr, "terminal selected [%s]\n", text(a.row, a.column, b.row, b.column).c_str());
    }
}

// The letters from one place to another in the command, or -1 if they are not
// all in it, or in several lines that the shell keeps apart.
int Window::Terminal::letters_between(Cell from, Cell to) {
    Cell first, last;
    if (!command_ends(first, last) || from < first || to > last) return -1;
    int n = 0;
    for (; to > from; ++n) {
        if (n >= kMostLetters || (!to.column && !row_of(to.row - 1).joined)) return -1;
        to = left_of(to);
    }
    return n;
}

// Deletes what is selected. False if it is not in the command, and then nothing is done.
bool Window::Terminal::erase_pick() {
    if (!picked()) return false;
    const auto [a, b] = std::minmax(pick.from, pick.to);
    const int n = letters_between(a, b);
    if (n <= 0) return false;
    const std::string keys = (b == pick.from ? "" : times("\x1b[C", n)) + std::string(static_cast<size_t>(n), '\x7f');
    unpick();
    vte()->feed(view, keys.data(), static_cast<gssize>(keys.size()));
    return true;
}

// Programs that take each key have them, as editors do. So does fish, which selects by itself.
bool Window::Terminal::picks() const {
    gpointer pty = pid ? vte()->pty(view) : nullptr;
    struct termios mode {};
    if (!pty || tcgetattr(vte()->pty_fd(pty), &mode) != 0) return false;
    if (mode.c_lflag & ICANON) return true;  // A program that does not.
    if (!waits()) return false;
    std::string shell;
    std::getline(std::ifstream("/proc/" + std::to_string(pid) + "/comm"), shell);
    return shell != "fish";
}

// True if the key is used up.
bool Window::Terminal::pick_key(const GdkEventKey *event, unsigned mods) {
    enum { None, Left, Right, Up, Down, Home, End } way = None;
    switch (event->keyval) {
    case GDK_KEY_Left: case GDK_KEY_KP_Left: way = Left; break;
    case GDK_KEY_Right: case GDK_KEY_KP_Right: way = Right; break;
    case GDK_KEY_Up: case GDK_KEY_KP_Up: way = Up; break;
    case GDK_KEY_Down: case GDK_KEY_KP_Down: way = Down; break;
    case GDK_KEY_Home: case GDK_KEY_KP_Home: way = Home; break;
    case GDK_KEY_End: case GDK_KEY_KP_End: way = End; break;
    default: break;
    }
    const bool word = mods == (GDK_SHIFT_MASK | GDK_CONTROL_MASK) && (way == Left || way == Right);
    if (way && (mods == GDK_SHIFT_MASK || word)) {
        if (!picks()) return false;
        const bool goes_on = picked();
        Cell here;
        cursor(here.column, here.row);
        if (!goes_on) pick = {.from = here, .to = here, .width = vte()->columns(view)};
        Cell first, last, to = pick.to;
        const bool known = command_ends(first, last), inside = known && first <= to && to <= last;
        const glong top = static_cast<glong>(gtk_adjustment_get_lower(scroll_of(view)));
        const glong bottom = known ? last.row : here.row;
        const auto left = [&] { if (!inside || to > first) to = left_of(to); };
        const auto right = [&] { if (to.row < bottom || (to.row == bottom && to.column < row_of(bottom).end)) to = right_of(to); };
        const auto before = [&] { return (inside && to <= first) || to <= Cell{top, 0} ? gunichar(0) : letter_at(left_of(to)); };
        if (way != Up && way != Down) pick.goal = -1;
        else if (pick.goal < 0) pick.goal = to.column;
        if (word && way == Left) {
            // By letters within the row, so that an end of a line is a stop.
            do left();
            while (to.column > 0 && before() && !(in_word(letter_at(to)) && !in_word(before())));
        } else if (word) {
            do right();
            while (letter_at(to) && !(in_word(before()) && !in_word(letter_at(to))));
        } else if (way == Left) {
            left();
        } else if (way == Right) {
            right();
        } else if (way == Home) {
            to = inside ? first : Cell{to.row, 0};
        } else if (way == End) {
            to = inside ? last : Cell{to.row, row_of(to.row).end};
        } else {
            to.row += way == Up ? -1 : 1;
            if (to.row < top) {
                to = {top, 0};
            } else if (to.row > bottom) {
                to = {bottom, row_of(bottom).end};
            } else {
                const Row row = row_of(to.row);
                to.column = 0;
                for (const auto &[at, letter] : row.letters)
                    if (at <= pick.goal) to.column = at;
                if (pick.goal >= row.end) to.column = row.end;
                if (inside && to.row == first.row) to = std::max(to, first);
            }
        }
        pick.to = to;
        if (to == pick.from) {
            pick.on = true;
            unpick();
        } else {
            pick.on = true;
            show_pick();
        }
        return true;
    }
    if (!picked()) return false;
    const guint key = event->keyval;
    if (key >= GDK_KEY_dead_grave && key <= GDK_KEY_dead_greek) return false;  // The letter for the accent is next.
    if (key == GDK_KEY_Escape && !mods) return unpick(), true;
    const bool plain = !(mods & ~GDK_SHIFT_MASK);
    if (plain && (key == GDK_KEY_BackSpace || key == GDK_KEY_Delete || key == GDK_KEY_KP_Delete) && erase_pick()) return true;
    if (plain && g_unichar_isprint(gdk_keyval_to_unicode(key)) && erase_pick()) return false;  // The key itself follows.
    if (!mods && (way == Left || way == Right)) {
        // To that end of it, as in a text.
        const auto [a, b] = std::minmax(pick.from, pick.to);
        const int n = letters_between(a, b);
        const bool there = pick.from == (way == Left ? a : b);
        if (n > 0) {
            unpick();
            const std::string keys = there ? "" : times(way == Left ? "\x1b[D" : "\x1b[C", n);
            if (!keys.empty()) vte()->feed(view, keys.data(), static_cast<gssize>(keys.size()));
            return true;
        }
    }
    unpick();
    return false;
}

}  // namespace stc
