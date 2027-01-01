#include "app/window.hpp"
#include "editor/highlight.hpp"
#include "io/encoding.hpp"
#include "project/pattern.hpp"
#include "project/scan.hpp"

#include <algorithm>
#include <cstdio>
#include <memory>
#include <utility>

namespace stc {
namespace {
constexpr int indicator = find_indicator;
constexpr sptr_t highlight_limit = 64 * 1024 * 1024;
constexpr size_t kMostMarked = 1000000;  // Matches outlined and counted.
constexpr size_t kLongestField = 10000;  // Bytes that Ctrl+D puts in the field.
constexpr guint kTypedMs = 40, kEditedMs = 400;  // Rest before the matches are marked.
constexpr int kCountChars = 21;  // "1234 of 12345 matches".
constexpr int64_t kFirstUs = 30000, kSliceUs = 6000, kHardUs = 100000, kRepaintUs = 100000;
// Beside Scintilla's: a word on one side only of each end, as Editor::parted says.
constexpr int kParted = 1 << 30;
constexpr sptr_t kLongestWord = 200;
constexpr guint kNameRestMs = 150;
constexpr int kNameAnswerMs = 3000;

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
    regex_toggle = toggle(row, ".*", "Regular expression (PCRE)");
    word_toggle = toggle(row, "\\b", "Whole words");
    scope_toggle = toggle(row, "Selection", "Only in the selected text  ·  Alt+L");
    gtk_widget_set_can_focus(scope_toggle, false);  // Shift+Tab goes to the others as before.
    find_entry = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(find_entry), "Find");
    gtk_entry_set_width_chars(GTK_ENTRY(find_entry), 8);  // At least, in a narrow window.
    add_searched(find_entry, Searched::Find);
    gtk_box_pack_start(GTK_BOX(row), find_entry, true, true, 0);
    find_count = gtk_label_new("");
    gtk_widget_set_name(find_count, "findcount");
    // Always the same room, so that nothing beside it moves with the text.
    gtk_label_set_width_chars(GTK_LABEL(find_count), kCountChars);
    gtk_label_set_max_width_chars(GTK_LABEL(find_count), kCountChars);
    gtk_label_set_ellipsize(GTK_LABEL(find_count), PANGO_ELLIPSIZE_END);
    gtk_label_set_xalign(GTK_LABEL(find_count), 0);
    gtk_box_pack_start(GTK_BOX(row), find_count, false, false, 0);
    button(row, "Previous", "Find previous  ·  Shift+Enter",
           callback([](Window *w) { w->find_step(false); }), this);
    button(row, "Next", "Find next  ·  Enter", callback([](Window *w) { w->find_step(true); }), this);
    button(row, "All", "Select all matches  ·  Alt+Enter", callback([](Window *w) { w->find_all(); }), this);
    gtk_widget_set_name(button(row, "×", "Close  ·  Escape", callback([](Window *w) { w->hide_find(); }), this), "bar-close");

    replace_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 5);
    gtk_box_pack_start(GTK_BOX(find_bar), replace_row, false, false, 0);
    replace_entry = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(replace_entry), "Replace");
    add_searched(replace_entry, Searched::Replace);
    gtk_box_pack_start(GTK_BOX(replace_row), replace_entry, true, true, 0);
    button(replace_row, "Replace", "Replace and find next  ·  Enter",
           callback([](Window *w) { w->replace_one(); }), this);
    button(replace_row, "Replace All", "Replace every match  ·  Ctrl+Alt+Enter",
           callback([](Window *w) { w->replace_all(); }), this);

    auto refind = callback([](GtkWidget *, Window *w) { w->find_incremental(); });
    g_signal_connect(find_entry, "changed", refind, this);
    for (auto *t : {case_toggle, regex_toggle, word_toggle}) g_signal_connect(t, "toggled", refind, this);
    g_signal_connect(scope_toggle, "toggled", callback([](GtkWidget *, Window *w) { w->toggle_scope(); }), this);
    auto keys = callback([](GtkWidget *entry, GdkEventKey *ev, Window *w) -> gboolean {
        const auto mods = ev->state & gtk_accelerator_get_default_mod_mask();
        if ((ev->keyval == GDK_KEY_Tab || ev->keyval == GDK_KEY_ISO_Left_Tab)
            && gtk_widget_get_visible(w->replace_row)) {
            // Like Sublime, Tab moves between the two fields only.
            gtk_widget_grab_focus(entry == w->find_entry ? w->replace_entry : w->find_entry);
            return true;
        }
        if (mods == GDK_MOD1_MASK && gdk_keyval_to_lower(ev->keyval) == GDK_KEY_l) {
            w->toggle_scope();
            return true;
        }
        if (w->searched_key(entry, ev)) return true;
        if (ev->keyval != GDK_KEY_Return && ev->keyval != GDK_KEY_KP_Enter) return false;
        if (mods == (GDK_CONTROL_MASK | GDK_MOD1_MASK)) w->replace_all();
        else if (mods == GDK_MOD1_MASK) w->find_all();
        else if (entry == w->replace_entry) w->replace_one();
        else w->find_step(!(mods & GDK_SHIFT_MASK));
        return true;
    });
    g_signal_connect(find_entry, "key-press-event", keys, this);
    // Typing searches from where the caret is as the field gets the focus.
    g_signal_connect(find_entry, "focus-in-event", callback([](GtkWidget *, GdkEvent *, Window *w) -> gboolean {
        w->find_origin = w->current().view->edit.send(SCI_GETSELECTIONSTART);
        w->offer_scope();
        return false;
    }), this);
    g_signal_connect(replace_entry, "key-press-event", keys, this);
    gtk_box_pack_start(GTK_BOX(body_box), find_bar, false, false, 0);
    gtk_box_reorder_child(GTK_BOX(body_box), find_bar, 1);
    gtk_widget_set_no_show_all(find_bar, true);
}

void Window::show_find(bool replace) {
    ensure_find();
    hide_search();  // One of the two at a time.
    find_whole = false;
    Group &g = current();
    const std::string selection = g.view->edit.selected();
    offer_scope();
    if (g.shown && g.shown->scope_id && selection.find_first_of("\r\n") != std::string::npos)
        if (Editor::Spans parts = chosen_text(g); !parts.empty()) set_scope(g, std::move(parts));  // Other lines than before.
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
    find_tab = g.shown ? g.shown->serial : 0;
    gtk_widget_set_visible(replace_row, replace);
    gtk_widget_grab_focus(find_entry);
    mark_words(g);
    highlight_matches();
}

