// Python tabs from one session to the next. The session has where each ran, and
// a file of its own the text. A run stays as it ended: nothing runs again by
// itself. A prompt gets a new Python once its tab is shown.
#include "app/window.hpp"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <iterator>

namespace stc {
namespace {
constexpr sptr_t kKeptText = 2 << 20;   // The last bytes of the output.
constexpr guint kKeepSeconds = 30;      // Between copies while there is output.
}  // namespace

void Window::repl_changed(Buffer *b) {
    b->repl->unkept = true;
    if (repl_timer || quitting || closed || !keeps_repls()) return;
    repl_timer = g_timeout_add_seconds(kKeepSeconds, [](gpointer data) -> gboolean {
        auto *w = static_cast<Window *>(data);
        w->repl_timer = 0;
        w->keep_repls(true);
        return G_SOURCE_REMOVE;
    }, this);
}

// Writes the texts that changed, or only those that have no file yet.
void Window::keep_repls(bool all) {
    if (!keeps_repls() || !journal) return;
    std::error_code ec;
    for (auto &b : buffers) {
        if (!b->repl || !b->repl->kept.empty() || !b->repl->unkept) continue;
        const fs::path file = repl_text_file(b->id);
        if (!all && fs::exists(file, ec)) continue;
        if (fs::create_directories(file.parent_path(), ec)) fs::permissions(file.parent_path(), fs::perms::owner_all, ec);
        std::string text;
        with_doc(b.get(), [&](Editor &e) {
            const sptr_t end = b->repl->output_end;
            sptr_t from = end > kKeptText ? e.send(SCI_POSITIONFROMLINE, e.line_of(end - kKeptText) + 1) : 0;
            if (from > end || (from == 0 && end > kKeptText)) from = e.send(SCI_POSITIONAFTER, end - kKeptText);  // One long line.
            text = e.range(from, end);
        });
        b->repl->unkept = false;
        if (trace) std::fprintf(stderr, "repl kept bytes=%zu\n", text.size());
        journal->write_file(file, std::move(text));
    }
}

// Once another project has these tabs too, so that neither changes the other's.
void Window::repl_new_ids() {
    std::error_code ec;
    for (auto &b : buffers) {
        if (!b->repl) continue;
        b->id = Journal::new_id();
        b->repl->unkept = true;
        if (b->repl->kept.empty()) continue;
        const fs::path file = repl_text_file(b->id);
        fs::copy_file(b->repl->kept, file, ec);
        b->repl->kept = file;
    }
    schedule_session();
}

// Null when this computer does not have the text. A project file from somewhere
// else must neither start Python nor name another file.
BufferPtr Window::bring_repl(const std::string &id, bool prompt, bool running, const fs::path &cwd, const fs::path &file) {
    if (id.size() != 24 || id.find_first_not_of("0123456789abcdef") != std::string::npos || (!prompt && file.empty())) return nullptr;
    for (auto &b : buffers)
        if (b->id == id) return nullptr;
    const fs::path text = repl_text_file(id);
    std::error_code ec;
    if (!fs::is_regular_file(text, ec)) return nullptr;
    BufferPtr b = make_repl(prompt ? fs::path() : file, cwd);
    b->id = id;
    b->repl->kept = text;
    b->repl->ran_on = running;
    b->repl->ended = !(prompt && running);
    return b;
}

// Its text, when the tab is first shown.
void Window::fill_repl(const BufferPtr &b) {
    Repl &r = *b->repl;
    std::ifstream in(std::exchange(r.kept, {}), std::ios::binary);
    std::string text{std::istreambuf_iterator<char>(in), {}};
    r.unkept = false;
    const bool again = r.interactive && r.ran_on;
    if (again) text += "\n\n***STC was closed. This is a new Python, without the variables from before***\n";
    else if (r.ran_on) text += "\n***Python stopped when STC was closed***\n";
    repl_write(b.get(), text);
    r.unkept = r.ran_on;
    if (trace) std::fprintf(stderr, "repl back prompt=%d again=%d bytes=%zu\n", int(r.interactive), int(again), text.size());
    if (!again) return;
    launch_repl(b, {}, r.cwd);
    if (last_repl.expired()) last_repl = b;
}

}  // namespace stc
