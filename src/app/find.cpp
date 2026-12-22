#include "app/window.hpp"
#include "io/encoding.hpp"
#include "project/scan.hpp"

#include <algorithm>
#include <cstdio>
#include <utility>

namespace stc {
namespace {
constexpr int indicator = find_indicator;
constexpr sptr_t highlight_limit = 8 * 1024 * 1024;

GtkWidget *toggle(GtkWidget *box, const char *text, const char *tip) {
    auto *b = gtk_toggle_button_new_with_label(text);
    gtk_widget_set_tooltip_text(b, tip);
    gtk_widget_set_focus_on_click(b, false);
    gtk_box_pack_start(GTK_BOX(box), b, false, false, 0);
    return b;
}

GtkWidget *button(GtkWidget *box, const char *text, const char *tip, GCallback fn, gpointer data) {
    auto *b = gtk_button_new_with_label(text);
    gtk_widget_set_tooltip_text(b, tip);
    gtk_widget_set_focus_on_click(b, false);
    g_signal_connect_swapped(b, "clicked", fn, data);
    gtk_box_pack_start(GTK_BOX(box), b, false, false, 0);
    return b;
}

std::string entry_text(GtkWidget *entry) {
    return gtk_entry_get_text(GTK_ENTRY(entry));
}
}  // namespace

void Window::build_find_bar() {
    find_bar = gtk_box_new(GTK_ORIENTATION_VERTICAL, 5);
    gtk_widget_set_name(find_bar, "findbar");
    auto *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 5);
    gtk_box_pack_start(GTK_BOX(find_bar), row, false, false, 0);
    case_toggle = toggle(row, "Aa", "Match case");
    regex_toggle = toggle(row, ".*", "Regular expression (ECMAScript)");
    word_toggle = toggle(row, "\\b", "Whole words");
    find_entry = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(find_entry), "Find");
    gtk_box_pack_start(GTK_BOX(row), find_entry, true, true, 0);
    find_count = gtk_label_new("");
    gtk_widget_set_name(find_count, "findcount");
    gtk_box_pack_start(GTK_BOX(row), find_count, false, false, 0);
    button(row, "Previous", "Find previous  ·  Shift+Enter",
           callback([](Window *w) { w->find_step(false); }), this);
    button(row, "Next", "Find next  ·  Enter", callback([](Window *w) { w->find_step(true); }), this);
    button(row, "All", "Select all matches  ·  Alt+Enter", callback([](Window *w) { w->find_all(); }), this);

    replace_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 5);
    gtk_box_pack_start(GTK_BOX(find_bar), replace_row, false, false, 0);
    replace_entry = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(replace_entry), "Replace");
    gtk_box_pack_start(GTK_BOX(replace_row), replace_entry, true, true, 0);
    button(replace_row, "Replace", "Replace and find next  ·  Enter",
           callback([](Window *w) { w->replace_one(); }), this);
    button(replace_row, "Replace All", "Replace every match  ·  Ctrl+Alt+Enter",
           callback([](Window *w) { w->replace_all(); }), this);

    auto refind = callback([](GtkWidget *, Window *w) { w->find_incremental(); });
    g_signal_connect(find_entry, "changed", refind, this);
    for (auto *t : {case_toggle, regex_toggle, word_toggle}) g_signal_connect(t, "toggled", refind, this);
    auto keys = callback([](GtkWidget *entry, GdkEventKey *ev, Window *w) -> gboolean {
        const auto mods = ev->state & gtk_accelerator_get_default_mod_mask();
        if ((ev->keyval == GDK_KEY_Tab || ev->keyval == GDK_KEY_ISO_Left_Tab)
            && gtk_widget_get_visible(w->replace_row)) {
            // Like Sublime, Tab moves between the two fields only.
            gtk_widget_grab_focus(entry == w->find_entry ? w->replace_entry : w->find_entry);
            return true;
        }
        if (ev->keyval != GDK_KEY_Return && ev->keyval != GDK_KEY_KP_Enter) return false;
        if (mods == (GDK_CONTROL_MASK | GDK_MOD1_MASK)) w->replace_all();
        else if (mods == GDK_MOD1_MASK) w->find_all();
        else if (entry == w->replace_entry) w->replace_one();
        else w->find_step(!(mods & GDK_SHIFT_MASK));
        return true;
    });
    g_signal_connect(find_entry, "key-press-event", keys, this);
    g_signal_connect(replace_entry, "key-press-event", keys, this);
    gtk_box_pack_start(GTK_BOX(body_box), find_bar, false, false, 0);
    gtk_box_reorder_child(GTK_BOX(body_box), find_bar, 1);
    gtk_widget_set_no_show_all(find_bar, true);
}