void Window::hide_find() {
    if (!find_bar) return;
    if (gtk_widget_get_visible(find_bar)) keep_searched(find_entry);
    gtk_widget_hide(find_bar);
    find_whole = false;
    clear_scopes();
    stop_scan();
    find_scan = {};
    for (auto &b : buffers)  // Also in tabs left while searching.
        if (b->gold.clear(); std::exchange(b->highlighted, false) && b->ready && b->doc)
            with_doc(b.get(), [](Editor &e) {
                for (const int each : {indicator, match_indicator, match_text_indicator}) {
                    e.send(SCI_SETINDICATORCURRENT, each);
                    e.send(SCI_INDICATORCLEARRANGE, 0, e.send(SCI_GETLENGTH));
                }
            });
    marks_changed();
    gtk_widget_grab_focus(current().view->edit.widget);
    mark_words(current());
}

void Window::clear_highlights(Group &g) {
    if (!g.shown) return;
    if (find_scan.serial == g.shown->serial) {
        stop_scan();
        find_scan = {};
    }
    g.view->edit.send(SCI_SETINDICATORCURRENT, indicator);
    g.view->edit.send(SCI_INDICATORCLEARRANGE, 0, g.view->edit.send(SCI_GETLENGTH));
    fill_selected(g, {});
    g.shown->highlighted = false;
    marks_changed();
}

// Fills the matches that are selected, in the order of the text, and no others.
void Window::fill_selected(Group &g, Editor::Spans spans) {
    Buffer *b = g.shown;
    if (!b || (spans == b->gold && (spans.empty() || b->gold_revision == b->revision))) return;
    Editor &e = g.view->edit;
    for (const int each : {match_indicator, match_text_indicator}) {
        e.send(SCI_SETINDICATORCURRENT, each);
        if (b->highlighted) e.send(SCI_INDICATORCLEARRANGE, 0, e.send(SCI_GETLENGTH));
        for (const auto &[from, to] : spans) e.send(SCI_INDICATORFILLRANGE, static_cast<uptr_t>(from), to - from);
    }
    if (!spans.empty()) b->highlighted = true;
    b->gold = std::move(spans);
    b->gold_revision = b->revision;
    marks_changed();
}

bool Window::scanned(const Buffer *b) const {
    return b && find_scan.serial == b->serial && find_scan.revision == b->revision;
}

// Those that Ctrl+D, Alt+F3 or the find bar selected. A match is filled only
// while it is selected.
void Window::check_selected(Group &g) {
    const Buffer *b = g.shown;
    if (!b || !b->highlighted) return;
    const Editor &e = g.view->edit;
    Editor::Spans spans;
    if (!e.send(SCI_GETSELECTIONEMPTY)) {
        spans = e.spans();
        std::sort(spans.begin(), spans.end());
        const bool listed = scanned(b);
        const auto &found = find_scan.found;
        const auto marked = [&](int each, const Editor::Span &s) {
            return e.send(SCI_INDICATORVALUEAT, static_cast<uptr_t>(each), s.first) && e.send(SCI_INDICATORSTART, static_cast<uptr_t>(each), s.first) == s.first &&
                   e.send(SCI_INDICATOREND, static_cast<uptr_t>(each), s.first) == s.second;
        };
        // Without a list of this text, or before the search came there, by what is marked in it.
        std::erase_if(spans, [&](const Editor::Span &s) {
            if (s.first == s.second) return true;
            if (listed && std::binary_search(found.begin(), found.end(), s)) return false;
            if (listed && (find_scan.done || s.first < find_scan.at)) return true;
            return !marked(match_indicator, s) && (listed || !marked(indicator, s));
        });
    }
    fill_selected(g, std::move(spans));
    if (listed_in(g)) show_count(g);
}

bool Window::listed_in(const Group &g) const {
    return g.index == focus && find_showing() && scanned(g.shown);
}

// "3 of 15 matches" while one of them is selected.
void Window::show_count(const Group &g) {
    const Editor &e = g.view->edit;
    const FindScan &s = find_scan;
    const size_t count = s.found.size();
    std::string text;
    if (count) {
        const Editor::Span at{e.send(SCI_GETSELECTIONSTART), e.send(SCI_GETSELECTIONEND)};
        auto it = std::lower_bound(s.found.begin(), s.found.end(), at);
        if (it == s.found.end() || *it != at) it = std::lower_bound(s.found.begin(), s.found.end(), Editor::Span{at.first, 0});
        const bool one = e.send(SCI_GETSELECTIONS) == 1 && it != s.found.end() && it->first == at.first;
        text = (one ? std::to_string(it - s.found.begin() + 1) + " of " : std::string()) + std::to_string(count) +
               (s.partial || !s.done ? "+" : "") + (count == 1 ? " match" : " matches");
    } else if (s.done) {
        text = s.why;
    }
    if (text != gtk_label_get_text(GTK_LABEL(find_count))) gtk_label_set_text(GTK_LABEL(find_count), text.c_str());
}

bool Window::match_case() const {
    return case_toggle && gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(case_toggle));
}

int Window::search_flags() {
    int flags = 0;
    if (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(case_toggle))) flags |= SCFIND_MATCHCASE;
    if (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(word_toggle))) flags |= SCFIND_WHOLEWORD;
    if (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(regex_toggle))) flags |= SCFIND_REGEXP;
    if (find_whole) flags |= flags & SCFIND_REGEXP ? SCFIND_WHOLEWORD : kParted;
    return flags;
}

