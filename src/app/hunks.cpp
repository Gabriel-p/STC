// The old text of a change between the lines, and undoing one change alone.
#include "project/hunks.hpp"
#include "app/changes.hpp"
#include "app/window.hpp"

#include <algorithm>
#include <cstdio>
#include <utility>

namespace stc {
namespace {

// Whether a change is on one of these lines. Removed lines are between two.
bool touches(const Hunk &h, size_t first, size_t last) {
    if (h.new_count) return h.new_at <= last && h.new_at + h.new_count > first;
    // One line has a removal at both of its edges, as the marks show it.
    if (first == last) return h.new_at == first || h.new_at == first + 1;
    return h.new_at >= first && h.new_at <= last;
}

std::string without_tabs(std::string_view row, int tab) {
    std::string out;
    int column = 0;
    for (char c : row) {
        if (c == '\t') {
            const int n = tab - column % tab;
            out.append(static_cast<size_t>(n), ' ');
            column += n;
        } else {
            out += static_cast<unsigned char>(c) < 0x20 ? ' ' : c;
            column += (c & 0xc0) != 0x80;
        }
    }
    return out;
}

size_t columns_of(std::string_view row) {
    return static_cast<size_t>(std::count_if(row.begin(), row.end(), [](char c) { return (c & 0xc0) != 0x80; }));
}

// The part of a line that another one does not have: past what both start with
// and before what both end with.
std::pair<size_t, size_t> own_part(std::string_view a, std::string_view b) {
    size_t head = 0, tail = 0;
    const size_t most = std::min(a.size(), b.size());
    while (head < most && a[head] == b[head]) ++head;
    while (tail < most - head && a[a.size() - 1 - tail] == b[b.size() - 1 - tail]) ++tail;
    while (head > 0 && (a[head] & 0xc0) == 0x80) --head;
    while (tail > 0 && (a[a.size() - tail] & 0xc0) == 0x80) --tail;
    return {head, a.size() - tail};
}
}  // namespace

// Runs `then` with the changes of the text as it is now. The diff is made on a
// worker, and anew when the text changed meanwhile.
void Window::with_hunks(Buffer *b, std::function<void(Editor &, const std::string &, const std::string &, const std::vector<Hunk> &)> then, int tries) {
    if (!b || !b->ready || b->path.empty() || b->reduced || b->preview || b->results || b->repl) return message("Changes are shown for files that were saved before.");
    struct Work {
        std::string text;
        std::shared_ptr<const std::string> old;
        ChangeBase base;
        std::vector<Hunk> hunks;
    };
    auto work = std::make_shared<Work>();
    with_doc(b, [&](Editor &e) { work->text = e.text(); });
    if (!b->base_stale) work->old = b->base_text;
    background([work, path = b->path, opened = b->opened] {
        if (!work->old) {
            work->base = read_change_base(path, opened);
            if (!work->base.found) return;
            work->old = std::make_shared<std::string>(std::move(work->base.text));
        }
        work->hunks = diff_lines(line_hashes(*work->old), line_hashes(work->text));
    }, [this, work, then, tries, serial = b->serial, revision = b->revision] {
        if (closed) return;
        const auto it = std::find_if(buffers.begin(), buffers.end(), [&](const auto &p) { return p->serial == serial; });
        if (it == buffers.end()) return;
        Buffer *b = it->get();
        if (!work->old) return message("There is no version of " + b->name() + " to compare with.");
        if (b->revision != revision) {
            if (tries > 1) with_hunks(b, then, tries - 1);
            return;
        }
        Group *g = current().shown == b ? &current() : group_showing(b);
        if (!g) return;
        if (b->base_text && *b->base_text != *work->old) hide_inline_diffs(b);
        b->base_text = work->old;
        then(g->view->edit, *work->old, work->text, work->hunks);
        if (b->open_hunks.empty()) b->base_text.reset();
    });
}

void Window::toggle_inline_diff(sptr_t line) {
    Buffer *b = current().shown;
    if (!b) return;
    const Editor &e = current().view->edit;
    const bool caret = line < 0;
    const auto first = static_cast<size_t>(caret ? e.line_of(e.send(SCI_GETSELECTIONSTART)) : line);
    const auto last = static_cast<size_t>(caret ? e.line_of(e.send(SCI_GETSELECTIONEND)) : line);
    with_hunks(b, [this, b, first, last](Editor &, const std::string &, const std::string &, const std::vector<Hunk> &hunks) {
        std::vector<size_t> here;
        for (const Hunk &h : hunks)
            if (touches(h, first, last)) here.push_back(h.old_at);
        if (here.empty()) {
            if (b->open_hunks.empty()) return message(hunks.empty() ? "No line was changed." : "This line was not changed.");
            return hide_inline_diffs(b);  // Away from all of them it closes them.
        }
        const bool open = std::all_of(here.begin(), here.end(), [&](size_t at) { return b->open_hunks.count(at); });
        for (size_t at : here) {
            if (open) b->open_hunks.erase(at);
            else b->open_hunks.insert(at);
        }
        draw_inline_diffs(b, hunks);
    });
}

// Scintilla goes over every line of a file for these, which 10 MiB feel. So it
// does only where there are some.
void Window::room_for_old(const Buffer *b) {
    if (!b) return;
    const int wanted = b->open_hunks.empty() ? ANNOTATION_HIDDEN : ANNOTATION_STANDARD;
    for (Group *g : every_group())
        for (auto &v : g->views)
            if (v->buf == b && v->edit.send(SCI_ANNOTATIONGETVISIBLE) != wanted) v->edit.send(SCI_ANNOTATIONSETVISIBLE, wanted);
}

void Window::hide_inline_diffs(Buffer *b) {
    b->open_hunks.clear();
    room_for_old(b);
    b->base_text.reset();
    with_doc(b, [](Editor &e) {
        e.send(SCI_ANNOTATIONCLEARALL);
        e.send(SCI_MARKERDELETEALL, inline_marker);
    });
    for (Group *g : shown_groups())
        if (g->shown == b) sync_vbar(*g);
    if (trace) std::fprintf(stderr, "inline diff none\n");
}

// The old lines stand over the new ones, or under them at the top of the file,
// where there is no line to hang them on.
void Window::draw_inline_diffs(Buffer *b, const std::vector<Hunk> &hunks) {
    if (!b->base_text) return hide_inline_diffs(b);
    const auto old = text_lines(*b->base_text);
    std::set<size_t> still;
    std::string said;
    room_for_old(b);
    with_doc(b, [&](Editor &e) {
        const sptr_t top = e.send(SCI_DOCLINEFROMVISIBLE, e.send(SCI_GETFIRSTVISIBLELINE));
        e.send(SCI_ANNOTATIONCLEARALL);
        e.send(SCI_MARKERDELETEALL, inline_marker);
        const int tab = static_cast<int>(e.send(SCI_GETTABWIDTH));
        for (const Hunk &h : hunks) {
            if (!b->open_hunks.count(h.old_at)) continue;
            still.insert(h.old_at);
            std::string text, styles;
            size_t widest = 1;  // The lines are as long as the longest one, so that their colour makes one block.
            for (size_t i = 0; i < h.old_count && h.old_at + i < old.size(); ++i) widest = std::max(widest, columns_of(without_tabs(old[h.old_at + i], tab)));
            for (size_t i = 0; i < h.old_count && h.old_at + i < old.size(); ++i) {
                std::string row = without_tabs(old[h.old_at + i], tab);
                std::string style(row.size(), static_cast<char>(old_style));
                if (h.old_count == h.new_count) {  // Line for line: what is gone stands out.
                    const sptr_t line = static_cast<sptr_t>(h.new_at + i);
                    const std::string now = without_tabs(e.range(e.send(SCI_POSITIONFROMLINE, line), e.send(SCI_GETLINEENDPOSITION, line)), tab);
                    const auto [from, to] = own_part(row, now);
                    if (from > 0 || to < row.size()) std::fill(style.begin() + static_cast<std::ptrdiff_t>(from), style.begin() + static_cast<std::ptrdiff_t>(std::max(from, to)), static_cast<char>(old_part_style));
                }
                const size_t room = widest - std::min(widest, columns_of(row));
                row.append(room, ' ');
                style.append(room, static_cast<char>(old_style));
                if (i) text += '\n', styles += static_cast<char>(old_style);
                text += row;
                styles += style;
            }
            for (size_t i = 0; i < h.new_count; ++i) e.send(SCI_MARKERADD, h.new_at + i, inline_marker);
            if (!text.empty()) {
                const size_t line = h.new_at ? h.new_at - 1 : h.new_count ? h.new_count - 1 : 0;
                e.send(SCI_ANNOTATIONSETTEXT, line, text);
                e.send(SCI_ANNOTATIONSETSTYLES, line, styles);
            }
            said += " " + std::to_string(h.new_at + 1) + ":-" + std::to_string(h.old_count) + "+" + std::to_string(h.new_count);
        }
        e.send(SCI_SETFIRSTVISIBLELINE, e.send(SCI_VISIBLEFROMDOCLINE, top));
    });
    b->open_hunks = std::move(still);
    room_for_old(b);
    if (b->open_hunks.empty()) b->base_text.reset();
    for (Group *g : shown_groups())
        if (g->shown == b) sync_vbar(*g);
    if (trace) std::fprintf(stderr, "inline diff%s\n", said.empty() ? " none" : said.c_str());
}

// Of the caret's line or the selected ones. One step of Undo brings them back.
void Window::revert_hunk() {
    Buffer *b = current().shown;
    if (!b) return;
    const Editor &e = current().view->edit;
    const auto first = static_cast<size_t>(e.line_of(e.send(SCI_GETSELECTIONSTART))), last = static_cast<size_t>(e.line_of(e.send(SCI_GETSELECTIONEND)));
    with_hunks(b, [this, b, first, last](Editor &e, const std::string &old, const std::string &now, const std::vector<Hunk> &hunks) {
        std::vector<Hunk> here;
        for (const Hunk &h : hunks)
            if (touches(h, first, last)) here.push_back(h);
        if (here.empty()) return message(hunks.empty() ? "No line was changed." : "This line was not changed.");
        const char *eol = b->eol == SC_EOL_CRLF ? "\r\n" : b->eol == SC_EOL_CR ? "\r" : "\n";
        for (const Hunk &h : here) b->open_hunks.erase(h.old_at);
        e.send(SCI_BEGINUNDOACTION);
        for (size_t i = here.size(); i-- > 0;) {
            const Splice s = undo_hunk(old, now, here[i], eol);
            e.send(SCI_SETTARGETRANGE, s.from, static_cast<sptr_t>(s.from + s.length));
            e.send(SCI_REPLACETARGET, s.text.size(), s.text);
        }
        e.send(SCI_ENDUNDOACTION);
        e.send(SCI_GOTOLINE, here[0].new_at);
        e.send(SCI_SCROLLCARET);
        if (b->open_hunks.empty()) hide_inline_diffs(b);
        message(here.size() == 1 ? "The change was undone." : std::to_string(here.size()) + " changes were undone.");
    });
}

}  // namespace stc