void Window::show_find(bool replace) {
    ensure_find();
    Group &g = current();
    const std::string selection = g.view->edit.selected();
    find_origin = g.view->edit.send(SCI_GETSELECTIONSTART);
    if (!selection.empty() && selection.find_first_of("\r\n") == std::string::npos) {
        if (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(regex_toggle))) {
            char *escaped = g_regex_escape_string(selection.c_str(), -1);
            gtk_entry_set_text(GTK_ENTRY(find_entry), escaped);
            g_free(escaped);
        } else {
            gtk_entry_set_text(GTK_ENTRY(find_entry), selection.c_str());
        }
    }
    gtk_widget_set_no_show_all(find_bar, false);
    gtk_widget_show_all(find_bar);
    gtk_widget_set_visible(replace_row, replace);
    gtk_widget_grab_focus(find_entry);
    mark_words(g);
    highlight_matches();
}

void Window::hide_find() {
    if (!find_bar) return;
    gtk_widget_hide(find_bar);
    for (auto &g : groups) clear_highlights(*g);
    gtk_widget_grab_focus(current().view->edit.widget);
    mark_words(current());
}

void Window::clear_highlights(Group &g) {
    if (!g.shown) return;
    g.view->edit.send(SCI_SETINDICATORCURRENT, indicator);
    g.view->edit.send(SCI_INDICATORCLEARRANGE, 0, g.view->edit.send(SCI_GETLENGTH));
}

int Window::search_flags() {
    int flags = 0;
    if (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(case_toggle))) flags |= SCFIND_MATCHCASE;
    if (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(word_toggle))) flags |= SCFIND_WHOLEWORD;
    if (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(regex_toggle))) flags |= SCFIND_REGEXP | SCFIND_CXX11REGEX;
    return flags;
}

namespace {
// The same for plain ASCII text in large files, which Scintilla goes through a
// character at a time: seconds in the largest ones, at every key typed in the
// find bar. The few other letters that fold to ASCII, such as the Kelvin sign,
// are not found this way.
constexpr sptr_t kFastFrom = 4 << 20;

sptr_t fast_search(Editor &e, const std::string &pattern, int flags, sptr_t from, sptr_t to) {
    const bool forward = from <= to, fold = !(flags & SCFIND_MATCHCASE);
    const sptr_t size = static_cast<sptr_t>(pattern.size()), gap = e.send(SCI_GETGAPPOSITION);
    // The text lies in two parts; a match may also cross from one to the other.
    auto part = [&](sptr_t a, sptr_t z) -> sptr_t {
        if (z - a < size) return -1;
        const auto *text = reinterpret_cast<const char *>(e.send(SCI_GETRANGEPOINTER, a, z - a));
        const size_t at = find_ascii({text, static_cast<size_t>(z - a)}, pattern, fold, !forward);
        return at == std::string_view::npos ? -1 : a + static_cast<sptr_t>(at);
    };
    auto across = [&](sptr_t a, sptr_t z) -> sptr_t {
        a = std::max(a, gap - size + 1);
        z = std::min(z, gap + size - 1);
        if (z - a < size) return -1;
        std::string text;
        for (sptr_t p = a; p < z; ++p) text += static_cast<char>(e.send(SCI_GETCHARAT, p));
        const size_t at = find_ascii(text, pattern, fold, !forward);
        return at == std::string_view::npos ? -1 : a + static_cast<sptr_t>(at);
    };
    sptr_t low = std::min(from, to), high = std::max(from, to);
    for (;;) {
        sptr_t found;
        if (gap <= low || gap >= high) {
            found = part(low, high);
        } else {
            found = forward ? part(low, gap) : part(gap, high);
            if (found < 0) found = across(low, high);
            if (found < 0) found = forward ? part(gap, high) : part(low, gap);
        }
        if (found < 0) return -1;
        if (!(flags & SCFIND_WHOLEWORD) || e.send(SCI_ISRANGEWORD, found, found + size)) {
            e.send(SCI_SETTARGETRANGE, found, found + size);
            return found;
        }
        if (forward) low = found + 1;
        else high = found + size - 1;
    }
}

// Searches [from, to) forward or [to, from) backward. Returns -1 on no match,
// -2 for an invalid pattern.
sptr_t search(Editor &e, const std::string &pattern, int flags, sptr_t from, sptr_t to) {
    e.send(SCI_SETSEARCHFLAGS, flags);
    e.send(SCI_SETTARGETRANGE, from, to);
    if (std::abs(to - from) > kFastFrom && !(flags & SCFIND_REGEXP) && is_ascii(pattern))
        return fast_search(e, pattern, flags, from, to);
    return e.send(SCI_SEARCHINTARGET, pattern.size(), pattern.c_str());
}
}  // namespace

