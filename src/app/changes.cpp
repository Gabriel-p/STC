// Marks beside the line numbers for lines that were added, modified or
// removed, as Sublime's mini diff shows them: compared with the version in
// git's index, or with the file as it was opened when git does not know it.
#include "app/changes.hpp"
#include "app/window.hpp"
#include "io/encoding.hpp"
#include "project/linediff.hpp"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <utility>

namespace stc {
namespace {
constexpr int kMarks = 1 << added_marker | 1 << modified_marker | 1 << removed_marker | 1 << removed_end_marker;
constexpr guint kPauseMs = 150;
constexpr sptr_t kLargeBytes = 1 << 20;
constexpr size_t kMostBytes = 32u << 20;

// Which marks each changed line gets, in line order.
std::vector<std::pair<sptr_t, int>> marks_for(const std::vector<Hunk> &hunks, size_t lines) {
    std::vector<std::pair<sptr_t, int>> out;
    auto put = [&](size_t line, int marker) {
        if (!out.empty() && out.back().first == static_cast<sptr_t>(line)) out.back().second |= 1 << marker;
        else out.emplace_back(static_cast<sptr_t>(line), 1 << marker);
    };
    for (const Hunk &h : hunks) {
        for (size_t i = 0; i < h.new_count; ++i) put(h.new_at + i, h.old_count ? modified_marker : added_marker);
        if (!h.new_count) {
            if (h.new_at) put(h.new_at - 1, removed_end_marker);
            if (h.new_at < lines) put(h.new_at, removed_marker);
        }
    }
    return out;
}
}  // namespace

std::optional<std::string> read_opened(const fs::path &path) {
    std::error_code ec;
    std::ifstream in(path, std::ios::binary);
    if (!in || fs::file_size(path, ec) > kMostBytes || ec) return std::nullopt;
    std::string text(std::istreambuf_iterator<char>(in), {});
    if (!to_utf8(text)) return std::nullopt;
    if (text.starts_with("\xef\xbb\xbf")) text.erase(0, 3);
    return text;
}

ChangeBase read_change_base(const fs::path &path, const std::shared_ptr<const Packed> &opened) {
    ChangeBase base;
    std::error_code ec;
    fs::path file = fs::canonical(path, ec);  // git keeps a link as its target's name.
    if (ec) file = path;  // Deleted, but it may still be known what it was.
    std::string text;
    if (!git::top_of(file.parent_path()).empty()) {
        // Reads one object: no hooks, filters or background programs.
        std::string error;
        text = git::run(file.parent_path(), {"cat-file", "blob", ":./" + file.filename().string()}, 5000, error);
        base.git = base.found = error.empty() && !text.starts_with("version https://git-lfs");
    }
    if (!base.found) {
        auto before = opened ? opened->text() : read_opened(file);
        if (!before) return base;
        base.found = true;
        base.opened = opened != nullptr;
        base.text = std::move(*before);
        base.lines = line_hashes(base.text);
        return base;
    }
    if (text.size() > kMostBytes) return {};
    if (!to_utf8(text)) return {};
    std::string_view shown = text;
    if (shown.starts_with("\xef\xbb\xbf")) shown.remove_prefix(3);
    base.lines = line_hashes(shown);
    base.text = shown;
    return base;
}

// The text as it was opened is kept from its first change on, when it still is
// in the editor: the file may be another by the time it is asked for. Also if git
// knows the file, which may end, and is not known yet right after Save As.
void Window::keep_opened(Buffer *b, Editor &e, const SCNotification *n) {
    if (!std::exchange(b->as_opened, false) || b->opened || b->path.empty() || b->reduced || b->preview || b->results || b->repl) return;
    try {
        std::string text = e.text();
        const auto at = static_cast<size_t>(n->position), size = static_cast<size_t>(n->length);
        if (n->modificationType & SC_MOD_INSERTTEXT) text.erase(at, size);
        else if (n->text) text.insert(at, n->text, size);
        else return;
        set_opened(b, std::move(text));
    } catch (const std::bad_alloc &) {
    }  // Then it is compared with the file.
}

void Window::set_opened(Buffer *b, std::string text) {
    const auto plain = std::make_shared<const Packed>(std::move(text));
    b->opened = plain;
    auto small = std::make_shared<std::shared_ptr<const Packed>>();
    background([plain, small] {
        try {
            *small = std::make_shared<const Packed>(Packed::smaller(*plain));
        } catch (const std::bad_alloc &) {
        }
    }, [this, plain, small, serial = b->serial] {
        if (closed || !*small || !(*small)->packed) return;
        for (auto &b : buffers)
            if (b->serial == serial && b->opened == plain) b->opened = *small;
    });
}

// For a text that differs from the file from the start: what is on the disk now.
void Window::read_opened_soon(Buffer *b) {
    if (b->path.empty() || b->reduced || b->preview) return;
    auto text = std::make_shared<std::optional<std::string>>();
    background([text, path = b->path] {
        try {
            *text = read_opened(path);
        } catch (const std::bad_alloc &) {
        }
    }, [this, text, serial = b->serial, path = b->path] {
        if (closed || !*text) return;
        for (auto &b : buffers)
            if (b->serial == serial && b->path == path && !b->opened) set_opened(b.get(), std::move(**text));
    });
}

bool Window::shows_changes(const Buffer *b) const {
    return b && (settings.mini_diff || !b->open_hunks.empty()) && b->ready && b->doc && !b->path.empty() && !b->reduced && !b->preview &&
           !b->results && !b->repl;
}

// Compares the shown files again soon. stale: what they are compared with may
// have changed too, by a save, a commit or a checkout.
void Window::schedule_changes(bool stale) {
    if (closed) return;
    if (stale)
        for (auto &b : buffers) b->base_stale = true;
    if (stale) schedule_branch(true);
    if (!first_paint || changes_timer) return;
    changes_timer = g_timeout_add_full(G_PRIORITY_LOW, kPauseMs, [](gpointer data) -> gboolean {
        auto *w = static_cast<Window *>(data);
        w->changes_timer = 0;
        for (Group *g : w->shown_groups()) w->update_changes(g->shown);
        return G_SOURCE_REMOVE;
    }, this, nullptr);
}

void Window::update_changes(Buffer *b) {
    if (closed || !b) return;
    if (!shows_changes(b)) {
        if (b->base) {
            b->base.reset();
            b->base_stale = true;
            draw_changes(b, {});
        }
        return;
    }
    if (b->diff_busy) return;  // It looks again when it is done.
    if (!b->base_stale && b->diffed == b->revision) return;
    const bool read = b->base_stale;
    auto text = std::make_shared<std::string>();
    // Copying a large text would be felt by a key pressed as the file appears,
    // or at every pause between keys.
    if ((read || b->base) && (g_get_monotonic_time() < b->changes_after || typing_recently())) {
        sptr_t length = 0;
        with_doc(b, [&](Editor &e) { length = e.send(SCI_GETLENGTH); });
        if (length > kLargeBytes) return schedule_changes(false);
    }
    if (read || b->base) with_doc(b, [&](Editor &e) { *text = e.text(); });
    b->diff_busy = true;
    b->base_stale = false;
    struct Result {
        ChangeBase base;
        std::vector<Hunk> hunks;
        std::vector<std::pair<sptr_t, int>> marks;
        size_t added = 0, modified = 0, removed = 0;  // Lines, lines and places.
    };
    auto result = std::make_shared<Result>();
    background([result, text, read, path = b->path, base = b->base, opened = b->opened] {
        if (read) result->base = read_change_base(path, opened);
        const std::vector<uint64_t> *before = read ? (result->base.found ? &result->base.lines : nullptr) : base.get();
        if (!before || text->size() > kMostBytes) return;
        const auto lines = line_hashes(*text);
        result->hunks = diff_lines(*before, lines);
        result->marks = marks_for(result->hunks, lines.size());
        for (const Hunk &h : result->hunks) (h.old_count ? result->modified : result->added) += h.new_count, result->removed += !h.new_count;
    }, [this, result, read, serial = b->serial, revision = b->revision, began = g_get_monotonic_time()] {
        if (closed) return;
        const auto it = std::find_if(buffers.begin(), buffers.end(), [&](const auto &p) { return p->serial == serial; });
        if (it == buffers.end()) return;
        Buffer *b = it->get();
        b->diff_busy = false;
        if (read) {
            if (result->base.found) b->base = std::make_shared<std::vector<uint64_t>>(std::move(result->base.lines));
            else b->base.reset();
            b->base_git = result->base.git;
            // Shown changes are of the version before: they are looked up anew.
            if (!b->open_hunks.empty() && b->base_text && *b->base_text != result->base.text) hide_inline_diffs(b);
        }
        if (b->revision != revision) return schedule_changes(false);  // Edited meanwhile.
        b->diffed = revision;
        if (!b->open_hunks.empty()) draw_inline_diffs(b, result->hunks);
        const bool drawn = settings.mini_diff && shows_changes(b) && draw_changes(b, result->marks);
        if (trace && (drawn || read))
            std::fprintf(stderr, "changes %s against=%s added=%zu modified=%zu removed=%zu us=%ld\n", b->name().c_str(),
                         !read ? "same" : !b->base ? "none" : result->base.git ? "git" : result->base.opened ? "opened" : "disk", result->added,
                         result->modified, result->removed, long(g_get_monotonic_time() - began));
        if (b->base_stale) schedule_changes(false);
    });
}

// Touches only the lines whose marks differ. Scintilla moves marks along with
// their lines while text is edited.
bool Window::draw_changes(Buffer *b, const std::vector<std::pair<sptr_t, int>> &marks) {
    for (Group *g : every_group())
        if (g->shown == b) g->view->edit.shape_removals();
    bool changed = false;
    with_doc(b, [&](Editor &e) {
        auto set = [&](sptr_t line, int have, int want) {
            if (have == want) return;
            changed = true;
            for (int m : {added_marker, modified_marker, removed_marker, removed_end_marker}) {
                if (have >> m & 1)
                    while (e.send(SCI_MARKERGET, line) >> m & 1) e.send(SCI_MARKERDELETE, line, m);  // Joined lines keep both.
                if (want >> m & 1) e.send(SCI_MARKERADD, line, m);
            }
        };
        size_t next = 0;
        sptr_t line = 0;
        while (true) {
            line = e.send(SCI_MARKERNEXT, line, kMarks);
            while (next < marks.size() && (line < 0 || marks[next].first < line)) {
                set(marks[next].first, 0, marks[next].second);
                ++next;
            }
            if (line < 0) break;
            int want = 0;
            if (next < marks.size() && marks[next].first == line) want = marks[next++].second;
            set(line, static_cast<int>(e.send(SCI_MARKERGET, line)) & kMarks, want);
            ++line;
        }
    });
    return changed;
}

}  // namespace stc
