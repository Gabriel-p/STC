// Expand Selection, Undo Selection, and pasting at the right level or from what was copied before.
#include "app/window.hpp"
#include "tools/blocks.hpp"

#include <algorithm>
#include <cstdio>
#include <limits>
#include <tuple>
#include <utility>

namespace stc {
namespace {
constexpr size_t kCopies = 25, kLargestCopy = 1u << 20;
constexpr size_t kPicked = 500000;  // Places kept for Undo Selection, 16 bytes each.

blocks::Kind kind_of(const Buffer &b) {
    switch (b.lang) {
    case Language::Python: return blocks::Kind::Python;
    case Language::LaTeX: return blocks::Kind::LaTeX;
    case Language::Markdown: return blocks::Kind::Markdown;
    default: return blocks::Kind::Other;
    }
}

View::Selections selections_of(const Editor &e) {
    View::Selections out;
    for (sptr_t i = 0, n = e.send(SCI_GETSELECTIONS); i < n; ++i)
        out.emplace_back(e.send(SCI_GETSELECTIONNANCHOR, i), e.send(SCI_GETSELECTIONNCARET, i));
    return out;
}

void select_all_of(const Editor &e, const View::Selections &list) {
    for (size_t i = 0; i < list.size(); ++i) e.send(i ? SCI_ADDSELECTION : SCI_SETSELECTION, static_cast<uptr_t>(list[i].second), list[i].first);
}
}  // namespace

void Window::expand_selection() {
    Group &g = current();
    View &v = *g.view;
    const Buffer *b = g.shown;
    if (!b) return;
    const Editor &e = v.edit;
    const View::Selections before = selections_of(e);
    if (v.grown_to != before || v.grown_revision != b->revision) v.grown.clear();
    const std::string text = e.text();
    blocks::Expander blocks(text, kind_of(*b));
    std::vector<blocks::Range> next;
    for (const auto &[anchor, caret] : before)
        next.push_back(blocks.expand({static_cast<size_t>(std::min(anchor, caret)), static_cast<size_t>(std::max(anchor, caret))}));
    // Two carets in one block get it once, in the place of the first one.
    std::vector<size_t> order(next.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = i;
    std::sort(order.begin(), order.end(), [&](size_t a, size_t b) {
        return std::tuple(next[a].from, next[b].to, a) < std::tuple(next[b].from, next[a].to, b);
    });
    std::vector<bool> held(next.size(), false);
    for (size_t k = 0, end = 0; k < order.size(); ++k) {
        held[order[k]] = k && next[order[k]].to <= end;
        end = std::max(end, next[order[k]].to);
    }
    View::Selections after;
    for (size_t i = 0; i < next.size(); ++i)
        if (!held[i]) after.emplace_back(static_cast<sptr_t>(next[i].from), static_cast<sptr_t>(next[i].to));
    if (after == before) return;
    // The caret is at the end, which may be far below: the text stays in place.
    const sptr_t top = e.send(SCI_GETFIRSTVISIBLELINE);
    select_all_of(e, after);
    e.send(SCI_SETFIRSTVISIBLELINE, top);
    v.grown.push_back(before);
    v.grown_to = selections_of(e);
    v.grown_revision = b->revision;
}

void Window::shrink_selection() {
    Group &g = current();
    View &v = *g.view;
    if (!g.shown || v.grown.empty() || v.grown_revision != g.shown->revision || v.grown_to != selections_of(v.edit))
        return message("The selection was not expanded.");
    const sptr_t top = v.edit.send(SCI_GETFIRSTVISIBLELINE);
    select_all_of(v.edit, v.grown.back());
    v.edit.send(SCI_SETFIRSTVISIBLELINE, top);
    v.grown.pop_back();
    v.grown_to = selections_of(v.edit);
}

void Window::pick(const std::function<void(Editor &)> &run) {
    Group &g = current();
    View &v = *g.view;
    Editor &e = v.edit;
    if (!g.shown) return run(e);
    const uint64_t serial = g.shown->serial;
    const size_t revision = g.shown->revision;
    View::Picked before{selections_of(e), e.send(SCI_GETMAINSELECTION), !e.word_spans.empty() && e.word_spans == e.spans(), e.word_mode};
    if (v.picked_serial != serial || v.picked_revision != revision || v.picked_to != before.places) v.picked.clear();
    run(e);
    // The command may have asked something, and the tab be another one now.
    if (&current() != &g || g.view != &v || !g.shown || g.shown->serial != serial || g.shown->revision != revision) return;
    View::Selections after = selections_of(e);
    if (after == before.places) return;
    v.picked.push_back(std::move(before));
    size_t kept = 0, first = v.picked.size();
    while (first > 0 && (kept += v.picked[first - 1].places.size()) <= kPicked) --first;
    v.picked.erase(v.picked.begin(), v.picked.begin() + static_cast<std::ptrdiff_t>(std::min(first, v.picked.size() - 1)));
    v.picked_to = std::move(after);
    v.picked_revision = revision;
    v.picked_serial = serial;
}

void Window::undo_selection() {
    Group &g = current();
    View &v = *g.view;
    if (!g.shown || v.picked.empty() || v.picked_serial != g.shown->serial || v.picked_revision != g.shown->revision || v.picked_to != selections_of(v.edit))
        return message("There is no earlier selection to go back to.");
    const View::Picked back = std::move(v.picked.back());
    v.picked.pop_back();
    select_all_of(v.edit, back.places);
    v.edit.send(SCI_SETMAINSELECTION, static_cast<uptr_t>(back.main));
    v.edit.send(SCI_SCROLLCARET);
    v.edit.word_spans = back.known ? v.edit.spans() : Editor::Spans{};
    v.edit.word_mode = back.words;
    v.picked_to = selections_of(v.edit);
}

// Only in memory, and only what was copied in STC: other programs put
// passwords on the clipboard.
void Window::note_copy(Copy copy) {
    const std::string &text = copy.text;
    if (text.empty() || text.size() > kLargestCopy || text.find_first_not_of(" \t\r\n") == std::string::npos) return;
    std::erase_if(copies, [&](const Copy &c) { return c.text == text; });
    copies.push_front(std::move(copy));
    if (copies.size() > kCopies) copies.pop_back();
}

void Window::paste_and_indent() {
    if (terminal_focused()) return (void)terminal_edit("paste");
    if (current().tabs.empty()) new_file();
    const Buffer *b = current().shown;
    if (!b || b->preview) return;
    if (b->repl) return current().view->edit.send(SCI_PASTE), void();
    struct Asked {
        Window *w;
        uint64_t serial;
        size_t revision;
    };
    gtk_clipboard_request_text(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD), [](GtkClipboard *, const gchar *text, gpointer data) {
        const std::unique_ptr<Asked> asked(static_cast<Asked *>(data));
        Window *w = asked->w;
        if (w->closed || !text || !*text) return;
        Buffer *b = w->current().shown;
        if (!b || b->serial != asked->serial || b->revision != asked->revision) return;
        Editor &e = w->current().view->edit;
        const int tab = static_cast<int>(e.send(SCI_GETTABWIDTH));
        const int step = static_cast<int>(e.send(SCI_GETINDENT)), width = step ? step : tab;
        e.send(SCI_BEGINUNDOACTION);
        // From the last selection to the first, so their places stay right.
        Editor::Spans order = e.spans();
        const auto main = order[static_cast<size_t>(e.send(SCI_GETMAINSELECTION))];
        std::sort(order.rbegin(), order.rend());
        std::vector<sptr_t> carets, grew, sizes;
        b->pasted.clear();
        sptr_t blank = std::numeric_limits<sptr_t>::max(), level = 0;
        for (size_t i = 0; i < order.size(); ++i) {
            const auto [start, end] = order[i];
            const sptr_t line = e.line_of(start), first = e.send(SCI_POSITIONFROMLINE, line);
            const std::string before = e.range(first, start);
            blocks::Indent in;
            in.tabs = e.send(SCI_GETUSETABS);
            in.tab = tab;
            in.width = width;
            std::string put;
            sptr_t from = start;
            const bool alone = i + 1 == order.size() || order[i + 1].second <= first;  // None is before it on its line.
            if (alone && before.find_first_not_of(" \t") == std::string::npos) {
                // On a blank line, or in the indentation of one: the level is that of
                // the caret, or what a new line would get there.
                const sptr_t column = e.send(SCI_GETCOLUMN, start);
                if (!column && line < blank) {
                    // The first line of these blank ones, which the next places may be in too.
                    blank = line;
                    while (blank > 0 && e.send(SCI_GETLINEINDENTPOSITION, blank - 1) == e.send(SCI_GETLINEENDPOSITION, blank - 1)) --blank;
                    level = e.wanted_indentation(blank, b->lang);
                }
                in.target = static_cast<int>(column ? column : level);
                from = first;
                put = in.tabs ? std::string(static_cast<size_t>(in.target / tab), '\t') + std::string(static_cast<size_t>(in.target % tab), ' ')
                              : std::string(static_cast<size_t>(in.target), ' ');
            } else {
                in.target = static_cast<int>(e.send(SCI_GETLINEINDENTATION, line));
            }
            put += blocks::reindent(text, in);
            // Each line ends as the file's do.
            std::string ends;
            const char *eol = b->eol == SC_EOL_CRLF ? "\r\n" : b->eol == SC_EOL_CR ? "\r" : "\n";
            for (size_t k = 0; k < put.size(); ++k) {
                if (put[k] == '\r' && k + 1 < put.size() && put[k + 1] == '\n') continue;
                if (put[k] == '\n') ends += eol;
                else ends += put[k];
            }
            // Whole lines pasted above code leave it at its own level.
            const bool above_code = put.ends_with('\n') && from == first && start == end && e.send(SCI_GETLINEENDPOSITION, line) > start;
            const sptr_t to = above_code ? from : end;
            e.send(SCI_SETTARGETRANGE, static_cast<uptr_t>(from), to);
            e.send(SCI_REPLACETARGET, static_cast<uptr_t>(ends.size()), ends);
            carets.push_back(from + static_cast<sptr_t>(ends.size()));
            grew.push_back(static_cast<sptr_t>(ends.size()) - (to - from));
            sizes.push_back(static_cast<sptr_t>(ends.size()));
        }
        // In the order of the text, each moved by what the ones before it added.
        // Scintilla compares any other new one with all that there are.
        sptr_t moved = 0;
        for (size_t i = carets.size(); i-- > 0;) {
            const sptr_t at = carets[i] + moved;
            e.send(i + 1 < carets.size() ? SCI_ADDSELECTION : SCI_SETSELECTION, static_cast<uptr_t>(at), at);
            b->pasted.emplace_back(at - sizes[i], sizes[i]);
            moved += grew[i];
        }
        if (const auto at = std::find(order.rbegin(), order.rend(), main) - order.rbegin(); at < e.send(SCI_GETSELECTIONS))
            e.send(SCI_SETMAINSELECTION, static_cast<uptr_t>(at));
        if (b->hard_wrap) w->hard_wrap_pasted(b, e);
        e.send(SCI_ENDUNDOACTION);
        e.send(SCI_SCROLLCARET);
        if (w->trace) std::fprintf(stderr, "pasted indented\n");
    }, new Asked{this, b->serial, b->revision});
}

void Window::paste_from_history() {
    if (copies.empty()) return message("Nothing was copied in STC yet.");
    palette_items.clear();
    for (const Copy &copy : copies) {
        const std::string &text = copy.text;
        const auto rows = 1 + std::count(text.begin(), text.end(), '\n') - (text.ends_with('\n') ? 1 : 0);
        std::string title;  // Its first line that says something.
        for (size_t from = std::min(text.find_first_not_of(" \t\r\n"), text.size()); from < text.size() && text[from] != '\n' && text[from] != '\r'; ++from)
            title += text[from] == '\t' ? ' ' : text[from];
        if (g_utf8_strlen(title.c_str(), -1) > 90) title = title.substr(0, static_cast<size_t>(g_utf8_offset_to_pointer(title.c_str(), 90) - title.c_str())) + "…";
        palette_items.push_back({title, rows > 1 ? std::to_string(rows) + " lines" : "", [this, copy] {
            if (current().tabs.empty()) new_file();
            const Editor &e = current().view->edit;
            note_copy(copy);  // It is the last one now.
            e.send(SCI_COPYTEXT, static_cast<uptr_t>(copy.text.size()), copy.text);
            e.send(kSetParts, reinterpret_cast<uptr_t>(&copy.text), reinterpret_cast<sptr_t>(&copy.parts));
            e.send(SCI_PASTE);
        }});
    }
    show_items("Paste one of the last copies");
}

}  // namespace stc