namespace {
// Finds plain ASCII text in large files. Scintilla goes through them a
// character at a time, which takes seconds in the largest ones, at every key
// typed in the find bar. The few other letters that fold to ASCII, such as the
// Kelvin sign, are not found this way.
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

// How long to look, in µs. While something is typed a slow pattern is left
// sooner, as it may only be half of one.
constexpr int64_t kTyping = 250000, kAsked = 2000000;

enum : sptr_t { kNone = -1, kInvalid = -2, kTooHard = -3 };

const char *why_not(sptr_t found) {
    return found == kInvalid ? "Invalid pattern" : found == kTooHard ? "Pattern too slow" : "No matches";
}

// The last regular expression used, ready to search. Only for the UI thread.
struct Compiled {
    std::string text;
    int flags;
    Pattern pattern;
    Finder matcher;
    Compiled(const std::string &t, int f)
        : text(t), flags(f), pattern(t, true, f & SCFIND_MATCHCASE, f & SCFIND_WHOLEWORD), matcher(pattern, true) {}
};

Compiled &compiled(const std::string &text, int flags) {
    static std::unique_ptr<Compiled> last;
    if (!last || last->text != text || last->flags != flags) last = std::make_unique<Compiled>(text, flags);
    return *last;
}

// The text in one piece, until it changes. The gap in it moves to its start.
std::string_view whole_text(const Editor &e) {
    const sptr_t length = e.send(SCI_GETLENGTH);
    return length ? std::string_view(reinterpret_cast<const char *>(e.send(SCI_GETRANGEPOINTER, 0, length)), static_cast<size_t>(length))
                  : std::string_view();
}

// A match may go on after `to`: only what is there for good is one, and a
// part of it that would fit in the range is not.
sptr_t regex_search(Editor &e, const std::string &pattern, int flags, sptr_t from, sptr_t to, int64_t us, Finder::Empty empty) {
    Compiled &c = compiled(pattern, flags);
    if (!c.pattern.error().empty()) return kInvalid;
    const std::string_view text = whole_text(e);
    const auto result = from <= to ? c.matcher.first(text, static_cast<size_t>(from), {us}, empty, static_cast<size_t>(to))
                                   : c.matcher.last(text, static_cast<size_t>(from), {us});
    if (result == Finder::Result::TooHard) return kTooHard;
    const auto a = static_cast<sptr_t>(c.matcher.from()), z = static_cast<sptr_t>(c.matcher.to());
    if (result == Finder::Result::None || (from > to && a < to)) return kNone;
    e.send(SCI_SETTARGETRANGE, a, z);
    return a;
}

// Searches [from, to) forward or [to, from) backward. The match is the target.
// An empty match at `from` may be refused, when looking forward.
sptr_t search(Editor &e, const std::string &pattern, int flags, sptr_t from, sptr_t to, int64_t us = kAsked,
              Finder::Empty empty = Finder::Empty::Allowed) {
    if (flags & kParted) {
        const bool forward = from <= to;
        for (;;) {
            const sptr_t at = search(e, pattern, flags & ~kParted, from, to, us, empty);
            if (at < 0) return at;
            const sptr_t end = e.send(SCI_GETTARGETEND);
            if (e.parted(at) && e.parted(end)) {
                e.send(SCI_SETTARGETRANGE, at, end);
                return at;
            }
            from = forward ? e.send(SCI_POSITIONAFTER, at) : e.send(SCI_POSITIONBEFORE, end);
            if (forward ? from >= to : from <= to) return kNone;
        }
    }
    if (flags & SCFIND_REGEXP) return regex_search(e, pattern, flags, from, to, us, empty);
    if (std::abs(to - from) > kFastFrom && is_ascii(pattern)) return fast_search(e, pattern, flags, from, to);
    e.send(SCI_SETSEARCHFLAGS, flags);
    e.send(SCI_SETTARGETRANGE, from, to);
    return e.send(SCI_SEARCHINTARGET, pattern.size(), pattern.c_str());
}

// The first match from `from` to `to` that lies in this part of the text, or in
// all of it without one. Letters around the part count, as for ^ and \b. If the
// match goes on after its end, it is looked for as if the text ended there.
sptr_t search_part(Editor &e, const std::string &pattern, int flags, const Editor::Span *part, sptr_t from, sptr_t to, int64_t us,
                   Finder::Empty empty) {
    const sptr_t found = search(e, pattern, flags, from, to, us, empty);
    if (!part || found < 0 || !(flags & SCFIND_REGEXP)) return found;
    sptr_t at = found, end = e.send(SCI_GETTARGETEND);
    if (end > part->second) {
        Compiled &c = compiled(pattern, flags);
        const auto result = c.matcher.first(whole_text(e).substr(0, static_cast<size_t>(part->second)), static_cast<size_t>(at), {us},
                                            at == from ? empty : Finder::Empty::Allowed, static_cast<size_t>(to));
        if (result != Finder::Result::Found) return result == Finder::Result::None ? kNone : kTooHard;
        at = static_cast<sptr_t>(c.matcher.from()), end = static_cast<sptr_t>(c.matcher.to());
        e.send(SCI_SETTARGETRANGE, at, end);
    }
    // Whole lines were selected up to the start of the next one, which is not in it.
    if (at == end && at == part->second && at > part->first)
        if (const sptr_t before = e.send(SCI_GETCHARAT, at - 1); before == '\n' || before == '\r') return kNone;
    return at;
}

// Goes through the matches one after the other. What is counted, visited,
// selected and replaced must be the same ones: after an empty match comes the
// one that starts there and is not empty, if there is any.
class Matches {
public:
    Matches(Editor &editor, const std::string &text, int search_flags, const Editor::Spans *only = nullptr)
        : e(editor), pattern(text), flags(search_flags), parts(only && !only->empty() ? only : nullptr), pos(parts ? parts->front().first : 0) {}
    // False at the end, or when the search gave up: see why.
    // Those that start at `until` or before.
    bool next(int64_t us = kAsked, sptr_t until = PTRDIFF_MAX) {
        for (;;) {
            const Editor::Span *in = parts ? &(*parts)[part] : nullptr;
            const sptr_t end = std::min(until, in ? in->second : e.send(SCI_GETLENGTH));
            origin = pos, refused = empty == Finder::Empty::NotAtStart;
            from = pos <= end ? search_part(e, pattern, flags, in, pos, end, us, empty) : kNone;
            if (from >= 0) break;
            if (from != kNone || !in || part + 1 == parts->size()) return false;
            pos = (*parts)[++part].first;
            empty = Finder::Empty::Allowed;
        }
        to = e.send(SCI_GETTARGETEND);
        pos = std::max(pos, to);
        empty = from == to ? Finder::Empty::NotAtStart : Finder::Empty::Allowed;
        return true;
    }
    sptr_t from = 0, to = 0;
    sptr_t origin = 0;     // Where the search for it began,
    bool refused = false;  // and whether an empty one there was refused.

private:
    Editor &e;
    const std::string &pattern;
    const int flags;
    const Editor::Spans *const parts;
    size_t part = 0;
    sptr_t pos = 0;
    Finder::Empty empty = Finder::Empty::Allowed;
};

// A match out of view comes to the middle of it, as in Sublime Text, so that
// the lines around it show too. One in view stays where it is.
void show_match(Editor &e, sptr_t from, sptr_t to) {
    // Its row on the screen, which counts wrapped and folded lines.
    const sptr_t height = std::max<sptr_t>(1, e.send(SCI_TEXTHEIGHT, 0)), rows = e.send(SCI_LINESONSCREEN);
    const sptr_t y = e.send(SCI_POINTYFROMPOSITION, 0, from), row = y >= 0 ? y / height : -((height - 1 - y) / height);
    if (row < 0 || row >= rows) e.send(SCI_SETFIRSTVISIBLELINE, static_cast<uptr_t>(std::max<sptr_t>(0, e.send(SCI_GETFIRSTVISIBLELINE) + row - rows / 2)));
    e.send(SCI_SCROLLRANGE, from, to);
}

const std::string kUnable = "Unable to find ";

const Editor::Spans *parts_of(const Buffer *b) { return b->scope_id ? &b->scope : nullptr; }

const char *where_of(const Buffer *b) { return b->scope_id ? " in the selection" : ""; }
}  // namespace