bool Window::find_step(bool forward, bool from_selection_start) {
    ensure_find();
    Group &g = current();
    const std::string pattern = entry_text(find_entry);
    if (pattern.empty() || !g.shown) {
        if (pattern.empty()) show_find(false);
        return false;
    }
    Editor &e = g.view->edit;
    const int flags = search_flags();
    const sptr_t length = e.send(SCI_GETLENGTH);
    const sptr_t start = e.send(SCI_GETSELECTIONSTART), end = e.send(SCI_GETSELECTIONEND);
    sptr_t found;
    if (forward) {
        const sptr_t from = from_selection_start ? start : end;
        found = search(e, pattern, flags, from, length);
        if (found == -1) found = search(e, pattern, flags, 0, from);
    } else {
        found = search(e, pattern, flags, start, 0);
        if (found == -1) found = search(e, pattern, flags, length, start);
    }
    if (found == -2) {
        gtk_label_set_text(GTK_LABEL(find_count), "Invalid pattern");
        return false;
    }
    if (found < 0) {
        gtk_label_set_text(GTK_LABEL(find_count), "No matches");
        return false;
    }
    const sptr_t match_end = e.send(SCI_GETTARGETEND);
    e.send(SCI_SETSELECTION, match_end, found);
    e.send(SCI_SCROLLRANGE, found, match_end);
    highlight_matches();
    return true;
}

void Window::find_incremental() {
    Group &g = current();
    if (!g.shown) return;
    g.view->edit.send(SCI_SETEMPTYSELECTION, find_origin);
    if (entry_text(find_entry).empty()) {
        clear_highlights(g);
        gtk_label_set_text(GTK_LABEL(find_count), "");
        return;
    }
    if (!find_step(true, true)) clear_highlights(g);
}

void Window::highlight_matches() {
    if (highlight_timer) g_source_remove(highlight_timer);
    highlight_timer = g_timeout_add(40, [](gpointer data) -> gboolean {
        auto *w = static_cast<Window *>(data);
        w->highlight_timer = 0;
        Group &g = w->current();
        if (!g.shown || !gtk_widget_get_visible(w->find_bar)) return G_SOURCE_REMOVE;
        Editor &e = g.view->edit;
        const std::string pattern = entry_text(w->find_entry);
        w->clear_highlights(g);
        w->mark_words(g);
        const sptr_t length = e.send(SCI_GETLENGTH);
        if (pattern.empty()) return G_SOURCE_REMOVE;
        if (length > highlight_limit) {
            gtk_label_set_text(GTK_LABEL(w->find_count), "Large file · counts off");
            return G_SOURCE_REMOVE;
        }
        const int flags = w->search_flags();
        const sptr_t selection = e.send(SCI_GETSELECTIONSTART);
        const gint64 deadline = g_get_monotonic_time() + 30000;
        e.send(SCI_SETINDICATORCURRENT, indicator);
        sptr_t pos = 0, count = 0, current = 0;
        bool partial = false;
        while (pos <= length) {
            const sptr_t found = search(e, pattern, flags, pos, length);
            if (found < 0) break;
            const sptr_t end = e.send(SCI_GETTARGETEND);
            ++count;
            if (found == selection) current = count;
            if (end > found) e.send(SCI_INDICATORFILLRANGE, found, end - found);
            pos = end > found ? end : e.send(SCI_POSITIONAFTER, found);
            if (end == found && pos == found) break;
            if (count >= 100000 || g_get_monotonic_time() > deadline) {
                partial = true;
                break;
            }
        }
        std::string text = !count ? "No matches"
            : (current ? std::to_string(current) + " of " : std::string()) + std::to_string(count)
                + (partial ? "+" : "") + (count == 1 ? " match" : " matches");
        gtk_label_set_text(GTK_LABEL(w->find_count), text.c_str());
        return G_SOURCE_REMOVE;
    }, this);
}

