// Hard Wrap: breaking lines at the ruler, those selected when it is turned on
// for a tab and then the one being typed. Or only those selected, once.
#include "app/window.hpp"
#include "editor/highlight.hpp"
#include "tools/hardwrap.hpp"

#include <SciLexer.h>
#include <algorithm>
#include <cstdio>
#include <utility>

namespace stc {
namespace {
hardwrap::Kind kind_of(Language lang) {
    using hardwrap::Kind;
    switch (lang) {
    case Language::Python: return Kind::Python;
    case Language::LaTeX: return Kind::LaTeX;
    case Language::BibTeX: return Kind::BibTeX;
    case Language::Ini: return Kind::Ini;
    case Language::Markdown: return Kind::Markdown;
    case Language::Rst: return Kind::Rst;
    case Language::Yaml: return Kind::Ini;
    case Language::Json:
    case Language::JavaScript:
    case Language::TypeScript:
    case Language::Html:
    case Language::Css: return Kind::Code;
    default: return Kind::Plain;
    }
}

std::string line_text(const Editor &e, sptr_t line) {
    return e.range(e.send(SCI_POSITIONFROMLINE, line), e.send(SCI_GETLINEENDPOSITION, line));
}

// Whether a line of Python is code only, as its colours tell. Reading the whole
// text for that would be felt in a large file, at every key.
bool only_code(const Editor &e, sptr_t line, const std::string &text) {
    const sptr_t start = e.send(SCI_POSITIONFROMLINE, line);
    if (text.find_first_of("#\"'") != std::string::npos || e.send(SCI_GETENDSTYLED) <= start) return false;
    const sptr_t style = e.send(SCI_GETSTYLEAT, start);
    return style != SCE_P_TRIPLE && style != SCE_P_TRIPLEDOUBLE && style != SCE_P_FTRIPLE && style != SCE_P_FTRIPLEDOUBLE;
}

// Leaves out the breaks in what only looks like a comment or a docstring: a text
// in quotes or of several lines can have lines that begin like one. The colours
// know. Without them the breaks stay as they are.
void only_prose(Editor &e, Language lang, std::vector<hardwrap::Break> &found) {
    if (found.empty() || (lang != Language::Python && lang != Language::Yaml && !is_web(lang)) || !e.send(SCI_GETLEXER)) return;
    const sptr_t end = e.send(SCI_GETLINEENDPOSITION, e.line_of(static_cast<sptr_t>(found.back().to)));
    if (e.send(SCI_GETENDSTYLED) < end) e.send(SCI_COLOURISE, e.send(SCI_GETENDSTYLED), end);
    std::erase_if(found, [&](const hardwrap::Break &b) {
        const int style = static_cast<int>(e.send(SCI_GETSTYLEINDEXAT, static_cast<sptr_t>(b.from)));
        const TextKind kind = stc::kind_of(lang, style);
        if (kind == TextKind::comment) return false;
        const size_t sign = b.prefix.find_first_not_of(" \t");
        return lang != Language::Python || kind != TextKind::string || (sign != std::string::npos && b.prefix[sign] == '#');
    });
}

// Breaks the lines from the first to the last of each pair, which are in order
// and apart. Gives the blanks that were at each break and the length of what
// begins the new line. Blanks before a caret in `typed` stay, as what comes
// next belongs after them.
std::vector<Buffer::Rest> break_lines(Editor &e, Language lang, int limit, const std::vector<std::pair<sptr_t, sptr_t>> &lines,
                                      const std::vector<sptr_t> &typed = {}) {
    std::vector<hardwrap::Range> ranges;
    for (const auto &[first, last] : lines)
        ranges.push_back({static_cast<size_t>(e.send(SCI_POSITIONFROMLINE, first)), static_cast<size_t>(e.send(SCI_GETLINEENDPOSITION, last))});
    // What a line is may depend on the one below it, such as the rule of a title.
    const sptr_t below = std::min(lines.back().second + 1, e.send(SCI_GETLINECOUNT) - 1);
    auto found = hardwrap::breaks(e.text_head(e.send(SCI_GETLINEENDPOSITION, below)), ranges, kind_of(lang), limit,
                                        static_cast<int>(e.send(SCI_GETTABWIDTH)));
    only_prose(e, lang, found);
    std::vector<Buffer::Rest> out;
    if (found.empty()) return out;
    for (auto &b : found)
        for (const sptr_t caret : typed)
            if (static_cast<size_t>(caret) > b.from && static_cast<size_t>(caret) <= b.to) b.from = static_cast<size_t>(caret);
    const sptr_t eol = e.send(SCI_GETEOLMODE);
    const std::string end = eol == SC_EOL_CRLF ? "\r\n" : eol == SC_EOL_CR ? "\r" : "\n";
    e.send(SCI_BEGINUNDOACTION);
    for (const auto &b : found) out.push_back({"", e.range(static_cast<sptr_t>(b.from), static_cast<sptr_t>(b.to)), b.prefix.size()});
    for (auto it = found.rbegin(); it != found.rend(); ++it) {
        const std::string text = end + it->prefix;
        e.send(SCI_SETTARGETRANGE, it->from, static_cast<sptr_t>(it->to));
        e.send(SCI_REPLACETARGET, text.size(), text);
    }
    e.send(SCI_ENDUNDOACTION);
    return out;
}

// The first and last line of each piece of text, in order and apart.
std::vector<std::pair<sptr_t, sptr_t>> lines_of(const Editor &e, const std::vector<std::pair<sptr_t, sptr_t>> &pieces) {
    std::vector<std::pair<sptr_t, sptr_t>> all, out;
    for (const auto &[from, to] : pieces) {
        if (from == to) continue;
        const sptr_t first = e.line_of(from);
        sptr_t last = e.line_of(to);
        if (last > first && e.send(SCI_POSITIONFROMLINE, last) == to) --last;  // It has nothing of that line.
        all.emplace_back(first, last);
    }
    std::sort(all.begin(), all.end());
    for (const auto &line : all)
        if (!out.empty() && line.first <= out.back().second) out.back().second = std::max(out.back().second, line.second);
        else out.push_back(line);
    return out;
}

std::vector<std::pair<sptr_t, sptr_t>> selected_lines(const Editor &e) {
    std::vector<std::pair<sptr_t, sptr_t>> chosen;
    for (sptr_t i = 0, n = e.send(SCI_GETSELECTIONS); i < n; ++i)
        chosen.emplace_back(e.send(SCI_GETSELECTIONNSTART, i), e.send(SCI_GETSELECTIONNEND, i));
    return lines_of(e, chosen);
}

// Which lines past the ruler Hard Wrap leaves as they are.
const char *left_whole(Language lang) {
    switch (kind_of(lang)) {
    case hardwrap::Kind::Python: return "in Python only comments and docstrings are";
    case hardwrap::Kind::Ini:
    case hardwrap::Kind::Code: return "in this kind of file only comments are";
    case hardwrap::Kind::Markdown:
    case hardwrap::Kind::Rst: return "titles, tables and code stay whole";
    default: return "there is no space to break them at";
    }
}
}  // namespace

int Window::wrap_column(const Buffer &b) const {
    if (b.repl || b.results || b.preview || b.reduced || b.lang == Language::Csv) return 0;
    return std::max(0, settings.get(b.lang).look.ruler);
}

bool Window::can_hard_wrap(const Buffer &b, const Editor &e) {
    if (b.repl || b.results || b.preview || e.send(SCI_GETREADONLY)) message("Hard wrap is for files that can be edited.");
    else if (b.reduced) message("Hard wrap is off for large files.");
    else if (b.lang == Language::Csv) message("The lines of a table cannot be broken.");
    else if (wrap_column(b) <= 0) message("Hard wrap breaks lines at the ruler, which is off for this file. The setting ruler gives its column.");
    else return true;
    return false;
}

void Window::show_hard_wrap() {
    const Buffer *b = current().shown;
    const int column = b && b->hard_wrap ? wrap_column(*b) : 0;
    const std::string text = column ? "Hard Wrap: " + std::to_string(column) : "";
    auto *label = GTK_LABEL(gtk_bin_get_child(GTK_BIN(wrap_label)));
    if (text == gtk_label_get_text(label)) return;
    gtk_label_set_text(label, text.c_str());
    if (column)
        gtk_widget_set_tooltip_text(wrap_label, ("Lines that you type past column " + std::to_string(column) +
                                                 " go on in the next one. Click to turn this off.").c_str());
    gtk_widget_set_visible(wrap_label, column > 0);
    if (trace) std::fprintf(stderr, "hard wrap shown %s\n", column ? text.c_str() : "none");
}

void Window::apply_hard_wrap() {
    Group &g = current();
    Buffer *b = g.shown;
    if (!b || !b->ready) return;
    Editor &e = g.view->edit;
    if (!can_hard_wrap(*b, e)) return;
    const auto lines = selected_lines(e);
    if (lines.empty()) return message("Select the text whose long lines are to be broken first.");
    const int limit = wrap_column(*b), tab = static_cast<int>(e.send(SCI_GETTABWIDTH));
    b->hard_line = -1;
    b->hard_rest.clear();
    const std::string at = "column " + std::to_string(limit);
    if (const size_t more = break_lines(e, b->lang, limit, lines).size())
        return message("Hard wrap applied at " + at + " · " + std::to_string(more) + (more == 1 ? " line more" : " lines more"));
    const bool any = std::ranges::any_of(lines, [&](const auto &piece) {
        for (sptr_t line = piece.first; line <= piece.second; ++line)
            if (hardwrap::columns(line_text(e, line), tab) > static_cast<size_t>(limit)) return true;
        return false;
    });
    message(any ? "No line broken at " + at + ": " + left_whole(b->lang) : "No selected line goes past " + at);
}

void Window::toggle_hard_wrap() {
    Group &g = current();
    Buffer *b = g.shown;
    if (!b || !b->ready) return;
    if (b->hard_wrap) {
        b->hard_wrap = false;
        show_hard_wrap();
        schedule_session();
        return message("Hard wrap off");
    }
    Editor &e = g.view->edit;
    if (!can_hard_wrap(*b, e)) return;
    const int limit = wrap_column(*b);
    b->hard_wrap = true;
    show_hard_wrap();
    schedule_session();

    const auto lines = selected_lines(e);
    const size_t more = lines.empty() ? 0 : break_lines(e, b->lang, limit, lines).size();
    const std::string on = "Hard wrap on at column " + std::to_string(limit);
    if (lines.empty()) message(on);
    else message(on + (more ? " · " + std::to_string(more) + (more == 1 ? " line more" : " lines more") : " · No line to break"));
}

// After each character, also in a line that was too long before it.
void Window::hard_wrap_typed(Buffer *b, Editor &e, int ch) {
    if (ch == '\n' || ch == '\r' || b->reduced || b->repl || b->lang == Language::Csv) return;
    const int limit = settings.get(b->lang).look.ruler;
    // A list of completions would lose its place.
    if (limit <= 0 || e.send(SCI_AUTOCACTIVE) || e.send(SCI_SELECTIONISRECTANGLE)) return;
    const int tab = static_cast<int>(e.send(SCI_GETTABWIDTH));
    const bool blank = ch == ' ' || ch == '\t';
    std::vector<std::pair<sptr_t, sptr_t>> lines;
    std::vector<sptr_t> carets;
    for (sptr_t i = 0, n = e.send(SCI_GETSELECTIONS); i < n; ++i) {
        const sptr_t caret = e.send(SCI_GETSELECTIONNCARET, i), line = e.line_of(caret);
        if (blank) carets.push_back(caret);
        const std::string text = line_text(e, line);
        if (hardwrap::columns(text, tab) <= static_cast<size_t>(limit)) continue;
        if (b->lang != Language::Python || force_plain || !only_code(e, line, text)) lines.emplace_back(line, line);
    }
    if (lines.empty()) return;
    std::sort(lines.begin(), lines.end());
    lines.erase(std::unique(lines.begin(), lines.end()), lines.end());

    // Text typed inside a line pushes one word after the other to the next.
    // They go to the same line and not to one each: what an earlier break
    // made of this line is put together before it is broken again.
    const sptr_t line = lines.front().first;
    const auto count = static_cast<sptr_t>(b->hard_rest.size());
    bool ours = lines.size() == 1 && line == b->hard_line && line + count < e.send(SCI_GETLINECOUNT);
    for (sptr_t i = 0; ours && i < count; ++i) ours = line_text(e, line + 1 + i) == b->hard_rest[static_cast<size_t>(i)].text;
    e.send(SCI_BEGINUNDOACTION);
    if (ours)
        for (sptr_t i = count; i-- > 0;) {
            const Buffer::Rest &r = b->hard_rest[static_cast<size_t>(i)];
            e.send(SCI_SETTARGETRANGE, e.send(SCI_GETLINEENDPOSITION, line + i), e.send(SCI_POSITIONFROMLINE, line + i + 1) + static_cast<sptr_t>(r.prefix));
            e.send(SCI_REPLACETARGET, r.blanks.size(), r.blanks);
        }
    auto made = break_lines(e, b->lang, limit, lines, carets);
    e.send(SCI_ENDUNDOACTION);
    b->hard_line = -1;
    b->hard_rest.clear();
    if (made.empty()) return;
    if (lines.size() == 1) {
        // Only what is below the caret, which may have gone to a later line.
        b->hard_line = e.line_of(e.send(SCI_GETCURRENTPOS));
        const auto above = std::clamp<sptr_t>(b->hard_line - line, 0, static_cast<sptr_t>(made.size()));
        made.erase(made.begin(), made.begin() + above);
        for (size_t i = 0; i < made.size(); ++i) made[i].text = line_text(e, b->hard_line + 1 + static_cast<sptr_t>(i));
        b->hard_rest = std::move(made);
    }
    e.send(SCI_CHOOSECARETX);
    e.send(SCI_SCROLLCARET);
}

// The lines a paste, or a suggestion taken whole, made too long or brought.
void Window::hard_wrap_pasted(Buffer *b, Editor &e) {
    std::vector<std::pair<sptr_t, sptr_t>> pieces;
    for (const auto &[from, length] : std::exchange(b->pasted, {})) pieces.emplace_back(from, from + length);
    const int limit = settings.get(b->lang).look.ruler;
    if (b->reduced || b->repl || b->lang == Language::Csv || limit <= 0) return;
    const auto lines = lines_of(e, pieces);
    if (lines.empty()) return;
    b->hard_line = -1;
    b->hard_rest.clear();
    const size_t more = break_lines(e, b->lang, limit, lines).size();
    if (trace) std::fprintf(stderr, "hard wrap pasted more=%zu\n", more);
}

}  // namespace stc