bool Window::find_step(bool forward, bool from_selection_start, After after) {
    ensure_find();
    Group &g = current();
    const std::string pattern = entry_text(find_entry);
    if (pattern.empty() || !g.shown) {
        if (pattern.empty()) show_find(false);
        return false;
    }
    if (!from_selection_start) keep_searched(find_entry);  // Not while it is typed.
    Editor &e = g.view->edit;
    redraw_scope(g);
    const int flags = search_flags();
    const sptr_t length = e.send(SCI_GETLENGTH);
    const sptr_t start = e.send(SCI_GETSELECTIONSTART), end = e.send(SCI_GETSELECTIONEND);
    const bool regex = flags & SCFIND_REGEXP;
    const int64_t us = from_selection_start ? kTyping : kAsked;
    sptr_t found, origin = 0, limit = 0;
    bool after_empty = false;
    const Editor::Spans *const parts = parts_of(g.shown);
    // The same in the parts that are selected, one after the other.
    auto look_in = [&](sptr_t from, sptr_t to, bool refuse) -> sptr_t {
        const bool ahead = from <= to;
        for (size_t i = 0; i < parts->size(); ++i) {
            const Editor::Span &part = (*parts)[ahead ? i : parts->size() - 1 - i];
            const sptr_t low = std::max(part.first, std::min(from, to)), high = std::min(part.second, std::max(from, to));
            if (low > high) continue;
            after_empty = refuse && low == from;
            origin = ahead ? low : high, limit = ahead ? high : low;
            sptr_t at = kNone;
            if (ahead) {
                at = search_part(e, pattern, flags, &part, low, high, us, after_empty ? Finder::Empty::NotAtStart : Finder::Empty::Allowed);
            } else if (!regex) {
                at = search(e, pattern, flags, high, low, us);
            } else {  // The last one that Replace All would come to.
                const Editor::Spans only{part};
                const gint64 deadline = g_get_monotonic_time() + us;
                sptr_t end = 0;
                Matches matches(e, pattern, flags, &only);
                while (matches.next(std::max<int64_t>(1, deadline - g_get_monotonic_time()), high) && matches.to <= high) {
                    if (g_get_monotonic_time() > deadline) return kTooHard;
                    if (matches.from < low) continue;
                    at = matches.from, end = matches.to;
                    origin = matches.origin, limit = part.second, after_empty = matches.refused;
                }
                if (matches.from < kNone) return matches.from;
                if (at >= 0) e.send(SCI_SETTARGETRANGE, at, end);
            }
            if (at != kNone) return at;
        }
        return kNone;
    };
    auto look = [&](sptr_t from, sptr_t to, bool refuse = false) {
        if (parts) return look_in(from, to, refuse);
        origin = from, limit = to, after_empty = refuse;
        return search(e, pattern, flags, from, to, us, refuse ? Finder::Empty::NotAtStart : Finder::Empty::Allowed);
    };
    if (forward) {
        const sptr_t from = from_selection_start ? start : end;
        found = look(from, length, regex && after == After::Empty);
        // An empty match where the caret is, such as the end of its line, was the last one.
        if (regex && !from_selection_start && after == After::Any && found == from && start == end && e.send(SCI_GETTARGETEND) == found)
            found = look(from, length, true);
        if (found == kNone) found = look(0, regex ? length : from);
    } else {
        found = look(start, 0);
        if (regex && found == start && start == end && e.send(SCI_GETTARGETEND) == found)
            found = found > 0 ? look(e.send(SCI_POSITIONBEFORE, found), 0) : kNone;
        if (found == kNone) found = look(length, regex ? 0 : start);
    }
    if (found < 0) {
        // Counting would say "No matches", which nobody knows of a slow pattern.
        if (highlight_timer) g_source_remove(std::exchange(highlight_timer, 0));
        // What an earlier search marked and selected here is not what was asked for.
        clear_highlights(g);
        const FoundIn &last = g.shown->found;
        if (found == kNone && end > start && last.from == start && last.to == end && last.revision == g.shown->revision && e.send(SCI_GETSELECTIONS) == 1)
            e.send(SCI_SETEMPTYSELECTION, static_cast<uptr_t>(start));
        if (found == kNone) brief_message(kUnable + pattern + where_of(g.shown));
        else say_found();
        gtk_label_set_text(GTK_LABEL(find_count), why_not(found));
        if (trace) std::fprintf(stderr, "find none: %s\n", why_not(found));
        return false;
    }
    const sptr_t match_end = e.send(SCI_GETTARGETEND);
    found_match = {g.shown->serial, g.shown->revision, pattern, flags, origin, limit, found, match_end, after_empty, g.shown->scope_id};
    g.shown->found = {found, match_end, g.shown->revision};
    e.send(SCI_SETSELECTION, match_end, found);
    show_match(e, found, match_end);
    say_found();
    if (find_showing()) {  // At once; the others follow.
        Editor::Spans at;
        if (match_end > found) at.emplace_back(found, match_end);
        fill_selected(g, std::move(at));
    }
    highlight_matches();
    return true;
}

// Takes "Unable to find" away once it is no longer so.
void Window::say_found() {
    if (message_shown && std::string_view(gtk_label_get_text(GTK_LABEL(status))).starts_with(kUnable)) clear_message();
}

void Window::find_incremental() {
    find_whole = false;
    Group &g = current();
    if (!g.shown) return;
    g.view->edit.send(SCI_SETEMPTYSELECTION, find_origin);
    if (entry_text(find_entry).empty()) {
        clear_highlights(g);
        gtk_label_set_text(GTK_LABEL(find_count), "");
        return say_found();
    }
    find_step(true, true);
}

// Another tab or pane is in front: the bar counts and marks the matches there, as
// in Sublime Text. What it said was about the one before.
void Window::find_in_shown() {
    if (!find_showing()) return;
    const Group &g = current();
    if (const uint64_t now = g.shown ? g.shown->serial : 0; std::exchange(find_tab, now) == now) return;
    if (highlight_timer) g_source_remove(std::exchange(highlight_timer, 0));
    say_found();
    if (g.shown) find_origin = g.view->edit.send(SCI_GETSELECTIONSTART);
    // At once, so that the count does not blink. Without a text it is being read.
    if (g.shown && !entry_text(find_entry).empty()) mark_matches(true);
    else gtk_label_set_text(GTK_LABEL(find_count), "");
}

