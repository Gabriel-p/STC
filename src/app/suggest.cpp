// Suggests the rest of a command in a terminal: the last one that began the
// same way, in faint letters after the cursor. Right or End types it.
//
// The shell knows nothing of this. When it waits for a command, which the
// terminal's mode tells, the first key marks where the command starts, and what
// is on the screen from there to the cursor is what was typed, however it got
// there: by completion, from the shell's own history or by editing.
#include "app/terminal.hpp"
#include "theme.hpp"

#include <glib/gstdio.h>
#include <termios.h>

#include <algorithm>
#include <cstdio>

namespace stc {
namespace {
constexpr glong kLookBack = 40;  // Rows above the cursor where the command may start.

std::string trimmed(std::string s) {
    while (!s.empty() && (s.back() == ' ' || s.back() == '\n')) s.pop_back();
    return s;
}

std::string bare(std::string s) {
    s = trimmed(std::move(s));
    return s.erase(0, std::min(s.find_first_not_of(' '), s.size()));
}

int cells(const std::string &s) {
    int n = 0;
    for (const char *p = s.c_str(); *p; p = g_utf8_next_char(p)) {
        const gunichar c = g_utf8_get_char(p);
        n += g_unichar_iszerowidth(c) ? 0 : g_unichar_iswide(c) ? 2 : 1;
    }
    return n;
}

// The history that the user's shell keeps where shells do, unless it is told otherwise.
fs::path shell_history() {
    if (const char *named = g_getenv("HISTFILE"); named && *named) return named;
    const fs::path home = g_get_home_dir();
    const fs::path shell = g_getenv("SHELL") ? fs::path(g_getenv("SHELL")).filename() : fs::path();
    if (shell == "bash") return home / ".bash_history";
    if (shell != "zsh") return {};
    const char *dir = g_getenv("ZDOTDIR");
    for (const char *name : {".zsh_history", ".zhistory", ".histfile"}) {
        const fs::path file = (dir && *dir ? fs::path(dir) : home) / name;
        std::error_code ec;
        if (fs::is_regular_file(file, ec)) return file;
    }
    return {};
}

// "cd" to a folder that is not there is no help.
bool leads_somewhere(const std::string &command, const fs::path &from) {
    if (!command.starts_with("cd ")) return true;
    std::string to = command.substr(3);
    if (to.empty() || to == "-" || to.find_first_of(" \t'\"\\$`*?[{;&|") != std::string::npos) return true;
    if (to == "~" || to.starts_with("~/")) to = g_get_home_dir() + to.substr(1);
    else if (to[0] == '~') return true;
    std::error_code ec;
    return fs::is_directory(from / to, ec);
}
}  // namespace

void Window::load_commands() {
    if (commands_loaded || !settings.terminal_suggest) return;
    commands_loaded = true;
    const gint64 began = g_get_monotonic_time();
    remembered.load(state_dir / "terminal-commands", shell_history());
    if (trace) std::fprintf(stderr, "terminal commands known=%zu us=%ld\n", remembered.size(), long(g_get_monotonic_time() - began));
}

void Window::forget_commands() {
    if (!confirm("Forget the commands typed in STC's terminals?",
                 "STC no longer suggests them. The history that your shell keeps is not changed.", "_Forget")) return;
    if (!commands_loaded) remembered.load(state_dir / "terminal-commands", {});
    commands_loaded = false;
    const bool gone = remembered.forget();
    load_commands();
    for (auto &t : terminals) t->set_ghost("");
    message(gone ? "The commands typed in STC's terminals are forgotten." : "Could not delete " + home_path(state_dir / "terminal-commands") + ".");
}

void Window::Terminal::watch_line() {
    win->load_commands();
    g_signal_connect(view, "commit", callback([](GtkWidget *, const char *keys, guint size, Terminal *t) {
        t->sent({keys, size});
    }), this);
    for (const char *signal : {"contents-changed", "cursor-moved"})
        g_signal_connect(view, signal, callback([](GtkWidget *, Terminal *t) { t->changed(); }), this);
    g_signal_connect_after(view, "draw", callback([](GtkWidget *, cairo_t *cr, Terminal *t) -> gboolean {
        t->draw_ghost(cr);
        return false;
    }), this);
}

// Shells take the terminal out of its line mode while they edit a command, and
// put it back before they run one or read a password.
bool Window::Terminal::waits() const {
    gpointer pty = pid ? vte()->pty(view) : nullptr;
    if (!pty) return false;
    const int fd = vte()->pty_fd(pty);
    struct termios mode {};
    return tcgetpgrp(fd) == pid && tcgetattr(fd, &mode) == 0 && !(mode.c_lflag & ICANON);
}

std::string Window::Terminal::text(glong row, glong column, glong end_row, glong end_column) const {
    char *got = vte()->text_range(view, row, column, end_row, end_column, nullptr, nullptr, nullptr);
    const std::string out = got ? got : "";
    g_free(got);
    return out;
}

void Window::Terminal::cursor(glong &column, glong &row) const { vte()->cursor_at(view, &column, &row); }

// The row where the command starts now. It moves when the shell clears the
// screen or lists what a word may become. `above`: once it was entered, so the
// cursor is below it.
bool Window::Terminal::find_line(bool above) {
    glong column = 0, row = 0;
    cursor(column, row);
    if (!line.prompt.empty())
        for (glong at = above ? row - 1 : row; at >= std::max(above ? line.row : 0, row - kLookBack); --at)
            if (text(at, 0, at, line.column) == line.prompt) {
                line.row = at;
                return true;
            }
    return line.row <= (above ? row - 1 : row) && text(line.row, 0, line.row, line.column) == line.prompt;
}

void Window::Terminal::start_line(glong row, glong column) {
    line.row = row;
    line.column = column;
    line.prompt = text(row, 0, row, column);
    line.on = true;
    line.checked = unsure = false;
}

// For keys that came before the prompt: the shell shows them after it, so the
// row ends with them.
bool Window::Terminal::recover_line() {
    if (!letters || keys.empty() || !waits()) return false;
    glong column = 0, row = 0;
    cursor(column, row);
    const glong start = column - cells(keys);
    if (start <= 0 || text(row, start, row, column) != keys) return false;
    line.right.clear();
    start_line(row, start);
    return true;
}

// Keys on their way to the shell or its program.
void Window::Terminal::sent(std::string_view more) {
    if (more.empty()) return;
    win->load_commands();  // The setting may have changed since.
    // Answers of the terminal itself: its place, its kind, and whether it has the focus.
    if (more.starts_with("\x1b[") && more.size() > 2 && std::string_view("RcnIOMmty").find(more.back()) != std::string_view::npos) return;
    if (more.starts_with("\x1b]") || more.starts_with("\x1bP")) return;
    if (entered) read_entered();
    settled = false;
    const std::string had = letters ? keys : "";
    const size_t end = more.find_last_of("\r\n\x03\x04");
    const bool plain = std::none_of(more.begin(), more.end(), [](char c) { return static_cast<unsigned char>(c) < ' ' || c == 0x7f; });
    if (end != std::string_view::npos) keys.clear(), letters = true;
    else if (plain && letters) keys += more;
    else letters = false;
    if (!waits()) {
        // A program that takes each key has it. One that does not leaves it to the shell.
        gpointer pty = pid ? vte()->pty(view) : nullptr;
        struct termios mode {};
        if (!pty || tcgetattr(vte()->pty_fd(pty), &mode) != 0 || !(mode.c_lflag & ICANON)) {
            keys.clear();
            letters = true;
        } else {
            unsure = end == std::string_view::npos || end + 1 < more.size();
        }
        return;
    }
    if (end != std::string_view::npos) {
        // Only Enter by itself: a paste may have several lines.
        const bool enter = more == "\r" || more == "\n";
        if (enter && !line.on && !entered && !had.empty()) {
            keys = had;
            recover_line();
            keys.clear();
        }
        if (enter && line.on) {
            entered = true;
            entered_keys = had;
            find_folder();
            typed_in = folder.string();
        } else {
            line.on = entered = false;
        }
        unsure = false;
        return set_ghost("");
    }
    if (entered) unsure = true;  // The line before is still being taken.
    if (line.on || unsure) return;
    glong column = 0, row = 0;
    cursor(column, row);
    line.right = bare(text(row, column, row, vte()->columns(view)));
    start_line(row, column);
    typed.clear();
}

void Window::Terminal::changed() {
    if (entered) read_entered();
    if (!entered && (line.on || (unsure && recover_line()))) suggest();
}

// After Enter the cursor is below the command, which is now complete: no key is
// still on its way, and nothing is suggested by the shell itself.
void Window::Terminal::read_entered() {
    glong column = 0, row = 0;
    cursor(column, row);
    std::string command;
    if (find_line(true)) {
        command = text(line.row, line.column, row, column);
        command = trimmed(command.substr(0, command.find('\n')));
        if (!line.right.empty() && command.ends_with(line.right)) command = trimmed(command.substr(0, command.size() - line.right.size()));
    } else if (row <= line.row && (waits() || (!settled && entered_keys.empty()))) {
        return;  // Not yet, or the shell shows the line again before it runs it.
    } else {
        command = trimmed(settled ? typed : entered_keys);  // The program cleared the screen already.
    }
    // What was typed letter by letter is known, and has to be there.
    if (const std::string known = trimmed(entered_keys); !known.empty()) {
        if (entered_keys.front() == ' ') command.clear();
        else if (command.find(known) != std::string::npos) command = known;
        else if (!line.checked) command.clear();
    }
    if (!command.empty() && win->settings.terminal_suggest) {
        const size_t before = win->remembered.size();
        win->remembered.add(command, typed_in);
        if (win->trace) std::fprintf(stderr, "terminal command %s in %s%s\n", command.c_str(), typed_in.c_str(), win->remembered.size() > before ? "" : " not kept");
    }
    entered = line.on = false;
}

void Window::Terminal::suggest() {
    glong column = 0, row = 0;
    cursor(column, row);
    if (!waits()) return set_ghost("");
    const bool found = find_line(false);
    std::string now = found ? text(line.row, line.column, row, column) : "";
    // Spaces at the end may be missing from the text.
    if (found && row == line.row)
        for (glong have = cells(now); have < column - line.column; ++have) now += ' ';
    if (!line.checked && letters && (!found || !keys.starts_with(now))) {
        // The prompt came after the first key.
        line.on = false;
        unsure = true;
        set_ghost("");
        if (recover_line()) suggest();
        return;
    }
    if (!found || now.empty() || now.find('\n') != std::string::npos) return set_ghost("");
    line.checked = settled = true;
    typed = now;
    if (!win->settings.terminal_suggest) return set_ghost("");  // Where the command starts is of use without it.
    // Only at the end of the line, and not over what the shell shows there.
    const glong width = vte()->columns(view);
    const std::string rest = trimmed(text(row, column, row, width));
    room = static_cast<int>(width - column);
    if (!rest.empty()) {
        if (line.right != bare(rest)) return set_ghost("");
        room = static_cast<int>(rest.find_first_not_of(' ')) - 1;
    }
    find_folder();
    const std::string whole = win->remembered.suggest(now, folder.string(), [this](const std::string &c) { return leads_somewhere(c, folder); });
    set_ghost(whole.empty() || room < 1 ? "" : whole.substr(now.size()));
}

void Window::Terminal::set_ghost(const std::string &rest) {
    if (ghost == rest) return;
    ghost = rest;
    gtk_widget_queue_draw(view);
    if (win->trace) std::fprintf(stderr, "terminal suggests [%s]\n", ghost.c_str());
}

bool Window::Terminal::take(bool word) {
    std::string part = ghost;
    if (word) {
        const size_t start = part.find_first_not_of(' ');
        const size_t end = start == std::string::npos ? start : part.find_first_of(" /", start + 1);
        if (end != std::string::npos) part.resize(part[end] == '/' ? end + 1 : end);
    }
    vte()->feed(view, part.data(), static_cast<gssize>(part.size()));
    return true;
}

void Window::Terminal::draw_ghost(cairo_t *cr) {
    if (ghost.empty() || !line.on || pick.on) return;
    glong column = 0, row = 0;
    cursor(column, row);
    const glong wide = vte()->cell_width(view), high = vte()->cell_height(view);
    GtkBorder edge{};
    auto *style = gtk_widget_get_style_context(view);
    gtk_style_context_get_padding(style, gtk_style_context_get_state(style), &edge);
    const double top = edge.top + (double(row) - gtk_adjustment_get_value(gtk_scrollable_get_vadjustment(GTK_SCROLLABLE(view)))) * double(high);
    const theme::Palette &c = theme::now;
    const auto colour = [cr](unsigned front, unsigned back, double part) {
        const auto one = [&](int shift) { return ((front >> shift & 255) * part + (back >> shift & 255) * (1 - part)) / 255; };
        cairo_set_source_rgb(cr, one(16), one(8), one(0));
    };
    PangoLayout *layout = gtk_widget_create_pango_layout(view, nullptr);
    pango_layout_set_font_description(layout, vte()->font_of(view));
    const int total = cells(ghost);
    int at = 0;
    for (const char *p = ghost.c_str(); *p; p = g_utf8_next_char(p)) {
        const gunichar ch = g_utf8_get_char(p);
        const int size = g_unichar_iswide(ch) ? 2 : 1;
        if (at + size > room) break;
        // The last cell says that there is more.
        const bool cut = total > room && at + size >= room;
        if (cut) pango_layout_set_text(layout, "…", -1);
        else pango_layout_set_text(layout, p, static_cast<int>(g_utf8_next_char(p) - p));
        // The cursor is over the first letter.
        colour(c.page.text, c.page.back, at ? 0.45 : 0.6);
        cairo_move_to(cr, edge.left + double(column + at) * double(wide), top);
        pango_cairo_show_layout(cr, layout);
        if (cut) break;
        at += size;
    }
    g_object_unref(layout);
}

}  // namespace stc
