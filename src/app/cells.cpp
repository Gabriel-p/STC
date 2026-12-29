// Runs the selection, a "# %%" cell or the statement at the caret in a REPL
// tab, which stays open with its variables, as a notebook does.
#include "app/window.hpp"
#include "tools/blocks.hpp"
#include "tools/pycell.hpp"

#include <algorithm>
#include <cstdio>
#include <utility>

namespace stc {

// A prompt that runs, the last one used first, or a new one beside the file.
BufferPtr Window::cell_repl(const fs::path &file, int from) {
    const auto fits = [](const BufferPtr &b) { return b && b->repl && b->repl->interactive && !b->repl->ended; };
    if (BufferPtr b = last_repl.lock(); fits(b)) return b;
    for (auto it = buffers.rbegin(); it != buffers.rend(); ++it)
        if (fits(*it)) return *it;
    // The file stays in view, so with a single pane the REPL gets another.
    if (repl_group(from) == from && settings.python.open_repl_in_group != "false") {
        create_pane(*groups[static_cast<size_t>(from)], Direction::Right, false);
        focus_group(from);
    }
    open_repl(true, file, from);
    return last_repl.lock();
}

void Window::run_cell(bool advance) {
    Group &g = current();
    Buffer *b = g.shown;
    if (!b) return;
    if (b->lang != Language::Python || b->repl) return message(way_to("run_cell") + " runs Python code of a file in a prompt.");
    const Editor &e = g.view->edit;
    const std::string text = e.text();
    const sptr_t from = e.send(SCI_GETSELECTIONSTART), to = e.send(SCI_GETSELECTIONEND);
    size_t line = static_cast<size_t>(e.line_of(e.send(SCI_GETCURRENTPOS)));
    std::string code, what = "selection";
    std::optional<size_t> next;
    if (from != to) {
        // From the first letter on: the prompt takes no indentation.
        line = static_cast<size_t>(e.line_of(from));
        const std::string head = e.range(e.send(SCI_POSITIONFROMLINE, line), from);
        code = e.range(from, to);
        if (head.find_first_not_of(" \t") == std::string::npos) code = head + code;
        size_t skipped = 0;
        while (skipped < code.size() && code.find_first_not_of(" \t\r", skipped) != std::string::npos && code[code.find_first_not_of(" \t\r", skipped)] == '\n') {
            skipped = code.find('\n', skipped) + 1;
            ++line;
        }
        code = blocks::reindent(code.substr(skipped), {});
        while (!code.empty() && (code.back() == '\n' || code.back() == '\r')) code.pop_back();
    } else {
        std::optional<blocks::Lines> part = blocks::cell_at(text, line);
        what = "cell";
        if (!part) {
            part = blocks::statement_at(text, line);
            what = "statement";
        }
        if (!part) return message("There is no code from here on.");
        code = blocks::lines_of(text, *part);
        line = part->first;
        // Without cells the caret goes on to the next statement, as in Spyder.
        if (advance || what == "statement") next = part->last + 1;
        while (!code.empty() && std::string_view(" \t\r\n").find(code.back()) != std::string_view::npos) code.pop_back();
    }
    if (code.empty()) return message("There is no code to run here.");
    if (what == "statement" && next)
        if (const auto after = blocks::statement_at(text, *next); after && after->first >= *next) next = after->first;
    if (next && *next < static_cast<size_t>(e.send(SCI_GETLINECOUNT))) {
        e.send(SCI_GOTOLINE, *next);
        e.send(SCI_SCROLLCARET);
    }
    const int back = g.index;
    BufferPtr repl = cell_repl(b->path, back);
    if (!repl) return;
    if (!repl->repl->kept.empty()) fill_repl(repl);  // From the last session, and not shown yet: this starts its Python.
    if (!group_showing(repl.get()))  // Behind another tab.
        for (Group *other : shown_groups())
            for (size_t i = 0; i < other->tabs.size(); ++i)
                if (other->tabs[i].buf == repl && other->index != back) select(*other, static_cast<int>(i));
    if (focus != back) focus_group(back);
    if (trace) std::fprintf(stderr, "run %s line=%zu bytes=%zu\n", what.c_str(), line + 1, code.size());
    repl->repl->cells.push_back({std::move(code), b->path.empty() ? "<" + b->name() + ">" : b->path.string(), line + 1});
    feed_cells(repl.get());
}

// Sends the next one once Python waits at its prompt.
void Window::feed_cells(Buffer *b) {
    Repl &r = *b->repl;
    if (r.cells.empty() || !r.started || r.ended || !r.process.running()) return;
    std::string end;
    with_doc(b, [&](Editor &e) { end = e.range(std::max<sptr_t>(0, r.output_end - 5), r.output_end); });
    if (!end.ends_with(">>> ")) return;
    const Repl::Cell cell = std::move(r.cells.front());
    r.cells.pop_front();
    if (!std::exchange(r.cells_known, true)) {
        // Its answer is another prompt, after which the code comes.
        r.cells.push_front(cell);
        repl_output(b, {true, 0, ""});
        r.process.write(pycell::helper() + "\n");
        return;
    }
    repl_write(b, pycell::shown(cell.code));
    r.history.push(cell.code.find('\n') == std::string::npos ? cell.code : "");
    r.process.write(pycell::run(cell.code, cell.file, cell.line) + "\n");
    if (trace) std::fprintf(stderr, "cell sent line=%zu\n", cell.line);
}

}  // namespace stc