void Window::replace_one() {
    Group &g = current();
    Buffer *b = g.shown;
    const std::string pattern = entry_text(find_entry);
    if (!b || b->preview || b->repl || pattern.empty()) return;
    Editor &e = g.view->edit;
    const sptr_t start = e.send(SCI_GETSELECTIONSTART), end = e.send(SCI_GETSELECTIONEND);
    const int flags = search_flags();
    if (search(e, pattern, flags, start, end) == start && e.send(SCI_GETTARGETEND) == end) {
        const std::string replacement = entry_text(replace_entry);
        const bool regex = flags & SCFIND_REGEXP;
        const sptr_t length = e.send(regex ? SCI_REPLACETARGETRE : SCI_REPLACETARGET, replacement.size(),
                                     replacement.c_str());
        e.send(SCI_SETEMPTYSELECTION, start + length);
    }
    find_step(true);
}

void Window::replace_all() {
    ensure_find();
    Group &g = current();
    Buffer *b = g.shown;
    const std::string pattern = entry_text(find_entry);
    if (!b || b->preview || b->repl || pattern.empty()) return;
    Editor &e = g.view->edit;
    const std::string replacement = entry_text(replace_entry);
    const int flags = search_flags();
    const bool regex = flags & SCFIND_REGEXP;
    size_t count = 0;
    sptr_t pos = 0;
    e.send(SCI_BEGINUNDOACTION);
    for (;;) {
        const sptr_t length = e.send(SCI_GETLENGTH);
        if (pos > length) break;
        const sptr_t found = search(e, pattern, flags, pos, length);
        if (found < 0) break;
        const bool empty = e.send(SCI_GETTARGETEND) == found;
        e.send(regex ? SCI_REPLACETARGETRE : SCI_REPLACETARGET, replacement.size(), replacement.c_str());
        pos = e.send(SCI_GETTARGETEND);
        ++count;
        if (empty) {
            if (pos >= e.send(SCI_GETLENGTH)) break;
            pos = e.send(SCI_POSITIONAFTER, pos);
        }
    }
    e.send(SCI_ENDUNDOACTION);
    message("Replaced " + std::to_string(count) + (count == 1 ? " match." : " matches."));
    highlight_matches();
}

void Window::find_all() {
    ensure_find();
    Group &g = current();
    const std::string pattern = entry_text(find_entry);
    if (!g.shown || pattern.empty()) return;
    Editor &e = g.view->edit;
    const int flags = search_flags();
    const sptr_t length = e.send(SCI_GETLENGTH);
    sptr_t pos = 0, count = 0;
    while (pos <= length) {
        const sptr_t found = search(e, pattern, flags, pos, length);
        if (found < 0) break;
        const sptr_t end = e.send(SCI_GETTARGETEND);
        if (end == found) {
            pos = e.send(SCI_POSITIONAFTER, found);
            if (pos == found) break;
            continue;
        }
        if (count++ == 0) e.send(SCI_SETSELECTION, end, found);
        else e.send(SCI_ADDSELECTION, end, found);
        pos = end;
    }
    if (count) {
        hide_find();
        e.send(SCI_SCROLLCARET);
        message(std::to_string(count) + " selections");
    }
}