void Window::highlight_matches(guint rest) {
    if (highlight_timer) g_source_remove(highlight_timer);
    highlight_timer = g_timeout_add(rest ? rest : kTypedMs, [](gpointer data) -> gboolean {
        auto *w = static_cast<Window *>(data);
        w->highlight_timer = 0;
        w->mark_matches();
        return G_SOURCE_REMOVE;
    }, this);
}

// The text changed while its matches are shown.
void Window::matches_edited(Group &g) {
    if (g.index != focus || g.shown->results || !(g.shown->scope_id || (g.shown->highlighted && find_showing()))) return;
    if (find_scan.serial == g.shown->serial && find_scan.gave_up) return;  // It would hold up the typing.
    highlight_matches(kEditedMs);
}

void Window::stop_scan() {
    if (find_idle) g_source_remove(std::exchange(find_idle, 0));
}

// Marks the matches in the whole text: the first ones now, and the others a few
// milliseconds at a time.
void Window::mark_matches(bool quick) {
    if (highlight_timer) g_source_remove(std::exchange(highlight_timer, 0));
    Group &g = current();
    if (!g.shown || !find_bar || !gtk_widget_get_visible(find_bar)) return;
    Editor &e = g.view->edit;
    const std::string pattern = entry_text(find_entry);
    mark_words(g);
    redraw_scope(g);
    if (pattern.empty()) return clear_highlights(g);
    if (e.send(SCI_GETLENGTH) > highlight_limit) {
        clear_highlights(g);
        gtk_label_set_text(GTK_LABEL(find_count), "Large file · counts off");
        return;
    }
    const int flags = search_flags();
    FindScan &s = find_scan;
    const bool same = s.serial == g.shown->serial && s.pattern == pattern && s.flags == flags && s.scope == g.shown->scope_id;
    const bool edited = same && s.revision != g.shown->revision;
    if (!same || edited) {
        stop_scan();
        if (!same) {  // Otherwise each part keeps its marks until the search comes to it.
            e.send(SCI_SETINDICATORCURRENT, indicator);
            e.send(SCI_INDICATORCLEARRANGE, 0, e.send(SCI_GETLENGTH));
        }
        s = {};
        s.serial = g.shown->serial;
        s.revision = g.shown->revision;
        s.pattern = pattern;
        s.flags = flags;
        s.scope = g.shown->scope_id;
        s.parts = g.shown->scope;
        if (s.scope) s.at = s.parts.front().first;
        g.shown->highlighted = true;
        scan_matches(e, edited || quick ? kSliceUs : kFirstUs);
        marks_changed();
        if (!s.done)
            find_idle = g_idle_add_full(G_PRIORITY_DEFAULT_IDLE, [](gpointer data) -> gboolean {
                return static_cast<Window *>(data)->scan_more();
            }, this, nullptr);
    }
    check_selected(g);
    show_count(g);
    trace_count(g, edited);
}

void Window::trace_count(const Group &g, bool edited) const {
    if (!trace) return;
    const Editor::Span at = g.shown->gold.size() == 1 ? g.shown->gold[0] : Editor::Span{0, 0};
    std::fprintf(stderr, "find %s%s at=%td-%td\n", edited ? "again " : "", gtk_label_get_text(GTK_LABEL(find_count)), at.first, at.second);
}

gboolean Window::scan_more() {
    FindScan &s = find_scan;
    Buffer *b = nullptr;
    for (auto &other : buffers)
        if (other->serial == s.serial) b = other.get();
    if (!b || !b->ready || b->revision != s.revision) {
        find_idle = 0;
        return G_SOURCE_REMOVE;
    }
    with_doc(b, [&](Editor &e) { scan_matches(e, kSliceUs); });
    const gint64 now = g_get_monotonic_time();
    if (s.done || now - s.painted > kRepaintUs) {
        s.painted = now;
        marks_changed();
    }
    if (!s.done) return G_SOURCE_CONTINUE;
    find_idle = 0;
    if (Group &g = current(); g.shown == b) {
        check_selected(g);
        show_count(g);
        trace_count(g, false);
    }
    return G_SOURCE_REMOVE;
}

// Goes on with find_scan for so long, or to the end.
void Window::scan_matches(Editor &e, int64_t us) {
    FindScan &s = find_scan;
    const gint64 deadline = g_get_monotonic_time() + us;
    const sptr_t length = e.send(SCI_GETLENGTH), size = static_cast<sptr_t>(s.pattern.size());
    const bool regex = s.flags & SCFIND_REGEXP, fast = is_ascii(s.pattern);
    e.send(SCI_SETINDICATORCURRENT, indicator);
    const auto clear_to = [&](sptr_t to) {
        if (to > s.cleared) e.send(SCI_INDICATORCLEARRANGE, static_cast<uptr_t>(s.cleared), to - s.cleared);
    };
    while (!s.done) {
        const gint64 left = deadline - g_get_monotonic_time();
        if (left <= 0) return;
        // In parts, as Scintilla does not stop before the end of what it is given.
        const Editor::Span *const in = s.scope ? &s.parts[s.part] : nullptr;
        const sptr_t end = in ? in->second : length;
        const sptr_t part = regex ? end : std::min(end, s.at + std::max<sptr_t>(fast ? 2 * kFastFrom : 256 << 10, 16 * size));
        const sptr_t from = s.at > end ? kNone : search_part(e, s.pattern, s.flags, in, s.at, part, s.slow ? kHardUs : std::max<int64_t>(5000, left),
                                                           s.after_empty ? Finder::Empty::NotAtStart : Finder::Empty::Allowed);
        if (from == kNone && part < end) {
            s.at = part - 4 * size;  // It may cross the part's end.
            continue;
        }
        if (from == kNone && in && s.part + 1 < s.parts.size()) {
            s.at = s.parts[++s.part].first;
            s.after_empty = false;
            continue;
        }
        if (from == kTooHard && !std::exchange(s.slow, true)) return;  // Once more, with time for it.
        if (from >= 0 && s.found.size() < kMostMarked) {
            const sptr_t to = e.send(SCI_GETTARGETEND);
            clear_to(from);
            if (to > from) e.send(SCI_INDICATORFILLRANGE, static_cast<uptr_t>(from), to - from);
            s.cleared = std::max(s.cleared, to);
            s.after_empty = from == to;
            s.at = std::max(s.at, to);
            s.found.emplace_back(from, to);
            continue;
        }
        clear_to(length);
        s.gave_up = from == kTooHard;
        s.partial = from >= 0 || s.gave_up;
        s.why = s.gave_up ? "Not counted" : why_not(from);
        s.done = true;
    }
}

