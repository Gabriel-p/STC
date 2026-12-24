// Code folding: blocks of code, sections, environments and docstrings that are
// shown as one line. The highlighter finds them as it goes over the text.
#include "app/window.hpp"

#include <algorithm>
#include <cstdio>
#include <utility>

namespace stc {
namespace {
bool heads(const Editor &e, sptr_t line) { return e.send(SCI_GETFOLDLEVEL, line) & SC_FOLDLEVELHEADERFLAG; }

// The last line under one, which the highlighter reaches for this.
sptr_t last_under(const Editor &e, sptr_t line) { return e.send(SCI_GETLASTCHILD, line, -1); }

// Goes over the text up to a line, so its level is known, with no redraw.
void reach(const Editor &e, sptr_t line) { e.send(SCI_GETLASTCHILD, std::max<sptr_t>(0, line - 1), SC_FOLDLEVELNUMBERMASK); }

std::string line_text(const Editor &e, sptr_t line) {
    std::string text = e.range(e.send(SCI_POSITIONFROMLINE, line), e.send(SCI_GETLINEENDPOSITION, line));
    text.erase(0, std::min(text.find_first_not_of(" \t"), text.size()));
    return text;
}
}  // namespace

std::vector<sptr_t> Window::folds_of(const Editor &e) {
    std::vector<sptr_t> out;
    if (e.send(SCI_GETALLLINESVISIBLE)) return out;
    for (sptr_t line = e.send(SCI_CONTRACTEDFOLDNEXT, 0); line >= 0; line = e.send(SCI_CONTRACTEDFOLDNEXT, line + 1)) out.push_back(line);
    return out;
}

void Window::restore_folds(const Editor &e, const std::vector<sptr_t> &lines) {
    if (lines.empty()) return;
    reach(e, *std::max_element(lines.begin(), lines.end()));
    for (size_t i = lines.size(); i-- > 0;)  // The inner ones first.
        if (lines[i] < e.send(SCI_GETLINECOUNT) && heads(e, lines[i])) e.send(SCI_FOLDLINE, lines[i], SC_FOLDACTION_CONTRACT);
}

void Window::folds_changed(Group &g) {
    const Editor &e = g.view->edit;
    // A caret does not stay where nobody sees it.
    sptr_t line = e.line_of(e.send(SCI_GETCURRENTPOS));
    if (!e.send(SCI_GETLINEVISIBLE, line)) {
        while (line > 0 && !e.send(SCI_GETLINEVISIBLE, line)) {
            const sptr_t parent = e.send(SCI_GETFOLDPARENT, line);
            line = parent >= 0 && parent < line ? parent : line - 1;
        }
        e.send(SCI_GOTOPOS, e.send(SCI_GETLINEENDPOSITION, line));
    }
    sync_vbar(g);
    minimap_sync(g);
    schedule_session();
    if (trace) {
        std::string list;
        for (sptr_t l : folds_of(e)) list += (list.empty() ? "" : ",") + std::to_string(l + 1);
        std::fprintf(stderr, "folds %s\n", list.empty() ? "none" : list.c_str());
    }
}

void Window::fold_line(Group &g, sptr_t line, bool folded) {
    const Editor &e = g.view->edit;
    if (!heads(e, line) || bool(e.send(SCI_GETFOLDEXPANDED, line)) != folded) return;
    e.send(SCI_FOLDLINE, line, folded ? SC_FOLDACTION_CONTRACT : SC_FOLDACTION_EXPAND);
    folds_changed(g);
}

// Of each caret, the innermost part that is still open.
void Window::fold_here(bool folded) {
    Group &g = current();
    const Buffer *b = g.shown;
    if (!b || b->repl || b->results) return;
    const Editor &e = g.view->edit;
    bool any = false;
    for (sptr_t i = 0, n = e.send(SCI_GETSELECTIONS); i < n; ++i) {
        sptr_t line = e.line_of(e.send(SCI_GETSELECTIONNCARET, i));
        reach(e, line + 1);
        if (!heads(e, line) || (folded && !e.send(SCI_GETFOLDEXPANDED, line)))
            line = folded ? e.send(SCI_GETFOLDPARENT, line) : line;
        if (line < 0 || !heads(e, line) || bool(e.send(SCI_GETFOLDEXPANDED, line)) != folded) continue;
        e.send(SCI_FOLDLINE, line, folded ? SC_FOLDACTION_CONTRACT : SC_FOLDACTION_EXPAND);
        any = true;
    }
    if (any) folds_changed(g);
    else message(folded ? "Nothing to fold here." : "Nothing is folded here.");
}

// An outline: the outermost parts, but classes and the only part of a file stay
// open and show theirs.
void Window::fold_all(bool folded) {
    Group &g = current();
    const Buffer *b = g.shown;
    if (!b || b->repl || b->results) return;
    const Editor &e = g.view->edit;
    if (!folded) {
        e.send(SCI_FOLDALL, SC_FOLDACTION_EXPAND);
        e.send(SCI_SCROLLCARET);
        return folds_changed(g);
    }
    const sptr_t lines = e.send(SCI_GETLINECOUNT);
    e.send(SCI_COLOURISE, static_cast<uptr_t>(e.send(SCI_GETENDSTYLED)), -1);
    bool any = false;
    const std::function<void(sptr_t, sptr_t)> fold = [&](sptr_t from, sptr_t to) {
        std::vector<std::pair<sptr_t, sptr_t>> parts;
        for (sptr_t line = from; line <= to; ++line) {
            if (!heads(e, line)) continue;
            parts.emplace_back(line, last_under(e, line));
            line = std::max(line, parts.back().second);
        }
        for (const auto &[line, last] : parts) {
            const std::string text = line_text(e, line);
            const bool open = b->lang == Language::Python ? text.starts_with("class ")
                              : b->lang == Language::LaTeX ? text.starts_with("\\begin{document}")
                                                           : parts.size() == 1 && from == 0;
            if (open) {
                fold(line + 1, last);
                continue;
            }
            e.send(SCI_FOLDLINE, line, SC_FOLDACTION_CONTRACT);
            any = true;
        }
    };
    fold(0, lines - 1);
    if (!any) return message("Nothing to fold in this file.");
    folds_changed(g);
    e.send(SCI_SCROLLCARET);
}

// Go to Line, a search and the like may lead into a folded part.
void Window::show_folded_caret(Group &g) {
    const Editor &e = g.view->edit;
    if (e.send(SCI_GETALLLINESVISIBLE)) return;
    const sptr_t line = e.line_of(e.send(SCI_GETCURRENTPOS));
    // Text selected from a line that shows, as by Select All, does not open it.
    if (e.send(SCI_GETLINEVISIBLE, line) || e.send(SCI_GETLINEVISIBLE, e.line_of(e.send(SCI_GETANCHOR)))) return;
    e.send(SCI_ENSUREVISIBLE, line);
    e.send(SCI_SCROLLCARET);
    folds_changed(g);
}

void Window::fold_pointer(View &v, double x) {
    const Editor &e = v.edit;
    if (!e.send(SCI_GETMARGINWIDTHN, fold_margin)) return;
    int width = 0;
    for (int margin = change_margin; margin <= fold_margin; ++margin) width += static_cast<int>(e.send(SCI_GETMARGINWIDTHN, margin));
    const bool arrows = x >= 0 && x < width;
    if (arrows == std::exchange(v.fold_arrows, arrows)) return;
    v.group->win->set_margins(*v.group);
}

bool Window::fold_click(Group &g, double x, double y) {
    const Editor &e = g.view->edit;
    if (e.send(SCI_GETALLLINESVISIBLE)) return false;
    const sptr_t line = e.line_of(e.send(SCI_POSITIONFROMPOINT, static_cast<uptr_t>(x), static_cast<sptr_t>(y)));
    if (!heads(e, line) || e.send(SCI_GETFOLDEXPANDED, line)) return false;
    const sptr_t end = e.send(SCI_GETLINEENDPOSITION, line);
    const double from = double(e.send(SCI_POINTXFROMPOSITION, 0, end)), top = double(e.send(SCI_POINTYFROMPOSITION, 0, end));
    const double width = double(e.send(SCI_TEXTWIDTH, STYLE_FOLDDISPLAYTEXT, std::string(" \u2026 "))) + 6;
    if (x < from || x > from + width || y < top || y >= top + double(e.send(SCI_TEXTHEIGHT, line))) return false;
    fold_line(g, line, false);
    return true;
}

}  // namespace stc
