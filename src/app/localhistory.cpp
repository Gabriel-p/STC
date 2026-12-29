// A copy of each file at every save, to go back without a commit.
#include "io/history.hpp"
#include "app/window.hpp"
#include "io/encoding.hpp"
#include "project/linediff.hpp"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <utility>

namespace stc {
namespace {
history::Limits limits_of(const Settings &s) {
    history::Limits l;
    l.days = s.history_days;
    return l;
}

std::string size_text(uint64_t bytes) {
    char *text = g_format_size(bytes);
    std::string out = text;
    g_free(text);
    return out;
}
}  // namespace

// Today 14:32, Yesterday 09:10, Monday 18:00, 3 November 2026 12:00: in English,
// as the rest of the window, whatever the system's language.
std::string when_text(int64_t ms) {
    static constexpr const char *days[] = {"Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday", "Sunday"};
    static constexpr const char *months[] = {"January", "February", "March", "April", "May", "June", "July", "August", "September", "October", "November", "December"};
    GDateTime *at = g_date_time_new_from_unix_local(ms / 1000), *now = g_date_time_new_now_local();
    if (!at) {
        g_date_time_unref(now);
        return "some day";
    }
    GDateTime *midnight = g_date_time_new_local(g_date_time_get_year(now), g_date_time_get_month(now), g_date_time_get_day_of_month(now), 0, 0, 0);
    const GTimeSpan before = g_date_time_difference(midnight, at);
    std::string out;
    if (before <= 0) out = "Today";
    else if (before <= G_TIME_SPAN_DAY) out = "Yesterday";
    else if (before <= 6 * G_TIME_SPAN_DAY) out = days[g_date_time_get_day_of_week(at) - 1];
    else out = std::to_string(g_date_time_get_day_of_month(at)) + " " + months[g_date_time_get_month(at) - 1] + " " + std::to_string(g_date_time_get_year(at));
    char clock[16];
    std::snprintf(clock, sizeof clock, " %02d:%02d", g_date_time_get_hour(at), g_date_time_get_minute(at));
    for (GDateTime *t : {at, now, midnight}) g_date_time_unref(t);
    return out + clock;
}

bool Window::keeps_history(const Buffer *b) const { return settings.local_history && b && !b->repl && !b->results && !b->preview && !b->reduced; }

std::shared_future<bool> Window::keep_version(const fs::path &path, std::shared_ptr<const std::string> text, int trouble) {
    if (!keeper) keeper = std::make_unique<Serial>();
    const bool prune = !std::exchange(history_pruned, true);
    auto reason = std::make_shared<int>(0);
    auto made = std::make_shared<std::promise<bool>>();
    std::shared_future<bool> kept = made->get_future().share();
    keeper->post([made, root = history_folder(), path, text = std::move(text), limits = limits_of(settings), prune, reason, now = g_get_real_time() / 1000] {
        if (!history::add(root, path, *text, now, limits)) *reason = errno ? errno : EIO;
        made->set_value(!*reason);
        if (prune) history::prune(root, now, limits);
    }, [this, path, reason, trouble] {
        if (closed) return;
        // That was there before the first save, or came from another program.
        if (trouble && !*reason)
            message(path.filename().string() + " is saved, but the local history lacks the text from before: " + describe_errno(trouble) + ".");
        if (!*reason) {
            history_fails = false;
            if (trace) std::fprintf(stderr, "history kept %s\n", path.filename().c_str());
        } else if (!std::exchange(history_fails, true)) {
            message(path.filename().string() + " is saved, but the local history cannot keep a copy: " + describe_errno(*reason) + ".");
        }
    });
    return kept;
}

void Window::show_local_history() {
    Buffer *b = current().shown;
    if (!b || b->path.empty() || b->repl || b->results) return message("This tab has no file.");
    struct Row {
        history::Version version;
        size_t added = 0, removed = 0;
        bool same = false, compared = false;
    };
    struct Work {
        std::string text;
        std::vector<Row> rows;
    };
    auto work = std::make_shared<Work>();
    with_doc(b, [&](Editor &e) { work->text = e.text(); });
    if (keeper) keeper->drain();
    background([work, root = history_folder(), path = b->path] {
        // The copies have the byte order mark, which the editor leaves out.
        static constexpr std::string_view mark = "\xef\xbb\xbf";
        const std::string_view text = work->text;
        const uint64_t plain = fnv1a(text), marked = fnv1a(text, fnv1a(mark));
        const bool small = text.size() < (2u << 20);
        const auto now = small ? line_hashes(text) : std::vector<uint64_t>();
        std::string old;
        for (history::Version &v : history::list(root, path)) {
            Row row{std::move(v)};
            // How far it is from the text now. Enough of them for a list on a screen.
            const history::Version &had = row.version;
            row.same = (had.size == text.size() && had.hash == plain) || (had.size == text.size() + mark.size() && had.hash == marked);
            if (!row.same && small && had.size < (4u << 20) && work->rows.size() < 50 && history::read(had, old)) {
                const std::string_view was = std::string_view(old).starts_with(mark) ? std::string_view(old).substr(mark.size()) : old;
                for (const Hunk &h : diff_lines(line_hashes(was), now)) row.added += h.new_count, row.removed += h.old_count;
                row.compared = true;
            }
            work->rows.push_back(std::move(row));
        }
    }, [this, work, serial = b->serial, name = b->name()] {
        if (closed || quitting) return;
        if (work->rows.empty())
            return message(settings.local_history ? "No versions of " + name + " yet. Each save keeps one." : "Local history is off. local_history=true under [files] in the settings turns it on.");
        palette_items.clear();
        for (const Row &r : work->rows) {
            const std::string when = when_text(r.version.when_ms);
            std::string hint = size_text(r.version.size);
            if (r.added || r.removed) hint = "since then +" + std::to_string(r.added) + " −" + std::to_string(r.removed) + " lines · " + hint;
            else if (r.same) hint = "as it is now · " + hint;
            else if (r.compared) hint = "other line ends since then · " + hint;  // They count for nothing above.
            if (trace) std::fprintf(stderr, "version %s\n", hint.c_str());
            palette_items.push_back({when, hint, [this, serial, file = r.version.file, when] {
                palette_items.clear();
                palette_items.push_back({"Open Beside", "the version of " + when + ", to look at and copy from", [this, serial, file, when] { show_version(serial, file, when, false); }});
                palette_items.push_back({"Restore", "puts its text into the tab; Undo brings the present one back", [this, serial, file, when] { show_version(serial, file, when, true); }});
                show_items("What to do with that version");
            }});
        }
        if (trace) std::fprintf(stderr, "history listed %zu\n", work->rows.size());
        show_items("Versions of " + name);
    });
}

void Window::show_version(uint64_t serial, const fs::path &version, const std::string &when, bool restore) {
    auto text = std::make_shared<std::string>();
    auto ok = std::make_shared<bool>(false);
    background([text, ok, version] {
        // Its size is in its name.
        history::Version v;
        v.file = version;
        long long ms = 0;
        unsigned long long size = 0;
        if (std::sscanf(version.filename().c_str(), "%lld-%llu-", &ms, &size) != 2) return;
        v.size = size;
        *ok = history::read(v, *text);
    }, [this, text, ok, serial, when, restore] {
        if (closed || quitting) return;
        const auto it = std::find_if(buffers.begin(), buffers.end(), [&](const auto &p) { return p->serial == serial; });
        if (!*ok) return message("That version could not be read.");
        if (it == buffers.end() || !(*it)->ready) return;
        const BufferPtr b = *it;
        if (std::string_view(*text).starts_with("\xef\xbb\xbf")) text->erase(0, 3);
        if (restore) {
            if (b->preview) return;
            with_doc(b.get(), [&](Editor &e) {
                const sptr_t line = e.line_of(e.send(SCI_GETCURRENTPOS));
                // Its line ends come with it, for Enter and for Undo too.
                const auto first = text->find_first_of("\r\n");
                const int eol = first == text->npos ? b->eol : (*text)[first] == '\n' ? SC_EOL_LF : text->compare(first, 2, "\r\n") ? SC_EOL_CR : SC_EOL_CRLF;
                const size_t before = b->revision;
                e.send(SCI_BEGINUNDOACTION);
                e.send(SCI_TARGETWHOLEDOCUMENT);
                e.send(SCI_REPLACETARGETMINIMAL, text->size(), *text);
                if (b->revision != before && b->eol != eol) e.send(SCI_ADDUNDOACTION, LineEndStep{b->eol, eol}.token());
                e.send(SCI_ENDUNDOACTION);
                set_line_ends(b.get(), e, eol);
                e.send(SCI_GOTOLINE, std::min(line, e.send(SCI_GETLINECOUNT) - 1));
            });
            return message("The text is that of " + when + ". Save to keep it.");
        }
        ensure_groups(2);
        const auto order = ordered_groups();
        Group *into = nullptr;
        for (Group *g : order)
            if (g->index != focus && !into) into = g;
        if (!into) return;
        new_file(into);
        Buffer *copy = into->shown;
        if (!copy || copy == b.get() || !copy->ready) return;
        copy->label = b->name() + " (" + when + ")";
        set_language(copy, b->lang);
        copy->preview = true;  // Before its text comes, which the journal is then not told of.
        with_doc(copy, [&](Editor &e) {
            e.send(SCI_SETUNDOCOLLECTION, 0);
            e.send(SCI_SETTEXT, 0, *text);
            e.send(SCI_SETSAVEPOINT);
            e.send(SCI_SETREADONLY, 1);
        });
        set_dirty(copy, false);
        update_tabs(copy);
        title();
        refresh();
        if (trace) std::fprintf(stderr, "history opened bytes=%zu\n", text->size());
    });
}

void Window::forget_local_history() {
    Buffer *b = current().shown;
    if (!b || b->path.empty()) return message("This tab has no file.");
    if (!confirm("Delete the local history of “" + b->name() + "”?", "Its earlier versions cannot be brought back. The file stays as it is.", "_Delete")) return;
    if (!keeper) keeper = std::make_unique<Serial>();
    keeper->post([root = history_folder(), path = b->path] { history::forget(root, path); });
    b->kept_as = {};
    message("The local history of " + b->name() + " was deleted.");
}

}  // namespace stc