// After Ctrl+D or Alt+F3 the find bar has the text that they looked for, as in
// Sublime Text, with whole words if those began at a caret.
void Window::find_follows() {
    if (!find_bar || !gtk_widget_get_visible(find_bar)) return;
    const Editor &e = current().view->edit;
    if (!current().shown) return;
    const sptr_t main = e.send(SCI_GETMAINSELECTION);
    const sptr_t from = e.send(SCI_GETSELECTIONNSTART, static_cast<uptr_t>(main)), to = e.send(SCI_GETSELECTIONNEND, static_cast<uptr_t>(main));
    if (from == to || to - from > static_cast<sptr_t>(kLongestField)) return;
    std::string text = e.range(from, to);
    if (text.find_first_of(std::string_view("\r\n\0", 3)) != std::string::npos || !g_utf8_validate(text.c_str(), -1, nullptr)) return;
    if (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(regex_toggle))) {
        char *escaped = g_regex_escape_string(text.c_str(), -1);
        text = escaped;
        g_free(escaped);
    }
    const auto folded = [](const std::string &t) {
        char *f = g_utf8_casefold(t.c_str(), -1);
        std::string out = f;
        g_free(f);
        return out;
    };
    const std::string old = entry_text(find_entry);
    if (match_case() ? old != text : folded(old) != folded(text)) {
        g_signal_handlers_block_matched(find_entry, G_SIGNAL_MATCH_DATA, 0, 0, nullptr, nullptr, this);
        gtk_entry_set_text(GTK_ENTRY(find_entry), text.c_str());
        g_signal_handlers_unblock_matched(find_entry, G_SIGNAL_MATCH_DATA, 0, 0, nullptr, nullptr, this);
    }
    find_whole = e.word_mode;
    say_found();
    mark_matches();
}

void Window::replace_one() {
    Group &g = current();
    Buffer *b = g.shown;
    const std::string pattern = entry_text(find_entry);
    if (!b || b->preview || b->repl || pattern.empty()) return;
    keep_searched(find_entry);
    keep_searched(replace_entry);
    Editor &e = g.view->edit;
    const sptr_t start = e.send(SCI_GETSELECTIONSTART), end = e.send(SCI_GETSELECTIONEND);
    const int flags = search_flags();
    std::string replacement = entry_text(replace_entry);
    bool here = false;
    if (flags & SCFIND_REGEXP) {
        Compiled &c = compiled(pattern, flags);
        const Replacement with(replacement, c.pattern);
        if (c.pattern.error().empty() && !with.error().empty()) return message(with.error());
        const std::string_view text = whole_text(e);
        using Result = Finder::Result;
        auto selected = [&](Result result) {
            return result == Result::Found && static_cast<sptr_t>(c.matcher.from()) == start && static_cast<sptr_t>(c.matcher.to()) == end;
        };
        const FoundMatch &m = found_match;
        const bool known = m.serial == b->serial && m.revision == b->revision && m.pattern == pattern && m.flags == flags &&
                           m.from == start && m.to == end && m.scope == b->scope_id;
        // As Replace All comes to it. Its groups depend on where the search began.
        bool gave_up = false;
        auto in_turn = [&] {
            const gint64 deadline = g_get_monotonic_time() + kTyping;
            for (Matches matches(e, pattern, flags, parts_of(b));;) {
                const gint64 left = deadline - g_get_monotonic_time();
                if (left <= 0 || !matches.next(left, start)) {
                    gave_up = left <= 0 || matches.from == kTooHard;
                    return false;
                }
                if (matches.from == start && matches.to == end) return true;
            }
        };
        auto once_more = [&] {
            const auto from = static_cast<size_t>(m.origin);
            if (b->scope_id)
                return std::any_of(b->scope.begin(), b->scope.end(), [&](const Editor::Span &part) {
                    return part.first <= start && end <= part.second &&
                           search_part(e, pattern, flags, &part, m.origin, m.limit, kAsked,
                                       m.after_empty ? Finder::Empty::NotAtStart : Finder::Empty::Allowed) == start && e.send(SCI_GETTARGETEND) == end;
                });
            return selected(m.origin > m.limit ? c.matcher.last(text, from, {kAsked})
                : c.matcher.first(text, from, {kAsked}, m.after_empty ? Finder::Empty::NotAtStart : Finder::Empty::Allowed, static_cast<size_t>(m.limit)));
        };
        here = (!known || with.uses_groups()) && in_turn();
        if (!here && known) here = once_more();
        else if (!here && gave_up && !b->scope_id) here = selected(c.matcher.first(text, static_cast<size_t>(start), {kAsked}, Finder::Empty::Allowed, static_cast<size_t>(start)));
        if (here) replacement = c.matcher.expand(text, with);
        e.send(SCI_SETTARGETRANGE, start, end);
    } else {
        here = (!b->scope_id || std::any_of(b->scope.begin(), b->scope.end(), [&](const auto &part) { return part.first <= start && end <= part.second; })) &&
               search(e, pattern, flags, start, end) == start && e.send(SCI_GETTARGETEND) == end;
    }
    if (here) {
        replacing_here = true;
        const sptr_t length = e.send(SCI_REPLACETARGET, replacement.size(), replacement.c_str());
        replacing_here = false;
        e.send(SCI_SETEMPTYSELECTION, start + length);
    }
    find_step(true, false, !here ? After::Any : start == end ? After::Empty : After::Match);
}

namespace {
struct Change {
    size_t from, to;
    std::string text;  // With regular expressions; the others all become the same.
};

// Every match in the text as it is, and what each becomes: looking again after
// each change would find `^ ` once for every space that a line starts with.
std::vector<Change> changes_for(Editor &e, const std::string &pattern, int flags, const std::string &replacement, std::string &problem,
                                const Editor::Spans *parts) {
    std::vector<Change> changes;
    if (!(flags & SCFIND_REGEXP)) {
        for (Matches matches(e, pattern, flags, parts); matches.next();)
            changes.push_back({static_cast<size_t>(matches.from), static_cast<size_t>(matches.to), {}});
        return changes;
    }
    Compiled &c = compiled(pattern, flags);
    if (!c.pattern.error().empty()) {
        problem = "The pattern to find is not valid: " + c.pattern.error() + ".";
        return changes;
    }
    const Replacement with(replacement, c.pattern);
    if (!with.error().empty()) {
        problem = with.error();
        return changes;
    }
    const std::string_view text = whole_text(e);
    const gint64 deadline = g_get_monotonic_time() + 5 * kAsked;
    for (Matches matches(e, pattern, flags, parts);;) {
        const bool found = matches.next();
        if (!found && matches.from == kNone) return changes;
        if (!found || g_get_monotonic_time() > deadline) {
            problem = "Nothing was replaced: the pattern is too slow in this text.";
            return changes;
        }
        changes.push_back({static_cast<size_t>(matches.from), static_cast<size_t>(matches.to), c.matcher.expand(text, with)});
    }
}
}  // namespace