void Window::find_under() {
    ensure_find();
    Group &g = current();
    std::string selection = g.view->edit.selected();
    if (selection.empty()) {
        const sptr_t pos = g.view->edit.send(SCI_GETCURRENTPOS);
        const sptr_t a = g.view->edit.send(SCI_WORDSTARTPOSITION, pos, 1), b = g.view->edit.send(SCI_WORDENDPOSITION, pos, 1);
        if (b <= a) return;
        g.view->edit.send(SCI_SETSELECTION, b, a);
        selection = g.view->edit.selected();
    }
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(regex_toggle), false);
    g_signal_handlers_block_matched(find_entry, G_SIGNAL_MATCH_DATA, 0, 0, nullptr, nullptr, this);
    gtk_entry_set_text(GTK_ENTRY(find_entry), selection.c_str());
    g_signal_handlers_unblock_matched(find_entry, G_SIGNAL_MATCH_DATA, 0, 0, nullptr, nullptr, this);
    find_step(true);
}

// ── The selected word ───────────────────────────────────────────────────

bool Window::find_showing() const {
    return find_bar && gtk_widget_get_visible(find_bar) && *gtk_entry_get_text(GTK_ENTRY(find_entry));
}

void Window::clear_words() {
    if (word_idle) g_source_remove(std::exchange(word_idle, 0));
    if (!word_marks.serial) return;
    const uint64_t serial = std::exchange(word_marks, {}).serial;
    for (auto &b : buffers)
        if (b->serial == serial && b->ready && b->doc)
            with_doc(b.get(), [](Editor &e) {
                e.send(SCI_SETINDICATORCURRENT, word_indicator);
                e.send(SCI_INDICATORCLEARRANGE, 0, e.send(SCI_GETLENGTH));
            });
}

// Selecting a whole word, as a double click does, marks every place where it
// appears. The find bar's matches come first: while it shows any, words are
// not marked.
void Window::mark_words(Group &g) {
    Editor &e = g.view->edit;
    Buffer *b = g.shown;
    std::string word;
    if (b && b->ready && !b->results && !b->reduced && !e.send(SCI_GETSELECTIONEMPTY) && !find_showing()) {
        const sptr_t main = e.send(SCI_GETMAINSELECTION);
        const sptr_t a = e.send(SCI_GETSELECTIONNSTART, main), z = e.send(SCI_GETSELECTIONNEND, main);
        if (z > a && z - a <= 200 && e.send(SCI_ISRANGEWORD, a, z) && e.send(SCI_WORDENDPOSITION, a, 1) == z)
            word.assign(reinterpret_cast<const char *>(e.send(SCI_GETRANGEPOINTER, a, z - a)), static_cast<size_t>(z - a));
    }
    if (word.empty()) {
        if (word_marks.serial) clear_words();
        return;
    }
    if (word_marks.serial == b->serial && word_marks.word == word && word_marks.revision == b->revision) return;
    clear_words();
    word_marks = {b->serial, b->revision, std::move(word), 0, 0};
    word_idle = g_idle_add_full(G_PRIORITY_DEFAULT_IDLE, [](gpointer data) -> gboolean {
        auto *w = static_cast<Window *>(data);
        WordMarks &m = w->word_marks;
        Buffer *b = nullptr;
        for (auto &other : w->buffers)
            if (other->serial == m.serial) b = other.get();
        if (!b || b->revision != m.revision) {
            w->word_idle = 0;
            return G_SOURCE_REMOVE;
        }
        bool done = false;
        w->with_doc(b, [&](Editor &e) {
            const sptr_t length = e.send(SCI_GETLENGTH);
            const gint64 until = g_get_monotonic_time() + 5000;
            e.send(SCI_SETINDICATORCURRENT, word_indicator);
            while (!done && g_get_monotonic_time() < until) {
                const sptr_t part = std::min(length, m.at + (256 << 10));
                const sptr_t found = search(e, m.word, SCFIND_MATCHCASE | SCFIND_WHOLEWORD, m.at, part);
                if (found >= 0) {
                    m.at = e.send(SCI_GETTARGETEND);
                    e.send(SCI_INDICATORFILLRANGE, found, m.at - found);
                    done = ++m.count >= 50000;
                } else if (part >= length) {
                    done = true;
                } else {
                    m.at = std::max(m.at + 1, part - static_cast<sptr_t>(m.word.size()));  // It may cross the part's end.
                }
            }
        });
        if (!done) return G_SOURCE_CONTINUE;
        w->word_idle = 0;
        if (w->trace) std::fprintf(stderr, "word marks %s: %ld\n", m.word.c_str(), long(m.count));
        return G_SOURCE_REMOVE;
    }, this, nullptr);
}

}  // namespace stc
