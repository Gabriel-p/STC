// Who Changed This Line: the last commit that touched the line with the caret.
#include "app/window.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <utility>

namespace stc {
namespace {
constexpr int kBlameMs = 20000;

// When, and how long ago.
std::string date_text(int64_t seconds) {
    const int64_t days = (g_get_real_time() / G_USEC_PER_SEC - seconds) / 86400;
    const auto some = [](int64_t n, const char *what) { return " · " + std::to_string(n) + " " + what + (n == 1 ? "" : "s") + " ago"; };
    return when_text(seconds * 1000) + (days < 7 ? "" : days < 31 ? some(days, "day") : days < 365 ? some(days / 30, "month") : some(days / 365, "year"));
}
}  // namespace

void Window::blame_line() {
    Group &g = current();
    Buffer *b = g.shown;
    if (!b || b->path.empty() || b->repl || b->results) return message("This tab has no file.");
    if (b->preview || b->reduced) return message("This file is too large to look for that.");
    struct Work {
        std::string text, answer, problem;
        size_t line = 0;
    };
    auto work = std::make_shared<Work>();
    const Editor &e = g.view->edit;
    const sptr_t pos = e.send(SCI_GETCURRENTPOS);
    work->line = static_cast<size_t>(e.line_of(pos));
    work->text = e.text();
    background([work, path = b->path] {
        std::error_code ec;
        const fs::path real = fs::canonical(path, ec), folder = real.parent_path();
        if (ec || git::top_of(folder).empty()) {
            work->problem = "This file is not in a git repository.";
            return;
        }
        const std::string name = "./" + real.filename().string();
        std::string error;
        const std::string old = git::run(folder, {"cat-file", "blob", "HEAD:" + name}, kBlameMs, error);
        if (!error.empty()) {
            work->problem = "Not committed yet.";
            return;
        }
        // The line in the last commit. Its number there is another when lines
        // were added or removed since, saved or not.
        const auto hunks = diff_lines(line_hashes(old), line_hashes(work->text));
        size_t line = work->line;
        std::ptrdiff_t moved = 0;
        for (const Hunk &h : hunks) {
            if (h.new_at > line) break;
            if (line < h.new_at + h.new_count) {
                work->problem = "Not committed yet.";
                return;
            }
            moved += static_cast<std::ptrdiff_t>(h.old_count) - static_cast<std::ptrdiff_t>(h.new_count);
        }
        line = static_cast<size_t>(static_cast<std::ptrdiff_t>(line) + moved);
        if (line >= line_hashes(old).size() || (old.ends_with('\n') && line + 1 == line_hashes(old).size())) {
            work->problem = "There is nothing on this line.";
            return;
        }
        const std::string n = std::to_string(line + 1);
        work->answer = git::run(folder, {"blame", "--no-textconv", "--porcelain", "-L", n + "," + n, "HEAD", "--", name}, kBlameMs, error);
        if (work->answer.empty()) work->problem = "git could not say: " + (error.empty() ? "it gave no answer." : error);
    }, [this, work, pos, serial = b->serial, revision = b->revision, index = g.index] {
        if (closed) return;
        if (!work->problem.empty()) {
            if (trace) std::fprintf(stderr, "blame none\n");
            return message(work->problem);
        }
        const std::string &a = work->answer;
        const auto field = [&](const std::string &name) {
            const size_t at = a.find("\n" + name + " ");
            if (at == std::string::npos) return std::string();
            const size_t from = at + name.size() + 2;
            return a.substr(from, a.find('\n', from) - from);
        };
        const std::string commit = a.substr(0, a.find(' ')).substr(0, 8), author = field("author"), what = field("summary");
        if (index >= columns) return;
        Group &g = *groups[static_cast<size_t>(index)];
        if (!g.shown || g.shown->serial != serial || g.shown->revision != revision) return;
        HoverCard card;
        card.docs = author + "\n" + date_text(std::strtoll(field("author-time").c_str(), nullptr, 10)) + "\n\n" + what;
        card.note = "Commit " + commit;
        const Editor &e = g.view->edit;
        const sptr_t line = e.line_of(pos), at = e.send(SCI_GETLINEINDENTPOSITION, line);
        card.span = {at, std::max(at, e.send(SCI_GETLINEENDPOSITION, line))};
        show_hover_card(g, pos, card, false);
        if (trace) std::fprintf(stderr, "blame %s %s: %s\n", commit.c_str(), author.c_str(), what.c_str());
    });
}

}  // namespace stc