size_t Window::replace_matches(Editor &e, const std::string &pattern, int flags, const std::string &replacement, std::string &problem,
                               const Editor::Spans *parts) {
    static const std::string no_memory = "Nothing was replaced: there is not enough memory for it.";
    const bool regex = flags & SCFIND_REGEXP;
    std::vector<Change> changes;
    try {
        changes = changes_for(e, pattern, flags, replacement, problem, parts);
    } catch (const std::bad_alloc &) {
        problem = no_memory;
    }
    if (!problem.empty()) return 0;
    // The old and the new text are kept for Undo and for the copy on the disk,
    // the changes for the language servers, and what grows is copied meanwhile.
    uint64_t moved = 0;
    for (const Change &change : changes) moved += change.to - change.from + (regex ? change.text.size() : replacement.size());
    if (!memory_for(4 * moved + 400 * changes.size() + static_cast<uint64_t>(e.send(SCI_GETLENGTH)) / 4)) {
        problem = no_memory;
        return 0;
    }
    // From the last one, so the places of the others stay as they were.
    e.send(SCI_SETSTATUS, SC_STATUS_OK);
    e.send(SCI_BEGINUNDOACTION);
    replacing_here = true;
    for (auto change = changes.rbegin(); change != changes.rend() && e.send(SCI_GETSTATUS) == SC_STATUS_OK; ++change) {
        const std::string &text = regex ? change->text : replacement;
        e.send(SCI_SETTARGETRANGE, change->from, static_cast<sptr_t>(change->to));
        e.send(SCI_REPLACETARGET, text.size(), text.c_str());
    }
    replacing_here = false;
    e.send(SCI_ENDUNDOACTION);
    if (e.send(SCI_GETSTATUS) == SC_STATUS_BADALLOC) {  // All the same: a part of it would be worse than nothing.
        e.send(SCI_SETSTATUS, SC_STATUS_OK);
        e.send(SCI_UNDO);
        problem = no_memory;
        return 0;
    }
    return changes.size();
}

void Window::replace_all() {
    ensure_find();
    Group &g = current();
    Buffer *b = g.shown;
    const std::string pattern = entry_text(find_entry);
    if (!b || b->preview || b->repl || pattern.empty()) return;
    keep_searched(find_entry);
    keep_searched(replace_entry);
    std::string problem;
    const size_t count = replace_matches(g.view->edit, pattern, search_flags(), entry_text(replace_entry), problem, parts_of(b));
    message(!problem.empty() ? problem : "Replaced " + std::to_string(count) + (count == 1 ? " match" : " matches") + where_of(b) + ".");
    highlight_matches();
}

// So many carets make every key slow, which nobody expects who only wanted to
// change a word.
bool Window::many_places(size_t places) {
    constexpr size_t kMany = 20000, kTooMany = 50000;
    const std::string instead = "Replace All (" + keymap.label("replace") + ") changes all matches of a text at once.";
    if (places <= kMany) return true;
    if (places > kTooMany) {
        ask(grouped(places) + " places are too many to edit at once", "STC takes up to " + grouped(kTooMany) + ". " + instead, {{"_OK", 0}}, 0);
        return false;
    }
    return ask("Edit in " + grouped(places) + " places at once?", "With so many carets each key takes longer. " + instead,
               {{"_Cancel", 0}, {"_Edit Anyway", 1}}, 0) == 1;
}

void Window::find_all() {
    ensure_find();
    Group &g = current();
    const std::string pattern = entry_text(find_entry);
    if (!g.shown || pattern.empty()) return;
    keep_searched(find_entry);
    Editor &e = g.view->edit;
    const int flags = search_flags();
    // Counted first and selected then, so that no list of them is needed.
    size_t count = 0, empty = 0;
    static const std::string slow = "Nothing was selected: the pattern is too slow in this text.";
    const gint64 deadline = g_get_monotonic_time() + 5 * kAsked;
    const Editor::Spans *const parts = parts_of(g.shown);
    Matches all(e, pattern, flags, parts);
    while (all.next()) {
        if (g_get_monotonic_time() > deadline) return message(slow);
        ++(all.to > all.from ? count : empty);
    }
    if (all.from == kTooHard) return message(slow);  // Not a part of them as if it were all.
    const std::string left_out = !empty ? "" : grouped(empty) + (empty == 1 ? " empty match" : " empty matches") + " left out";
    if (!count) {
        if (empty) message("Nothing to select: " + left_out + ".");
        else if (all.from == kNone) brief_message(kUnable + pattern + where_of(g.shown));
        return;
    }
    const uint64_t serial = g.shown->serial, revision = g.shown->revision;
    if (!many_places(count)) return;
    // The file may have been loaded again, or closed, while STC asked.
    if (&current() != &g || !g.shown || g.shown->serial != serial || g.shown->revision != revision) return;
    const sptr_t caret = e.send(SCI_GETCURRENTPOS), anchor = e.send(SCI_GETANCHOR);
    e.send(SCI_SETSTATUS, SC_STATUS_OK);
    size_t done = 0;
    for (Matches matches(e, pattern, flags, parts); done < count && matches.next() && e.send(SCI_GETSTATUS) == SC_STATUS_OK;)
        if (matches.to > matches.from) e.send(done++ ? SCI_ADDSELECTION : SCI_SETSELECTION, static_cast<uptr_t>(matches.to), matches.from);
    const bool memory = e.send(SCI_GETSTATUS) != SC_STATUS_BADALLOC;
    if (!memory || done < count) {
        e.send(SCI_SETSTATUS, SC_STATUS_OK);
        e.send(SCI_SETSELECTION, static_cast<uptr_t>(caret), anchor);
        return message(memory ? slow : "Nothing was selected: there is not enough memory for it.");
    }
    hide_find();
    e.send(SCI_SCROLLCARET);
    message(std::to_string(count) + (count == 1 ? " selection" : " selections") + (empty ? " · " + left_out : ""));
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
    find_whole = false;
    find_step(true);
}

// ── The selected word and the name at the caret ─────────────────────────

bool Window::find_showing() const {
    return find_bar && gtk_widget_get_visible(find_bar) && *gtk_entry_get_text(GTK_ENTRY(find_entry));
}

