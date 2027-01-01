// Bookmarks on lines (Ctrl+F2, F2 and Shift+F2). Scintilla moves its markers
// along with their lines while text is edited; what it cannot know is here: that
// lines which go take their bookmarks along, and that these come back with the
// lines by Undo, by moving lines, or when other text takes their place at once,
// as a formatter does.
#include "app/window.hpp"
#include "project/linediff.hpp"

#include <algorithm>
#include <cstdio>

namespace stc {
namespace {
constexpr int kMask = 1 << bookmark_marker;
constexpr size_t kMost = 2000;           // Kept of one file in the session.
constexpr size_t kMostCuts = 20;         // Removed texts whose bookmarks may come back.
constexpr sptr_t kMostCutBytes = 4 << 20;

std::vector<sptr_t> marked_lines(const Editor &e, sptr_t from = 0, sptr_t to = -1) {
    std::vector<sptr_t> out;
    for (sptr_t line = e.send(SCI_MARKERNEXT, from, kMask); line >= 0 && (to < 0 || line <= to); line = e.send(SCI_MARKERNEXT, line + 1, kMask))
        out.push_back(line);
    return out;
}

bool has(const Editor &e, sptr_t line) { return e.send(SCI_MARKERGET, line) & kMask; }

void put(const Editor &e, sptr_t line, bool on) {
    if (on && !has(e, line) && line >= 0 && line < e.send(SCI_GETLINECOUNT)) e.send(SCI_MARKERADD, line, bookmark_marker);
    while (!on && has(e, line)) e.send(SCI_MARKERDELETE, line, bookmark_marker);  // Joined lines keep both.
}

// Where lines of one text are in another that took its place. Those that were
// changed stay as far into the change as they were, and go when nothing is left of it.
std::vector<sptr_t> follow(const std::vector<sptr_t> &lines, std::string_view before, std::string_view after) {
    std::vector<sptr_t> out;
    const auto hunks = diff_lines(line_hashes(before), line_hashes(after));
    for (const sptr_t line : lines) {
        const auto at = static_cast<size_t>(line);
        sptr_t shift = 0;
        bool gone = false;
        for (const Hunk &h : hunks) {
            if (at < h.old_at) break;
            if (at < h.old_at + h.old_count) {
                gone = !h.new_count;
                if (h.new_count) shift = static_cast<sptr_t>(h.new_at + std::min(at - h.old_at, h.new_count - 1)) - line;
                break;
            }
            shift = static_cast<sptr_t>(h.new_at + h.new_count) - static_cast<sptr_t>(h.old_at + h.old_count);
        }
        if (!gone) out.push_back(line + shift);
    }
    return out;
}

size_t line_end_at(std::string_view text) { return text.starts_with("\r\n") ? 2 : text.starts_with('\n') || text.starts_with('\r'); }
}  // namespace

std::vector<sptr_t> Window::bookmarks_of(Buffer *b) {
    if (!b->ready || !b->doc) return b->kept_bookmarks;
    std::vector<sptr_t> out;
    if (b->bookmarked) with_doc(b, [&](Editor &e) { out = marked_lines(e); });
    if (out.size() > kMost) out.resize(kMost);
    return out;
}

void Window::put_bookmarks(Buffer *b, const std::vector<sptr_t> &lines) {
    if (lines.empty()) return;
    with_doc(b, [&](Editor &e) {
        for (const sptr_t line : lines) put(e, line, true);
        bookmarks_changed(b, e);
    });
}

// Without line numbers, their margin is there only while a file has bookmarks.
void Window::bookmarks_changed(Buffer *b, const Editor &e) {
    const bool any = e.send(SCI_MARKERNEXT, 0, kMask) >= 0;
    if (trace) {
        std::string list;
        for (const sptr_t line : marked_lines(e)) list += (list.empty() ? "" : ",") + std::to_string(line + 1);
        std::fprintf(stderr, "bookmarks %s\n", list.empty() ? "none" : list.c_str());
    }
    if (std::exchange(b->bookmarked, any) != any)
        for (Group *g : every_group())
            if (g->shown == b) set_margins(*g);
    schedule_session();
}

// The text of the file was read again: its bookmarks go where their lines are now.
void Window::follow_bookmarks(Buffer *b, const std::vector<sptr_t> &lines, const std::string &before) {
    b->cuts.clear();
    if (lines.empty()) return;
    with_doc(b, [&](Editor &e) {
        for (const sptr_t line : follow(lines, before, e.text())) put(e, line, true);
        bookmarks_changed(b, e);
    });
}

// Before text goes: which of its lines go with it, and which only join another.
void Window::cut_bookmarks(Buffer *b, const Editor &e, const SCNotification *n) {
    b->cutting.reset();
    if (!b->bookmarked) return;
    const sptr_t from = n->position, to = from + n->length, first = e.line_of(from), last = e.line_of(to);
    if (first == last) return;
    auto lines = marked_lines(e, first, last);
    if (lines.empty()) return;
    Buffer::Cut cut;
    cut.at = from;
    cut.span = last - first;
    const bool whole = from == e.send(SCI_POSITIONFROMLINE, first);  // Its first line, from its start.
    for (const sptr_t line : lines) {
        const sptr_t end = e.send(SCI_GETLINEENDPOSITION, line);
        const bool goes = line == first  ? whole
                          : line < last  ? true
                          : e.send(SCI_POSITIONFROMLINE, last) == end ? !whole  // An empty line joins one with text.
                                         : to >= end;
        cut.lines.push_back(line - first);
        if (goes) cut.gone.push_back(line - first);
    }
    if (n->length <= kMostCutBytes) cut.text = e.range(from, to);
    b->cutting = std::move(cut);
}

void Window::shift_bookmarks(Buffer *b, const Editor &e, const SCNotification *n) {
    if (!b->bookmarked && b->cuts.empty()) return;
    const bool undoing = n->modificationType & (SC_PERFORMED_UNDO | SC_PERFORMED_REDO);
    const sptr_t line = e.line_of(n->position);
    // The step of the undo history that this is, or that it takes back.
    const sptr_t step = e.send(SCI_GETUNDOCURRENT) - (n->modificationType & SC_PERFORMED_UNDO ? 0 : 1);
    if (!undoing)
        for (Buffer::Cut &cut : b->cuts)
            if (cut.step >= step) cut.step = -1;  // Those steps are gone.
    if (n->linesAdded && b->bookmarked) schedule_session();
    if (n->modificationType & SC_MOD_DELETETEXT) {
        b->cut_now = false;
        if (!b->cutting) return;
        Buffer::Cut cut = std::move(*std::exchange(b->cutting, std::nullopt));
        cut.step = step;
        put(e, line, cut.lines.size() > cut.gone.size());
        b->cuts.push_back(std::move(cut));
        if (b->cuts.size() > kMostCuts) b->cuts.erase(b->cuts.begin());
        // Whether text that comes next is of the same step.
        b->cut_now = !(n->modificationType & SC_LASTSTEPINUNDOREDO);
        return bookmarks_changed(b, e);
    }
    const bool at_once = std::exchange(b->cut_now, false) && !(n->modificationType & SC_STARTACTION) && !b->cuts.empty() && b->cuts.back().at == n->position;
    if (b->cuts.empty() || !n->text) return;
    const std::string_view text(n->text, static_cast<size_t>(n->length));
    const auto place = [&](const std::vector<sptr_t> &lines, sptr_t shift) {
        for (const sptr_t l : lines)
            if (l + shift >= 0) put(e, line + l + shift, true);
    };
    const auto clear = [&](sptr_t span) {
        for (sptr_t l = 0; l <= span; ++l) put(e, line + l, false);
    };
    // Undo and Redo: as it was, unless there are more of them by now.
    if (undoing)
        for (size_t i = b->cuts.size(); i-- > 0;) {
            const Buffer::Cut &cut = b->cuts[i];
            if (cut.step != step || cut.text != text || (at_once && cut.lines.size() < b->cuts.back().lines.size())) continue;
            clear(cut.span);
            place(cut.lines, 0);
            b->cuts.erase(b->cuts.begin() + static_cast<long>(i));
            return bookmarks_changed(b, e);
        }
    if (Buffer::Cut &cut = b->cuts.back(); at_once && !cut.text.empty()) {
        // Other text in its place: a formatter, an older version, or typing over it.
        std::vector<sptr_t> stay;
        for (const sptr_t l : cut.lines)
            if (std::find(cut.gone.begin(), cut.gone.end(), l) == cut.gone.end()) stay.push_back(l ? n->linesAdded : 0);
        clear(n->linesAdded);
        place(stay, 0);
        place(follow(cut.gone, cut.text, text), 0);
        cut.used = true;
        return bookmarks_changed(b, e);
    }
    if (!n->linesAdded && n->modificationType & SC_STARTACTION) return;  // Typed.
    // The same lines in another place. A line moved to or from the end of a file
    // has its line end on the other side.
    for (size_t i = b->cuts.size(); i-- > 0;) {
        Buffer::Cut &cut = b->cuts[i];
        const std::string_view was = cut.text;
        if (was.empty() || cut.used || cut.gone.empty()) continue;
        const size_t before = line_end_at(was), now = line_end_at(text);
        sptr_t shift = 0;
        if (was == text) shift = 0;
        else if (before && was.substr(before) == text) shift = -1;
        else if (now && text.substr(now) == was) shift = 1;
        else continue;
        place(cut.gone, shift);
        cut.used = true;
        return bookmarks_changed(b, e);
    }
}

// Of every caret, unless all of their lines have one: then these go.
void Window::toggle_bookmark() {
    Group &g = current();
    Buffer *b = g.shown;
    if (!b || !b->ready) return;
    if (b->repl || b->results) return message("Bookmarks are for files.");
    const Editor &e = g.view->edit;
    std::vector<sptr_t> lines;
    for (sptr_t i = 0, n = e.send(SCI_GETSELECTIONS); i < n; ++i) lines.push_back(e.line_of(e.send(SCI_GETSELECTIONNCARET, i)));
    const bool all = std::all_of(lines.begin(), lines.end(), [&](sptr_t line) { return has(e, line); });
    for (const sptr_t line : lines) put(e, line, !all);
    keep_tab(b);
    bookmarks_changed(b, e);
}

void Window::clear_bookmarks() {
    Buffer *b = current().shown;
    if (!b || !b->ready || !b->bookmarked) return message("This file has no bookmarks.");
    const Editor &e = current().view->edit;
    e.send(SCI_MARKERDELETEALL, bookmark_marker);
    b->cuts.clear();
    bookmarks_changed(b, e);
}

// After the last one comes the first.
void Window::next_bookmark(bool back) {
    Group &g = current();
    Buffer *b = g.shown;
    if (!b || !b->ready) return;
    const Editor &e = g.view->edit;
    const sptr_t here = e.line_of(e.send(SCI_GETCURRENTPOS)), end = e.send(SCI_GETLINECOUNT) - 1;
    sptr_t line = -1;
    if (b->bookmarked) {
        line = back ? here ? e.send(SCI_MARKERPREVIOUS, here - 1, kMask) : -1 : e.send(SCI_MARKERNEXT, here + 1, kMask);
        if (line < 0) line = back ? e.send(SCI_MARKERPREVIOUS, end, kMask) : e.send(SCI_MARKERNEXT, 0, kMask);
    }
    if (line < 0) {
        const std::string key = keymap.label("toggle_bookmark");
        return message("This file has no bookmarks." + (key.empty() ? "" : " " + key + " puts one on the line of the caret."));
    }
    const sptr_t at = e.send(SCI_GETLINEINDENTPOSITION, line);
    e.send(SCI_ENSUREVISIBLE, line);
    const sptr_t top = e.send(SCI_GETFIRSTVISIBLELINE), row = e.send(SCI_VISIBLEFROMDOCLINE, line);
    e.select(at, at);
    if (row < top || row >= top + e.send(SCI_LINESONSCREEN)) e.send(SCI_VERTICALCENTRECARET);
    e.send(SCI_SCROLLCARET);
    e.send(SCI_CHOOSECARETX);
    if (trace) std::fprintf(stderr, "bookmark at %ld\n", long(line + 1));
}

// Sublime Text's Select All Bookmarks. The view goes to the nearest one, unless
// one is in it already.
void Window::select_bookmarks() {
    Group &g = current();
    Buffer *b = g.shown;
    if (!b || !b->ready) return;
    if (!b->bookmarked) return message("This file has no bookmarks.");
    const Editor &e = g.view->edit;
    const uint64_t serial = b->serial;
    const size_t revision = b->revision;
    if (!many_places(marked_lines(e).size())) return;
    // The file may have been loaded again, or closed, while STC asked.
    if (&current() != &g || g.shown != b || b->serial != serial || b->revision != revision) return;
    const auto lines = marked_lines(e);
    if (lines.empty()) return;
    const sptr_t here = e.line_of(e.send(SCI_GETCURRENTPOS));
    size_t nearest = 0;
    for (size_t i = 0; i < lines.size(); ++i) {
        const sptr_t at = e.send(SCI_GETLINEINDENTPOSITION, lines[i]);
        e.send(SCI_ENSUREVISIBLE, lines[i]);
        e.send(i ? SCI_ADDSELECTION : SCI_SETSELECTION, static_cast<uptr_t>(at), at);
        if (std::abs(lines[i] - here) < std::abs(lines[nearest] - here)) nearest = i;
    }
    e.send(SCI_SETMAINSELECTION, nearest);
    const sptr_t top = e.send(SCI_GETFIRSTVISIBLELINE), last = top + e.send(SCI_LINESONSCREEN);
    const bool in_view = std::any_of(lines.begin(), lines.end(), [&](sptr_t line) {
        const sptr_t row = e.send(SCI_VISIBLEFROMDOCLINE, line);
        return row >= top && row < last;
    });
    if (!in_view) e.send(SCI_VERTICALCENTRECARET);
    e.send(SCI_CHOOSECARETX);
    if (trace) std::fprintf(stderr, "carets at %zu bookmarks\n", lines.size());
}

}  // namespace stc