void Window::clear_words() {
    if (word_idle) g_source_remove(std::exchange(word_idle, 0));
    if (!word_marks.serial) return;
    const WordMarks old = std::exchange(word_marks, {});
    for (auto &b : buffers)
        if (b->serial == old.serial && b->ready && b->doc)
            with_doc(b.get(), [&](Editor &e) {
                e.send(SCI_SETINDICATORCURRENT, old.indicator);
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
        if (z - a <= kLongestWord && e.whole_word(a, z))
            word = e.range(a, z);
    }
    if (word.empty()) return mark_names_soon(g);
    if (occurrence_timer) g_source_remove(std::exchange(occurrence_timer, 0));
    if (word_marks.serial == b->serial && word_marks.indicator == word_indicator && word_marks.word == word &&
        word_marks.revision == b->revision)
        return;
    clear_words();
    word_marks = {b->serial, b->revision, std::move(word), word_indicator};
    scan_words();
}

// Whether names of the code are underlined where the caret is.
bool Window::names_marked(const Group &g) const {
    const Buffer *b = g.shown;
    const Editor &e = g.view->edit;
    return settings.python.underline_names && b && b->ready && b->lang == Language::Python && !b->repl && !b->results && !b->reduced &&
           !force_plain && !find_showing() && e.send(SCI_GETSELECTIONS) == 1 && e.send(SCI_GETSELECTIONEMPTY);
}

// Once the caret rests, the name it is on is underlined where it is used.
void Window::mark_names_soon(Group &g) {
    if (occurrence_timer) g_source_remove(std::exchange(occurrence_timer, 0));
    const bool wanted = !closed && names_marked(g);
    if (wanted && word_marks.serial == g.shown->serial && word_marks.indicator == name_indicator && word_marks.revision == g.shown->revision) {
        // Another place of the same name has the same ones.
        const Editor &e = g.view->edit;
        const sptr_t pos = e.send(SCI_GETCURRENTPOS);
        for (sptr_t p : {pos, pos - 1})
            if (p >= 0 && e.send(SCI_INDICATORVALUEAT, name_indicator, p)) return;
    }
    clear_words();
    ++occurrence_asked;
    if (!wanted) return;
    occurrence_timer = g_timeout_add(kNameRestMs, [](gpointer data) -> gboolean {
        auto *w = static_cast<Window *>(data);
        w->occurrence_timer = 0;
        w->mark_names();
        return G_SOURCE_REMOVE;
    }, this);
}

// The type checker knows which uses are of the same variable. Without one, or
// for a name it cannot place, they are the same words in the code.
void Window::mark_names() {
    Group &g = current();
    if (!names_marked(g)) return;
    Buffer *b = g.shown;
    Editor &e = g.view->edit;
    const sptr_t pos = e.send(SCI_GETCURRENTPOS);
    const sptr_t start = e.send(SCI_WORDSTARTPOSITION, pos, 1), end = e.send(SCI_WORDENDPOSITION, pos, 1);
    if (end <= start || end - start > kLongestWord) return;
    const std::string word = e.range(start, end);
    if (!names_something(word, static_cast<int>(e.send(SCI_GETSTYLEINDEXAT, start)))) return;
    auto by_text = [this, serial = b->serial, revision = b->revision, word] {
        clear_words();
        word_marks = {serial, revision, word, name_indicator};
        scan_words();
    };
    LspClient *s = b->workspace ? b->workspace->servers[PythonWorkspace::types].get() : nullptr;
    if (!s || !s->ready() || !s->supports("documentHighlightProvider")) return by_text();
    lsp_flush(b);
    s->request("textDocument/documentHighlight", json::Value::object({
        {"textDocument", json::Value::object({{"uri", file_uri(b->path.string())}})},
        {"position", lsp_position(e, pos, s->utf8())},
    }), [this, by_text, word, utf8 = s->utf8(), asked = occurrence_asked, serial = b->serial, revision = b->revision]
        (const json::Value &result, const json::Value *error) {
        if (closed || asked != occurrence_asked) return;
        Group &g = current();
        if (!g.shown || g.shown->serial != serial || g.shown->revision != revision || !names_marked(g)) return;
        if (error || result.a.empty()) return by_text();
        if (trace) std::fprintf(stderr, "name marks %s: %zu by type\n", word.c_str(), result.a.size());
        clear_words();
        if (result.a.size() < 2) return;
        word_marks = {serial, revision, word, name_indicator};
        with_doc(g.shown, [&](Editor &e) {
            e.send(SCI_SETINDICATORCURRENT, name_indicator);
            for (const auto &use : result.a) {
                const sptr_t from = lsp_offset(e, use["range"]["start"], utf8), to = lsp_offset(e, use["range"]["end"], utf8);
                if (to > from) e.send(SCI_INDICATORFILLRANGE, from, to - from);
            }
        });
    }, kNameAnswerMs);
}

// Marks the places of word_marks.word, a few milliseconds at a time.
void Window::scan_words() {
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
        const bool names = m.indicator == name_indicator;
        bool done = false;
        w->with_doc(b, [&](Editor &e) {
            const sptr_t length = e.send(SCI_GETLENGTH), size = static_cast<sptr_t>(m.word.size());
            const gint64 until = g_get_monotonic_time() + 5000;
            e.send(SCI_SETINDICATORCURRENT, m.indicator);
            while (!done && g_get_monotonic_time() < until) {
                const sptr_t part = std::min(length, m.at + (256 << 10));
                const sptr_t found = search(e, m.word, SCFIND_MATCHCASE | SCFIND_WHOLEWORD, m.at, part);
                if (found >= 0) {
                    m.at = e.send(SCI_GETTARGETEND);
                    // Text further down may not have its styles yet.
                    if (names && found < e.send(SCI_GETENDSTYLED) &&
                        !names_something(m.word, static_cast<int>(e.send(SCI_GETSTYLEINDEXAT, found))))
                        continue;
                    if (++m.count == 1 && names) {
                        m.first = found;
                        continue;
                    }
                    if (m.first >= 0) e.send(SCI_INDICATORFILLRANGE, std::exchange(m.first, -1), size);
                    e.send(SCI_INDICATORFILLRANGE, found, size);
                    done = m.count >= 50000;
                } else if (part >= length) {
                    done = true;
                } else {
                    m.at = std::max(m.at + 1, part - size);  // It may cross the part's end.
                }
            }
        });
        if (!done) return G_SOURCE_CONTINUE;
        w->word_idle = 0;
        if (w->trace) std::fprintf(stderr, "%s marks %s: %ld\n", names ? "name" : "word", m.word.c_str(), long(m.count));
        return G_SOURCE_REMOVE;
    }, this, nullptr);
}

}  // namespace stc
