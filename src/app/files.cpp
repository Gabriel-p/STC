#include "app/changes.hpp"
#include "app/process.hpp"
#include "app/window.hpp"
#include "io/history.hpp"
#include "io/encoding.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <thread>
#include <utility>

namespace stc {
namespace {
constexpr uint64_t checkpoint_bytes = 8 * 1024 * 1024;

fs::path normalize(const fs::path &path) {
    std::error_code ec;
    auto absolute = fs::absolute(path, ec);
    return (ec ? path : absolute).lexically_normal();
}

const char *trace_status(SaveJob::Status s) {
    switch (s) {
    case SaveJob::Ok: return "ok";
    case SaveJob::Conflict: return "conflict";
    case SaveJob::Exists: return "exists";
    case SaveJob::HardLinked: return "hardlinked";
    default: return "failed";
    }
}
}  // namespace

BufferPtr Window::make_buffer() {
    auto b = std::make_shared<Buffer>();
    b->serial = ++serial;
    b->id = Journal::new_id();
    b->minimap = settings.base.minimap;
    buffers.push_back(b);
    return b;
}

BufferPtr Window::find_buffer(const fs::path &path) {
    for (auto &b : buffers)
        if ((!b->path.empty() && b->path == path) || (b->saving && b->saving_to == path)) return b;
    const Stamp stamp = Stamp::of(path);
    if (!stamp.exists) return nullptr;
    for (auto &b : buffers)
        if (!b->path.empty() && b->disk.exists && b->disk.dev == stamp.dev && b->disk.ino == stamp.ino && same_file(b->path, path))
            return b;
    return nullptr;
}

void Window::OpenFiles::add(const BufferPtr &b) {
    const auto name = [&](const fs::path &path) {
        by_path.try_emplace(path.string(), b);
        if (const Stamp s = Stamp::of(path); s.exists) by_number.emplace(s.ino, std::pair(path, b));
    };
    if (!b->path.empty()) name(b->path);
    if (b->saving && b->saving_to != b->path) name(b->saving_to);
}

// The tab with a file, by whichever of its names. Looking changes nothing.
BufferPtr Window::text_of(const fs::path &path) {
    if (opening) {
        if (std::exchange(opening->stale, false)) {
            opening->by_path.clear();
            opening->by_number.clear();
            for (const auto &b : buffers) opening->add(b);
        }
        if (const auto it = opening->by_path.find(path.string()); it != opening->by_path.end()) return it->second;
        if (const Stamp stamp = Stamp::of(path); stamp.exists) {
            const auto [from, to] = opening->by_number.equal_range(stamp.ino);
            for (auto it = from; it != to; ++it)
                if (same_file(it->second.first, path)) return it->second.second;
            return nullptr;
        }
    }
    if (BufferPtr b = find_buffer(path)) return b;
    const auto others = other_texts_of(path, nullptr);
    return others.empty() ? nullptr : others.front();
}

// The tab whose file another program moved to that path, as far as can be
// told: its own name is gone, and the file is the version it read or saved, with
// the same bytes. A copy, or the other name of a file with two, can be that too.
BufferPtr Window::moved_to(const fs::path &path) {
    const Stamp stamp = Stamp::of(path);
    if (!stamp.exists) return nullptr;
    for (const BufferPtr &b : buffers)
        if (!b->path.empty() && b->disk.same(stamp) && b->ready && !under_way(b.get()) && !b->reloading && !Stamp::of(b->path).exists && holds(path, b->disk))
            return b;
    return nullptr;
}

void Window::take_along(const BufferPtr &b, const fs::path &path) {
    const std::string old = b->name();
    moved_on_disk(b->path, path);
    b->conflict = false;
    set_gone(b.get(), false);
    remember_recent(path);
    message(old + " was moved, and its tab is " + display_path(path) + " now.");
    if (opening) opening->stale = true;
}

bool Window::only_previewed(const Buffer *b) const {
    if (b->unsaved()) return false;
    for (Group *g : every_group())
        for (const auto &t : g->tabs)
            if (t.buf.get() == b && !t.transient) return false;
    return true;
}

// The other texts of the same file, also through a symbolic link to it or to its
// folder. A hard link is a file of its own, as saving takes it out.
std::vector<BufferPtr> Window::other_texts_of(const fs::path &path, const Buffer *b) {
    std::error_code ec;
    const Stamp stamp = Stamp::of(path);
    const fs::path real = stamp.exists ? fs::path() : fs::weakly_canonical(path, ec);
    const auto same = [&](const fs::path &p) {
        if (p.empty() || p == path) return !p.empty();
        const Stamp s = Stamp::of(p);
        if (s.exists != stamp.exists) return false;
        return s.exists ? s.dev == stamp.dev && s.ino == stamp.ino && same_file(p, path) : fs::weakly_canonical(p, ec) == real;
    };
    std::vector<BufferPtr> out;
    for (auto &other : buffers)
        if (other.get() != b && (same(other->path) || (other->saving && same(other->saving_to)))) out.push_back(other);
    return out;
}

// Whether Save As from another tab is writing the file of b now.
bool Window::being_replaced(const Buffer *b) {
    if (b->path.empty() || std::none_of(buffers.begin(), buffers.end(), [&](const BufferPtr &o) { return o.get() != b && o->saving && o->saving_to != o->path; }))
        return false;
    for (const auto &other : other_texts_of(b->path, b))
        if (other->saving && other->saving_to != other->path) return true;
    return false;
}

// A file has one text in a window. Save As over a file that is open in another
// tab replaces that text too, unless it would be lost.
bool Window::may_replace(const fs::path &target, const Buffer *b) {
    const auto others = other_texts_of(target, b);
    const auto busy = [](const BufferPtr &o) { return o->saving || o->reloading; };
    auto found = std::find_if(others.begin(), others.end(), busy);
    if (found == others.end()) found = std::find_if(others.begin(), others.end(), [](const BufferPtr &o) { return o->unsaved(); });
    if (found == others.end()) return true;
    const BufferPtr other = *found;
    const std::string name = target.filename().string();
    if (busy(other)) {
        message(name + " is being read or saved in another tab. Nothing was saved; try again in a moment.");
        return false;
    }
    ask("“" + name + "” has unsaved changes in another tab",
        "Nothing was saved, so that neither text is lost. Save or close that tab first, or choose another name.", {{"_OK", 0}}, 0);
    for (auto *g : shown_groups(&current()))
        for (size_t i = 0; i < g->tabs.size(); ++i)
            if (g->tabs[i].buf == other) return select(*g, static_cast<int>(i)), false;
    return false;
}

// After Save As: the tabs that had the old text of the file show the new one,
// or go if there is one with it in their pane. Says what became of them.
std::string Window::take_tabs(const BufferPtr &b) {
    std::string note;
    for (const BufferPtr &other : other_texts_of(b->path, b.get())) {
        if (other->unsaved() || other->saving || other->held) {  // Typed while the file was written.
            const bool wanted = std::exchange(other->held, false);
            if (wanted) other->queued.reset(), other->save_mark.reset();
            with_doc(other.get(), [&](Editor &e) { e.send(SCI_SETUNDOSAVEPOINT, static_cast<uptr_t>(-1)); });  // No step of it is on the disk now.
            set_dirty(other.get(), true);
            copilot_forget(other.get());
            other->path.clear();
            other->label.clear();
            other->untitled = ++untitled_count;
            other->disk = {};
            other->conflict = other->gone = false;
            other->opened.reset();
            other->base_stale = other->need_base = true;
            schedule_flush();
            update_tabs(other.get());
            note = "what you typed in its other tab is in " + other->name() + (wanted ? " and not saved" : "");
            if (wanted)
                for (auto &fn : std::exchange(other->after_save, {})) fn(false);
            continue;
        }
        for (Group *g : every_group()) {
            const auto at = [&](const BufferPtr &of) {
                const auto t = std::find_if(g->tabs.begin(), g->tabs.end(), [&](const Tab &t) { return t.buf == of; });
                return t == g->tabs.end() ? -1 : static_cast<int>(t - g->tabs.begin());
            };
            for (int old = at(other); old >= 0; old = at(other)) {
                int with = at(b);
                const bool front = g->active == old;
                if (with < 0) with = add_tab(*g, b, old + 1);
                if (front && g->index == focus) select(*g, with);
                else if (front) show(*g, with);
                drop_tab(*g, at(other));
            }
        }
        forget(other.get());
        note = "the tab with its old text is closed";
    }
    return note;
}

void Window::remember_recent(const fs::path &path) {
    std::erase(recent_files, path);
    recent_files.push_front(path);
    if (recent_files.size() > 50) recent_files.pop_back();
}

void Window::open_path(fs::path path, sptr_t line, sptr_t column, int group) {
    path = normalize(path);
    // A place in it asks for its text, as a search result does.
    std::error_code ec;
    if (line <= 0 && project_file::named(path) && (fs::is_regular_file(path, ec) || !fs::exists(path, ec)) && open_project(path)) return;
    BufferPtr b = text_of(path), glanced;
    if (!b || only_previewed(b.get())) {
        BufferPtr moved = moved_to(path);
        // Its changes were made to the file of that name, and only you know if this is it.
        if (moved && moved->dirty) {
            const bool take = !dialog_open && ask("Was “" + moved->name() + "” moved to “" + display_path(path) + "”?",
                "The old file is gone, and the new one has the text it had. Move its unsaved changes to the new file, "
                "or open that on its own and keep the changes in the old tab.", {{"Open on Its _Own", 0}, {"_Move Changes", 1}}, 0) == 1;
            if (closed) return;
            if (opening) opening->stale = true;
            b = text_of(path);  // The windows of a dialog's time are long.
            if (!take || moved_to(path) != moved) moved.reset();
        }
        if (moved) {
            take_along(moved, path);
            glanced = std::exchange(b, moved);
        }
    }
    if (group >= columns) group = -1;
    Group &g = group >= 0 ? ensure_group(group) : current();
    if (b) {
        Group *where = nullptr;
        int index = -1;
        for (auto *candidate : shown_groups(&g)) {
            for (size_t i = 0; i < candidate->tabs.size() && index < 0; ++i)
                if (candidate->tabs[i].buf == b) index = static_cast<int>(i);
            if (index >= 0) {
                where = candidate;
                break;
            }
        }
        if (!where) {
            where = &g;
            index = add_tab(g, b);
        }
        if (line > 0) b->jump = {line, column};
        keep_tab(b.get());  // Opening a previewed file keeps it.
        select(*where, index);
        if (line > 0 && b->ready && where->shown == b.get()) restore_state(*where, where->tabs[index]);
        if (glanced)  // The preview of the same file.
            for (Group *each : every_group()) close_preview(*each, glanced.get());
        return;
    }
    b = make_buffer();
    b->path = path;
    if (opening && !opening->stale) opening->add(b);
    b->lang = language_for(path);
    b->wrap = settings.get(b->lang).wrap || force_wrap;
    b->minimap = settings.get(b->lang).minimap;
    if (line > 0) b->jump = {line, column};
    const int index = add_tab(g, b);
    if (path != defaults_path()) remember_recent(path);
    select(g, index);
}

void Window::new_file(Group *into) {
    auto b = make_buffer();
    b->untitled = ++untitled_count;
    b->doc = util.send(SCI_CREATEDOCUMENT, 0, SC_DOCUMENTOPTION_DEFAULT);
    b->ready = true;
    b->wrap = settings.get(Language::Plain).wrap || force_wrap;
    b->minimap = settings.get(Language::Plain).minimap;
    Group &g = into ? *into : current();
    select(g, add_tab(g, b));
    if (trace) std::fprintf(stderr, "new file group=%d tabs=%zu\n", g.index, g.tabs.size());
}

void Window::setup(Editor &e, Buffer *b) {
    const Values &v = settings.get(b->lang);
    int tab = v.tab_size;
    bool spaces = v.spaces;
    if (v.detect && b->indent.tabs >= 0) {
        spaces = b->indent.tabs == 0;
        if (spaces && b->indent.width) tab = b->indent.width;
    }
    if (b->repl) spaces = false;  // Tab types a tab, as Python's prompt takes it.
    e.setup_document(b->lang, !b->reduced && !force_plain, b->eol, tab, spaces);
    if (b->lang == Language::Csv && !b->reduced && !force_plain) csv_setup(e, b);
    e.send(SCI_SETREADONLY, b->preview);
    if (b->results) e.send(SCI_SETUNDOCOLLECTION, 0);
    if (b->results || b->repl) e.send(SCI_SETPROPERTY, reinterpret_cast<uptr_t>("fold"), std::string("0"));
    if (b->from_journal) {
        // Recovered text differs from the disk version, with no undo history.
        e.send(SCI_SETUNDOSAVEPOINT, static_cast<uptr_t>(-1));
        b->from_journal = false;
        b->dirty = true;
        update_tabs(b);
    }
    b->setup_done = true;
}

void Window::forget_problems(Buffer *b) {
    if (b->diagnostics.empty()) return;
    b->diagnostics.clear();
    if (b->doc) draw_diagnostics(b);
}

void Window::set_language(Buffer *b, Language lang) {
    if (b->reduced) return message("Highlighting is off for large files.");
    python_untrack(b);
    b->lang = lang;
    b->table_guessed = false;
    if (lang != Language::Csv) b->table_chosen = false;
    if (!b->user_settings) forget_problems(b);
    b->setup_done = false;
    with_doc(b, [&](Editor &e) { setup(e, b); });
    for (Group *g : every_group())
        if (g->shown == b) apply_look(*g, false);
    python_track(b);
    lint_soon(b, 60);
    refresh();
}

// Text without highlighting needs no room for styles, which would double it.
Scintilla::ILoader *Window::make_loader(uint64_t size) {
    int options = SC_DOCUMENTOPTION_DEFAULT;
    if (size > reduced_bytes) options |= SC_DOCUMENTOPTION_STYLES_NONE;
    if (size > 1u << 30) options |= SC_DOCUMENTOPTION_TEXT_LARGE;
    return reinterpret_cast<Scintilla::ILoader *>(util.send(SCI_CREATELOADER, 0, options));
}

// Whether its text is what its file had when that was last read or saved.
bool Window::is_disk_text(Buffer *b) {
    std::string text = b->bom ? "\xef\xbb\xbf" : "";
    with_doc(b, [&](Editor &e) { text += e.text(); });
    return from_utf8(text, b->charset) && content_hash(text) == b->disk.content;
}

void Window::load(const BufferPtr &b) {
    if (trace) std::fprintf(stderr, "load %s\n", b->name().c_str());
    b->loading = b->settling = true;
    if (startup_text.empty() && active_buffer() == b.get()) message("Opening " + b->name() + "…");
    std::weak_ptr<Buffer> weak = b;
    auto *loader = make_loader(b->from_journal ? b->meta.base_size
                                               : Stamp::of(b->path.empty() ? b->origin : b->path).size);
    if (!loader) {
        b->loading = false;
        b->failed = true;
        message("The editor could not allocate a document.");
        return settled(b);
    }
    if (b->from_journal) {
        journal->recover(b->meta, loader, [this, weak, loader](const Journal::Recovery &got) {
            auto b = weak.lock();
            if (!b || closed) {
                loader->Release();
                return;
            }
            b->loading = false;
            if (!got.error.empty()) {
                loader->Release();
                b->dirty = false;
                b->gen = 0;  // Closing the tab must not delete what could not be read.
                update_tabs(b.get());
                message(b->name() + ": " + got.error);
                return load_failed(b);
            }
            b->partial = got.lost.empty() ? b->meta.partial : got.lost;
            b->doc = reinterpret_cast<sptr_t>(loader->ConvertToDocument());
            b->bom = b->meta.bom;
            b->charset = b->meta.charset;
            b->reduced = b->meta.base_size > reduced_bytes;
            if (!got.follows || b->partial != b->meta.partial) {
                b->need_base = true;  // Its log takes no more edits, or has to tell that some are gone, so a new one starts.
                schedule_flush();
            }
            b->eol = b->meta.eol;
            b->disk = b->meta.disk;
            Stamp now;
            if (!b->path.empty()) {
                now = Stamp::of(b->path);
                b->conflict = b->disk.exists ? !now.same(b->disk) : now.exists;
                if (now.exists) read_opened_soon(b.get());
            }
            loaded(b);
            set_gone(b.get(), b->disk.exists && !now.exists);
            // Text that was kept only because its file was gone is not a change of yours.
            if (b->conflict && !under_way(b.get()) && b->disk.exists && b->disk.content && b->partial.empty() && got.lost.empty() && is_disk_text(b.get())) {
                b->conflict = b->gone;
                with_doc(b.get(), [](Editor &e) { e.send(SCI_SETSAVEPOINT); });
                set_dirty(b.get(), false);
            }
            auto report_lost = [this, lost = got.lost](const BufferPtr &b) {
                if (!lost.empty()) message("The last edits of " + b->name() + " could not be recovered: " + lost + ".");
            };
            auto report = [this, report_lost](const BufferPtr &b) {
                if (trace)
                    std::fprintf(stderr, "recovered %s conflict=%d\n", b->name().c_str(), int(b->conflict));
                if (b->gone) {
                    message(b->name() + " was deleted or moved on disk. Save to recreate it.");
                } else if (b->conflict) {
                    message("Recovered unsaved text for " + b->name()
                            + ". The file on disk changed since; saving will ask before overwriting.");
                    if (b->crashed && b->when_settled.empty()) compare_with_disk(b);  // A save asks by itself.
                } else if (b->crashed) {
                    message("Recovered unsaved text for " + b->name() + ".");
                }
                report_lost(b);
            };
            size_t length = b->bom ? 3 : 0;
            with_doc(b.get(), [&](Editor &e) { length += e.send(SCI_GETLENGTH); });
            if (!b->conflict || !now.exists || (b->charset.empty() && now.size != length)) {
                report(b);
                if (!b->conflict) check_file(b);  // It can have other bytes with the same time.
                return settled(b);
            }
            // A crash between the rename and clearing the journal leaves the
            // recovered text already on disk; that buffer is simply saved.
            auto text = std::make_shared<std::string>(b->bom ? "\xef\xbb\xbf" : "");
            with_doc(b.get(), [&](Editor &e) { *text += e.text(); });
            auto same = std::make_shared<bool>(false);
            background([text, same, file = b->path, charset = b->charset] {
                if (!from_utf8(*text, charset)) return;
                std::ifstream in(file, std::ios::binary);
                std::string data(text->size(), '\0');
                *same = in.read(data.data(), data.size()) && in.peek() == EOF && data == *text;
            }, [this, weak, text, same, now, report, report_lost] {
                auto b = weak.lock();
                if (!b || closed) return;
                if (!*same || !Stamp::of(b->path).exactly(now)) {
                    report(b);
                    return settled(b);
                }
                b->disk = now;
                b->disk.content = content_hash(*text);
                b->conflict = b->held = false;
                b->partial.clear();
                b->queued.reset();
                b->save_mark.reset();
                with_doc(b.get(), [](Editor &e) { e.send(SCI_SETSAVEPOINT); });
                set_dirty(b.get(), false);
                for (auto &fn : std::exchange(b->after_save, {})) fn(true);  // There is nothing left to write.
                if (trace) std::fprintf(stderr, "recovered %s saved=1\n", b->name().c_str());
                message(b->name() + " was saved before STC stopped.");
                report_lost(b);
                settled(b);
            });
        });
        return;
    }
    if (b->path == defaults_path()) write_defaults();
    auto job = std::make_shared<LoadJob>();
    job->file = b->path.empty() ? b->origin : b->path;
    job->loader = loader;
    background([job] { job->run(); }, [this, job, weak] {
        auto b = weak.lock();
        if (!b || closed) return;
        b->loading = false;
        if (!job->error.empty()) {
            std::error_code ec;
            const auto folder = job->file.parent_path();
            if (job->error == "File not found." && !b->path.empty() && fs::is_directory(folder, ec)) {
                // Like Sublime, a missing name becomes a new file saved on request.
                b->doc = reinterpret_cast<sptr_t>(job->take());
                b->disk = {};
                loaded(b);
                message(b->name() + " is a new file.");
                return settled(b);
            }
            b->failed = true;
            message(b->name() + ": " + job->error);
            if (trace) std::fprintf(stderr, "open failed %s\n", job->error.c_str());
            for (Group *g : every_group())
                for (int i = static_cast<int>(g->tabs.size()) - 1; i >= 0; --i)
                    if (g->tabs[i].buf == b) drop_tab(*g, i);
            forget(b.get());
            return;
        }
        b->doc = reinterpret_cast<sptr_t>(job->take());
        b->bom = job->bom;
        b->charset = job->charset;
        b->eol = job->eol;
        b->reduced = job->reduced;
        b->preview = job->preview || !b->label.empty() || b->path == defaults_path();
        b->indent = job->indent;
        b->disk = job->stamp;
        b->as_opened = true;
        loaded(b);
        if (active_buffer() == b.get() && std::exchange(startup_text, "").empty()) {
            if (b->path == defaults_path()) message("The defaults, for reference. Your own values go in settings-user.ini.");
            else if (b->preview) message("Read-only preview · Long lines clipped to 4 KiB");
            else if (b->reduced) message("Large file · Highlighting and wrap off");
            else clear_message();
        }
        settled(b);
    });
}

void Window::settled(const BufferPtr &b) {
    b->settling = false;
    release_held();
    for (auto &fn : std::exchange(b->when_settled, {})) fn();
    if (!closed) next_wish();
}

// The recovery log has its unsaved text, which cannot be read now.
void Window::load_failed(const BufferPtr &b) {
    b->failed = true;
    const auto dropped = std::exchange(b->when_ready, {});
    if (std::exchange(b->save_loaded, false)) {
        give_up(b.get());
        message("Not saved: the text of " + b->name() + " could not be recovered. Save again to retry, or close its tab to use the file on the disk.");
    }
    for (auto &fn : std::exchange(b->after_save, {})) fn(false);
    settled(b);
}

void Window::when_recovered(const std::vector<BufferPtr> &of, std::function<void(const std::string &failed)> then) {
    if (of.empty()) return then({});
    struct Wait {
        size_t left;
        std::string failed;
    };
    auto wait = std::make_shared<Wait>(Wait{of.size(), {}});
    for (const BufferPtr &b : of)
        b->when_settled.push_back([this, wait, then, weak = std::weak_ptr<Buffer>(b), name = b->name()] {
            const BufferPtr b = weak.lock();
            if (is_open(b) && !b->ready && wait->failed.empty()) wait->failed = name;
            if (!--wait->left && !closed && !quitting) then(wait->failed);
        });
    for (const BufferPtr &b : of)
        if (!b->loading && !b->ready) {
            b->failed = false;
            load(b);
        }
}

void Window::loaded(const BufferPtr &b) {
    b->ready = true;
    b->user_settings = b->path == settings_path();
    schedule_spell(60);
    lint_soon(b.get(), 60);
    if (b->user_settings) recheck_soon();
    csv_recognize(b.get());
    put_bookmarks(b.get(), std::exchange(b->kept_bookmarks, {}));
    bool shown = false;
    for (int pass = 0; pass < 2; ++pass) {
        for (Group *g : every_group()) {
            if ((pass == 0) != (g->index == focus)) continue;
            if (g->active >= 0 && g->active < static_cast<int>(g->tabs.size()) && g->tabs[g->active].buf == b) {
                if (g->index == focus) loaded_time = g_get_monotonic_time();
                show(*g, g->active);
                shown = true;
            } else if (g->home && g->want == b.get()) {
                show_tab_in(*g);
                shown = true;
            }
        }
    }
    if (!shown) with_doc(b.get(), [&](Editor &e) { setup(e, b.get()); });
    if (std::exchange(b->save_loaded, false)) save(b);  // Before anything is typed in it.
    painted = false;
    python_track(b.get());
    latex_loaded(b.get());
    for (auto &fn : std::exchange(b->when_ready, {})) fn();
}

void Window::forget(Buffer *b) {
    python_untrack(b);
    copilot_forget(b);
    for (auto &fn : std::exchange(b->after_save, {})) fn(false);
    const auto waiting = std::exchange(b->when_settled, {});
    journal_clean(b);
    if (b->repl) journal->remove_file(repl_text_file(b->id));
    for (Group *g : every_group()) release_views(*g, b);
    for (Group *g : every_group()) std::erase(g->recent, b);
    std::erase_if(buffers, [&](const BufferPtr &p) { return p.get() == b; });
    mark_tree_soon();
    for (auto &fn : waiting) fn();
}

// Modal before it opens, and not only while gtk_dialog_run has it, as GTK does by
// itself. Under Wayland that change at its end made Pantheon's compositor count one
// window of STC less than there are, and the dock showed no icon until the next one.
int run_picker(GtkWidget *picker) {
    gtk_window_set_modal(GTK_WINDOW(picker), true);
    return gtk_dialog_run(GTK_DIALOG(picker));
}

std::optional<fs::path> Window::choose_path(bool saving, const Buffer *b) {
    if (trace) std::fprintf(stderr, "dialog file\n");
    dialog_open = true;
    auto *picker = gtk_file_chooser_dialog_new(saving ? "Save As" : "Open File", GTK_WINDOW(window),
        saving ? GTK_FILE_CHOOSER_ACTION_SAVE : GTK_FILE_CHOOSER_ACTION_OPEN,
        "Cancel", GTK_RESPONSE_CANCEL, saving ? "Save" : "Open", GTK_RESPONSE_ACCEPT, nullptr);
    auto *chooser = GTK_FILE_CHOOSER(picker);
    gtk_file_chooser_set_do_overwrite_confirmation(chooser, true);
    fs::path folder;
    if (b && !b->path.empty()) folder = b->path.parent_path();
    else if (const Buffer *a = active_buffer(); a && !a->path.empty()) folder = a->path.parent_path();
    if (!folder.empty()) gtk_file_chooser_set_current_folder(chooser, folder.c_str());
    if (saving) {
        const std::string name = b && !b->path.empty() ? b->path.filename().string()
                                 : b && !b->label.empty() ? b->label : "untitled.txt";
        gtk_file_chooser_set_current_name(chooser, name.c_str());
    }
    std::optional<fs::path> result;
    if (run_picker(picker) == GTK_RESPONSE_ACCEPT) {
        char *path = gtk_file_chooser_get_filename(chooser);
        if (path) result = fs::path(path);
        g_free(path);
    }
    gtk_widget_destroy(picker);
    dialog_open = false;
    if (!closed) gtk_widget_grab_focus(current().view->edit.widget);
    return result;
}

int Window::ask(const std::string &heading, const std::string &detail,
                std::initializer_list<std::pair<const char *, int>> buttons, int fallback, int closing) {
    if (trace) std::fprintf(stderr, "dialog %s\n", heading.c_str());
    dialog_open = true;
    auto *dialog = gtk_message_dialog_new(GTK_WINDOW(window), GTK_DIALOG_MODAL, GTK_MESSAGE_WARNING,
                                          GTK_BUTTONS_NONE, "%s", heading.c_str());
    if (!detail.empty())
        gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(dialog), "%s", detail.c_str());
    for (const auto &[text, id] : buttons) gtk_dialog_add_button(GTK_DIALOG(dialog), text, id);
    gtk_dialog_set_default_response(GTK_DIALOG(dialog), fallback);
    int result = gtk_dialog_run(GTK_DIALOG(dialog));
    gtk_widget_destroy(dialog);
    dialog_open = false;
    if (result < 0) result = closing < 0 ? fallback : closing;
    if (trace) std::fprintf(stderr, "answer %d\n", result);
    if (!closed) gtk_widget_grab_focus(current().view->edit.widget);
    return result;
}

bool Window::confirm_close(const BufferPtr &b) {
    const int answer = ask("Save " + std::string(b->dirty ? "changes to " : "") + "“" + b->name() + "” before closing?",
                           b->gone ? "Its file was deleted or moved. This text will be lost if you don't save it."
                                   : "Your changes will be lost if you don't save them.",
                           {{"_Don't Save", 1}, {"_Cancel", 0}, {"_Save", 2}}, 0);
    if (answer == 2) {
        save(b);
        if (under_way(b.get())) wish(Wish::Close, b);
        return false;
    }
    if (answer == 1) {
        journal_clean(b.get());
        return true;
    }
    cancel_quit();  // As when it waits for a save.
    return false;
}

void Window::save(const BufferPtr &b, bool as, std::optional<Buffer::Format> format) {
    auto abandon = [&] {
        for (auto &fn : std::exchange(b->after_save, {})) fn(false);
    };
    if (unread(b.get()) && !as) {
        b->save_loaded = true;
        b->failed = false;
        if (!b->loading) load(b);
        return;
    }
    if (!b->ready) {
        message("Wait until " + b->name() + " has loaded.");
        return abandon();
    }
    if (b->preview || b->repl) {
        message(b->repl ? "A tab that runs Python is not a file. Copy its text to a new tab to save it."
                        : "Read-only previews cannot be saved.");
        return abandon();
    }
    if (b->discarded) {  // What was asked for goes on, or not, once the file is read.
        if (as) wish(Wish::SaveAs, b);
        return message(as ? "Save As opens once " + b->name() + " is read from the disk."
                          : b->name() + " is still being read from the disk. The text you discarded is not saved.");
    }
    // Two saves of one file at a time would leave it to chance which text it has.
    // This one begins once Save As from the other tab has failed.
    const bool replaced = !as && !b->saving && being_replaced(b.get());
    if (!as && !b->saving && !b->held && (b->settling || replaced)) {
        b->held = true;
        b->saving_revision = SIZE_MAX;
        with_doc(b.get(), [&](Editor &e) { mark_save(b.get(), e); });
    }
    if (replaced) message(b->name() + " is being replaced from another tab, by Save As. Your text stays here.");
    if (b->saving || b->held) {
        if (as) {
            wish(Wish::SaveAs, b);
            message("Save As opens once " + b->name() + " is saved.");
            return;
        }
        // The text of this moment, and not what is typed before its turn comes.
        // An encoding that was asked for meanwhile stays.
        if (!format && b->queued) format = b->queued->format;
        // While Ruff works nothing is written, so that save takes the encoding. A
        // second one would put this text over what Ruff makes of it.
        if (format && b->formatting && b->revision == b->saving_revision) b->saving_format = *format;
        // Without a change since then the running save writes it already.
        if (b->revision == b->saving_revision && (!format || *format == b->saving_format)) {
            b->queued.reset();
            return;
        }
        if (b->queued && b->queued->revision == b->revision) {
            b->queued->format = format;
            return;
        }
        try {
            with_doc(b.get(), [&](Editor &e) {
                b->queued = Buffer::Saved{e.text(), b->revision, static_cast<int>(e.send(SCI_GETUNDOCURRENT)), format};
                put_save_point(b.get(), e);
            });
            set_dirty(b.get(), true);  // What is on the disk soon is another text.
        } catch (const std::bad_alloc &) {
            message("There is not enough memory to save " + b->name() + " again before the running save ends.");
        }
        return;
    }
    fs::path target = b->path;
    bool overwrite = false;
    // It was asked for before its text was read, and another dialog is open now.
    if (dialog_open && (as || target.empty())) return wish(Wish::SaveAs, b);
    if (dialog_open && target == settings_path())
        return when_read(nullptr, [this, b] {
            if (is_open(b)) save(b);
        });
    if (as || target.empty()) {
        auto chosen = choose_path(true, b.get());
        if (closed) return;
        if (!chosen) {
            give_up(b.get());
            return abandon();
        }
        target = normalize(*chosen);
        // The dialog asked about a file that was there, not about one that appears from now on.
        std::error_code ec;
        overwrite = fs::exists(target, ec);
        if (!may_replace(target, b.get())) {
            give_up(b.get());
            return abandon();
        }
        b->saving_to = target;
    }
    if (target == settings_path() && !settings_accepted(b)) {
        give_up(b.get());
        return abandon();
    }
    b->saving_format = format.value_or(b->format());
    b->save_behind = false;
    // Format on save goes through Ruff first, for Python files it tracks.
    if (!b->partial.empty() && target == b->path) {
        if (formats_on_save(b.get(), target)) b->save_note = "not formatted: the text was recovered in part";
    } else if (formats_on_save(b.get(), target)) {
        if (target == b->path) python_track_now(b.get());  // Saved before its turn.
        b->save_note = unformatted_reason(b.get());
        if (b->save_note.empty()) {
            save_with_format(b, target, overwrite);
            return;
        }
    }
    start_save(b, target, overwrite);
}

struct Window::SaveRun {
    BufferPtr b;
    SaveJob job;
    Buffer::Format format;  // Asked for.
    std::shared_ptr<const std::string> kept;  // For the local history.
    int first_kept = 0;  // Why the text that was on the disk could not be kept, as errno.
};

void Window::start_save(const BufferPtr &b, fs::path target, bool overwrite, Buffer::Saved *from) {
    drop_agreed(b.get());  // This is that text, or a newer one.
    auto run = std::make_shared<SaveRun>();
    run->b = b;
    SaveJob *job = &run->job;
    const Values &v = settings.get(b->lang);
    try {
        if (from) {
            const char *last = b->eol == SC_EOL_CRLF ? "\r\n" : b->eol == SC_EOL_CR ? "\r" : "\n";
            // With other blanks than in the editor, no step of its history is what is on the disk.
            if (tidy(from->text, v.trim, v.final_newline ? last : "")) from->at = -1;
            with_doc(b.get(), [&](Editor &e) {
                b->save_mark = {b->save_mark ? b->save_mark->before : static_cast<int>(e.send(SCI_GETUNDOSAVEPOINT)), from->at};
                put_save_point(b.get(), e);
            });
            if (b->revision != from->revision) set_dirty(b.get(), true);  // It may just have been the text on the disk.
            b->saving_revision = from->revision;
            job->bytes = std::move(from->text);
        } else {
            with_doc(b.get(), [&](Editor &e) {
                if (v.trim) e.trim_trailing_whitespace();
                if (v.final_newline) e.ensure_newline(b->eol);
                mark_save(b.get(), e);
                b->saving_revision = b->revision;
                job->bytes = e.text();
            });
        }
        if (b->saving_format.bom) job->bytes.insert(0, "\xef\xbb\xbf");
        // A copy for the local history, before the text takes the file's encoding.
        // The settings are not kept: they may hold a token.
        if (keeps_history(b.get()) && target != settings_path() && job->bytes.size() <= history::Limits{}.file_bytes)
            run->kept = std::make_shared<const std::string>(job->bytes);
    } catch (const std::bad_alloc &) {
        job->bytes = {};
        job->error = "There is not enough memory to save it.";  // Told below, like any failure.
    }
    job->target = target;
    run->format = b->saving_format;
    job->charset = run->format.charset;
    job->expected = target == b->path ? b->disk : Stamp{};
    job->overwrite = overwrite;
    run_save(run);
}

void Window::run_save(const std::shared_ptr<SaveRun> &run) {
    const BufferPtr &b = run->b;
    b->saving = true;
    b->saving_to = run->job.target;
    if (!b->partial.empty() && b->saving_to == b->path) {
        run->job.status = SaveJob::Partial;
        return background([] {}, [this, run] { save_finished(run); });
    }
    message("Saving " + b->name() + "…");
    auto begin = [this, run, root = history_folder()] {
        // The local history has it already if STC wrote it.
        const Stamp had = run->job.target == run->b->path ? run->b->kept_as : Stamp{};
        background([run, root, had, kept = run->b->kept] {
            if (!run->job.error.empty()) return;
            const auto keep = [root, run = run.get()] {
                if (!history::keep_present(root, run->job.target)) run->first_kept = errno ? errno : EIO;
            };
            run->job.seen = Stamp::of(run->job.target);
            if (run->kept) run->job.changed = keep;  // Once more, if another program writes it meanwhile.
            // The last copy may still be under way, and may fail.
            const auto has = [&] {
                try {
                    return had.exists && kept.valid() && unchanged(run->job.target, Stamp::of(run->job.target), had) && kept.get();
                } catch (const std::future_error &) {  // It was dropped.
                    return false;
                }
            };
            if (run->kept && !has()) keep();
            run->job.run();
        }, [this, run] { save_finished(run); });
    };
    if (journal && journal->ok() && b->unsaved()) {
        // Edits reach the journal before the file can change, so a crash during
        // the save still recovers the unsaved text.
        flush_journal();
        journal->then(begin);
    } else {
        begin();
    }
}

void Window::save_finished(const std::shared_ptr<SaveRun> &run) {
    const BufferPtr b = run->b;
    SaveJob *job = &run->job;
    const fs::path target = job->target;
    const std::string &charset = run->format.charset;
    // After a question: the same text, whatever was typed before it came up.
    auto again = [&] {
        job->status = SaveJob::Failed;
        b->asking = false;
        run_save(run);
    };
    if (closed) return;
    // Until you have answered it is still being saved, so that nothing else gives
    // the tab another text or takes it away. Only the end of the session does not wait.
    b->asking = job->status != SaveJob::Ok;
    if (b->asking && dialog_open && !quit_signal) {  // One question at a time.
        unsettled.push_back(run);
        return wish_later();
    }
    if (trace) std::fprintf(stderr, "save %s bytes=%zu\n", trace_status(job->status), job->bytes.size());
    bool keep_quitting = false, retried = false;
    switch (job->status) {
    case SaveJob::Ok: {
        b->saving = false;
        b->saved_revision = b->saving_revision;
        b->partial.clear();
        const bool moved = b->path != target;
        if (moved) {
            b->opened.reset();
            python_untrack(b.get());  // While it has the name that the servers know.
        }
        b->path = target;
        b->label.clear();
        b->disk = job->result;
        b->conflict = false;
        set_gone(b.get(), false);
        b->charset = job->charset;
        b->bom = run->format.bom;
        if (job->charset != charset) {
            job->warning += (job->warning.empty() ? "" : " · ") + charset_label(charset, false) +
                            " lacks some of its characters, so it was saved as UTF-8";
        }
        if (moved) {
            // The servers hear that the old text is closed before they get the new one.
            for (const BufferPtr &other : other_texts_of(target, b.get())) python_untrack(other.get());
            forget_problems(b.get());
            Language lang = language_for(target);
            if (lang == Language::Plain && b->lang == Language::Csv) lang = Language::Csv;  // Its text is a table still.
            if (lang != b->lang || b->untitled) {
                b->lang = lang;
                b->setup_done = false;
                with_doc(b.get(), [&](Editor &e) { setup(e, b.get()); });
            }
            for (Group *g : every_group())  // Also a .txt file has its own page.
                if (g->shown == b.get()) apply_look(*g, false);
            b->untitled = 0;
            python_track(b.get());
            lint_soon(b.get(), 60);
        }
        end_save_mark(b.get(), true);
        if (!b->opened) {  // A new file, or another one, is as good as opened now.
            b->as_opened = !b->dirty;
            if (b->dirty) read_opened_soon(b.get());
        }
        if (b->dirty) {  // Typed on, or undone, meanwhile.
            b->need_base = true;  // Journal metadata must name the new path and what is on the disk.
            schedule_flush();
        }
        b->kept_as = run->kept ? b->disk : Stamp{};
        b->kept = {};
        if (run->kept) b->kept = keep_version(target, run->kept, run->first_kept);
        remember_recent(target);
        note_saved(target);
        b->base_stale = true;
        b->changes_after = g_get_monotonic_time() + 500000;
        schedule_changes(false);
        schedule_branch(true);
        latex_saved(b.get());
        server_saved(b.get());
        if (moved)
            if (const std::string note = take_tabs(b); !note.empty()) job->warning += (job->warning.empty() ? "" : " · ") + note;
        update_tabs(b.get());
        title();
        refresh();
        schedule_session();
        if (const std::string note = std::exchange(b->save_note, {}); !note.empty())
            job->warning += (job->warning.empty() ? "" : " · ") + note + (b->save_behind && b->dirty ? ", and the newer text is not saved" : "");
        b->save_behind = false;
        message("Saved " + (job->warning.empty() ? target.string() : target.filename().string() + " · " + job->warning));
        if (trace) std::fprintf(stderr, "saved bytes=%zu\n", job->bytes.size());
        b->user_settings = target == settings_path();
        if (b->user_settings) apply_new_settings();
        keep_quitting = true;
        break;
    }
    case SaveJob::Conflict: {
        const int answer = ask("“" + b->name() + "” changed on disk",
            "Another program modified this file after STC opened it. Overwrite it with your "
            "version, or compare the two first.",
            {{"Co_mpare", 1}, {"_Cancel", 0}, {"_Overwrite", 2}}, 0);
        if (answer == 2) {
            retried = job->overwrite = true;
            again();
        } else if (answer == 1) {
            compare_with_disk(b);
        }
        break;
    }
    case SaveJob::Unread: {
        const int answer = ask("“" + b->name() + "” cannot be read any more",
            "Its permissions changed, so STC cannot tell whether another program modified it. If it did, "
            "overwriting it loses that text, and the local history gets no copy.",
            {{"_Cancel", 0}, {"_Try Again", 1}, {"_Overwrite", 2}}, 0);
        if (answer) {
            retried = true;
            job->overwrite = answer == 2;
            again();
        }
        break;
    }
    case SaveJob::Partial: {
        const int answer = ask("The last edits of “" + b->name() + "” could not be recovered",
            "Its tab has an earlier text, as " + b->partial + ". Save that over the file, or look at it first?",
            {{"Co_mpare", 1}, {"_Cancel", 0}, {"_Save This Text", 2}}, 0);
        if (answer == 2) {
            retried = true;
            b->partial.clear();
            b->need_base = true;
            again();
        } else if (answer == 1) {
            compare_with_disk(b);
        }
        break;
    }
    case SaveJob::Exists: {
        const int answer = ask("“" + target.filename().string() + "” already exists",
                               "Replace it with this text?", {{"_Cancel", 0}, {"_Replace", 2}}, 0);
        if (answer == 2) {
            retried = job->overwrite = true;
            again();
        }
        break;
    }
    case SaveJob::HardLinked: {
        const int answer = ask("“" + b->name() + "” has other hard links",
            "Saving replaces this name with a new file. The other links keep the previous text.",
            {{"_Cancel", 0}, {"Save _Anyway", 2}}, 0);
        if (answer == 2) {
            retried = job->break_links = true;
            again();
        }
        break;
    }
    default:
        message("Could not save " + b->name() + ": " + job->error);
        ask("Could not save “" + b->name() + "”", job->error + " Your text is still open and unsaved.",
            {{"_OK", 0}}, 0);
        break;
    }
    if (retried) return;
    if (std::exchange(b->asking, false)) {
        b->saving = false;
        end_save_mark(b.get(), false);
    }
    if (!keep_quitting) give_up(b.get());
    if (!b->queued)  // A queued save reports instead.
        for (auto &fn : std::exchange(b->after_save, {})) fn(job->status == SaveJob::Ok);
    if (b->queued) save_queued(b);
    release_held();
    next_wish();
}

// Saves that waited for a Save As that did not replace their file, or for the
// text to be compared with it.
void Window::release_held() {
    for (const auto &b : std::vector<BufferPtr>(buffers))
        if (b->held && !b->settling && !being_replaced(b.get())) {
            b->held = false;
            end_save_mark(b.get(), false);
            if (b->queued) save_queued(b);
            else  // There was no memory for a copy, as it said.
                for (auto &fn : std::exchange(b->after_save, {})) fn(false);
        }
}

bool Window::wished(Wish::What what, const Buffer *b) const {
    return std::any_of(wishes.begin(), wishes.end(), [&](const Wish &w) { return w.what == what && w.of.lock().get() == b; });
}

void Window::wish(Wish::What what, const BufferPtr &b) {
    if (!wished(what, b.get())) wishes.push_back({what, b});
}

void Window::wish_later() {
    if (wish_timer) return;
    wish_timer = g_timeout_add(100, [](gpointer data) -> gboolean {
        auto *w = static_cast<Window *>(data);
        if (w->dialog_open) return G_SOURCE_CONTINUE;
        w->wish_timer = 0;
        w->next_wish();
        return G_SOURCE_REMOVE;
    }, this);
}

// And the saves of Quit that have not begun.
void Window::cancel_quit() {
    std::erase_if(wishes, [](const Wish &w) { return w.what == Wish::Save; });
    for (auto &b : buffers) b->agreed.reset();
    quit_requested = terminals_left = project_closing = false;
    process::cancel_restart();
}

void Window::drop_agreed(Buffer *b) {
    b->agreed.reset();
    std::erase_if(wishes, [&](const Wish &w) { return w.what == Wish::Save && w.of.lock().get() == b; });
}

// What would take the text away does not go on.
void Window::give_up(const Buffer *b) {
    std::erase_if(wishes, [&](const Wish &w) {
        const auto of = w.of.lock();
        return !of || (w.what == Wish::Close && of.get() == b);
    });
    cancel_quit();
}

// Every save and every reload that ends comes here, and so does the end of a
// dialog that something waits for. Any step may end in a dialog or a save, so
// what is left is looked at anew after each.
void Window::next_wish() {
    while (!closed && !quitting) {
        if (quit_requested && quit_signal) {  // Nobody may be there to answer.
            wishes.clear();
            return request_quit(true);
        }
        if (dialog_open) {
            if (!wishes.empty() || !unsettled.empty() || !after_reads.empty() || quit_requested) wish_later();
            return;
        }
        if (std::any_of(after_reads.begin(), after_reads.end(), [](const AfterRead &a) { return !a.looked; })) {
            for (auto &a : after_reads) a.looked = true;  // Once, as a log that grows would never let them go.
            check_disk();
        }
        const auto is_read = [](const std::weak_ptr<Buffer> &w) {
            const auto b = w.lock();
            return !b || ((!b->reloading || b->discarded) && !b->verifying);
        };
        const auto done = std::find_if(after_reads.begin(), after_reads.end(), [&](AfterRead &a) {
            if (!a.last && reading()) return false;
            if (!std::exchange(a.last, true))  // They can have changed while others were read.
                for (const auto &w : a.of)
                    if (const auto b = w.lock(); is_open(b)) {
                        check_file(b);
                        if (under_way(b.get())) a.last = false;  // That tells nothing during its save, which may fail.
                    }
            return std::all_of(a.of.begin(), a.of.end(), is_read);
        });
        if (done != after_reads.end()) {
            const auto then = std::move(done->then);
            after_reads.erase(done);
            then();
            continue;
        }
        if (!unsettled.empty()) {
            const auto run = unsettled.front();
            unsettled.erase(unsettled.begin());
            save_finished(run);
            continue;
        }
        std::erase_if(wishes, [&](const Wish &w) { return !is_open(w.of.lock()); });
        const bool any_saving = std::any_of(buffers.begin(), buffers.end(), [](const BufferPtr &b) { return b->saving; });
        // The first kind first, and of that what was asked for first.
        auto next = wishes.end();
        for (auto it = wishes.begin(); it != wishes.end(); ++it) {
            const auto b = it->of.lock();
            // For Quit one file after the other, as each may end in a question.
            if (b->reloading || (it->what == Wish::Save ? any_saving : under_way(b.get()))) continue;
            if (next == wishes.end() || it->what < next->what) next = it;
        }
        if (next == wishes.end()) {
            if (quit_requested && wishes.empty() && std::none_of(buffers.begin(), buffers.end(), [](const BufferPtr &b) { return under_way(b.get()); }))
                request_quit(false);
            return;
        }
        const Wish w = *next;
        const BufferPtr b = w.of.lock();
        wishes.erase(next);
        switch (w.what) {
        case Wish::Save:
            if (!b->unsaved()) {  // Undone meanwhile.
                b->agreed.reset();
            } else if (b->agreed && b->agreed->revision != b->revision && !b->path.empty()) {
                b->queued = std::exchange(b->agreed, std::nullopt);
                save_queued(b);  // The newer text stays unsaved, and Quit asks about it.
            } else {
                save(b);
            }
            break;
        case Wish::SaveAs: {
            const bool closes = wished(Wish::Close, b.get()), reverts = wished(Wish::Revert, b.get()), quits = quit_requested;
            save(b, true);
            if (b->saving || closed) break;
            // Without the copy nothing goes that you may still want to copy.
            std::erase_if(wishes, [&](const Wish &w) { return w.of.lock() == b; });
            if (quits || closes) message("Save As was cancelled, so " + (quits ? std::string("STC") : b->name()) + " stays open.");
            else if (reverts) message("Save As was cancelled, so " + b->name() + " was not reverted.");
            break;
        }
        case Wish::Revert:
            revert(b);
            break;
        case Wish::Close:
            for (Group *g : every_group()) {
                const auto tab = std::find_if(g->tabs.begin(), g->tabs.end(), [&](const Tab &t) { return t.buf == b; });
                if (tab == g->tabs.end()) continue;
                close_tab(*g, static_cast<int>(tab - g->tabs.begin()));
                break;
            }
            break;
        }
    }
}

void Window::save_queued(const BufferPtr &b) {
    auto from = std::move(*b->queued);
    b->queued.reset();
    if (b->revision == from.revision || b->path.empty()) return save(b, false, from.format);
    if (b->path == settings_path() && !settings_accepted(b)) {
        std::erase_if(wishes, [&](const Wish &w) { return w.of.lock() == b; });
        give_up(b.get());
        for (auto &fn : std::exchange(b->after_save, {})) fn(false);
        return;
    }
    if (formats_on_save(b.get(), b->path)) b->save_note = "not formatted: you typed on";
    b->save_behind = true;
    b->saving_format = from.format.value_or(b->format());
    start_save(b, b->path, false, &from);
}

void Window::once_saved(const std::vector<BufferPtr> &of, std::function<void(const std::string &problem)> then, const std::vector<Taken> *texts) {
    if (of.empty()) return then({});
    struct Wait {
        size_t left;
        std::string problem;
    };
    auto wait = std::make_shared<Wait>(Wait{of.size(), {}});
    for (const BufferPtr &b : of)
        b->after_save.push_back([this, wait, then, weak = std::weak_ptr<Buffer>(b), name = b->name()](bool ok) {
            const BufferPtr b = weak.lock();
            if (!ok && wait->problem.empty())
                wait->problem = is_open(b) && unread(b.get()) ? "the text of " + name + " could not be recovered" : name + " was not saved";
            if (!--wait->left && !closed && !quitting) then(wait->problem);
        });
    for (const BufferPtr &b : of) {
        if (!is_open(b) || !(b->dirty || unread(b.get()))) continue;
        if (!texts || !b->ready) {
            save(b);
            continue;
        }
        const auto t = std::find_if(texts->begin(), texts->end(), [&](const Taken &t) { return t.of.lock() == b; });
        if (t != texts->end()) save_taken(b, t->text);
        else if (!under_way(b.get()))  // It had no changes then.
            for (auto &fn : std::exchange(b->after_save, {})) fn(true);
    }
}

std::vector<Window::Taken> Window::take_unsaved() {
    std::vector<Taken> out;
    for (const BufferPtr &b : buffers)
        if (b->dirty && b->ready && !b->preview && !b->path.empty() && !b->discarded)
            with_doc(b.get(), [&](Editor &e) { out.push_back({b, {e.text(), b->revision, -1, {}}}); });
    return out;
}

// Unless a newer text is on its way, or there.
void Window::save_taken(const BufferPtr &b, const Buffer::Saved &text) {
    if (b->revision == text.revision || b->discarded) return save(b);
    const size_t newest = b->queued ? b->queued->revision : under_way(b.get()) ? b->saving_revision : b->saved_revision;
    if (newest < text.revision) {
        b->queued = text;
        if (!b->saving && !b->held) save_queued(b);
    } else if (!under_way(b.get())) {
        for (auto &fn : std::exchange(b->after_save, {})) fn(true);
    }
}

void Window::save_all() {
    if (replacing) save_replaced = true;  // What it has not changed yet.
    // A file that was deleted or renamed elsewhere does not come back because of
    // changes in others. Its text stays in its tab, and this says so after the saves.
    struct Rest {
        size_t left = 1;
        std::vector<std::string> names;
    };
    auto rest = std::make_shared<Rest>();
    const auto ended = [this, rest] {
        if (--rest->left || rest->names.empty() || closed || quitting) return;
        const bool one = rest->names.size() == 1;
        if (trace) std::fprintf(stderr, "save all left out=%zu\n", rest->names.size());
        message((one ? rest->names.front() + " was" : std::to_string(rest->names.size()) + " files were") +
                " deleted or moved on disk, so Save All did not write " + (one ? "it. Ctrl+S in its tab does." : "them. Ctrl+S in their tabs does."));
    };
    const auto each = [this, rest, ended](const BufferPtr &b) {
        if (b->gone && !b->dirty) return rest->names.push_back(b->name());
        ++rest->left;
        b->after_save.push_back([ended](bool) { ended(); });
        save(b);
    };
    for (auto b : std::vector<BufferPtr>(buffers)) {
        if (!is_open(b) || b->preview) continue;
        if (unread(b.get()) && !under_way(b.get()) && !b->path.empty() && b->meta.disk.exists && !Stamp::of(b->path).exists) {
            // Only its text tells whether it has changes.
            ++rest->left;
            b->when_settled.push_back([this, each, ended, weak = std::weak_ptr<Buffer>(b)] {
                if (const BufferPtr b = weak.lock(); is_open(b) && b->ready && b->unsaved()) each(b);
                ended();
            });
            b->failed = false;
            if (!b->loading) load(b);
        } else if (b->unsaved() || unread(b.get())) {
            each(b);
        }
    }
    ended();
    if (replacing) message("The files that are still being replaced are saved once that is done.");
}

void Window::revert(const BufferPtr &b, bool asked) {
    if (b->path.empty() || !b->ready) return;
    if (under_way(b.get()) || b->reloading) {  // Neither the text of before nor that of after is on the disk for sure.
        wish(Wish::Revert, b);
        return message(b->name() + " can be reverted once it is " + (under_way(b.get()) ? "saved." : "read from the disk."));
    }
    if (b->dirty && ask("Discard unsaved changes to “" + b->name() + "”?", "The file reloads from disk.",
                        {{"_Cancel", 0}, {"_Discard", 1}}, 0) != 1)
        return give_up(b.get());
    if (closed) return;
    auto job = std::make_shared<LoadJob>();
    job->file = b->path;
    job->loader = make_loader(Stamp::of(b->path).size);
    if (!job->loader) {
        if (asked) give_up(b.get());
        return message("The editor could not allocate a document.");
    }
    b->reloading = true;
    b->discarded = b->dirty;
    std::weak_ptr<Buffer> weak = b;
    background([job] { job->run(); }, [this, job, weak, asked, was = b->disk, revision = b->revision] {
        auto b = weak.lock();
        if (closed) return;
        if (!b) return next_wish();
        b->reloading = false;
        // What waits to run with the saved file.
        const bool held = std::exchange(b->discarded, false);
        const auto let_go = [&](bool ok) {
            if (held)
                for (auto &fn : std::exchange(b->after_save, {})) fn(ok);
        };
        // Close Tab and Quit waited for the old text to go. It is still there.
        const auto kept = [&](const std::string &why) {
            if (asked && !quit_signal) give_up(b.get());
            if (!why.empty()) message(why);
            let_go(false);
            next_wish();
        };
        if (!job->error.empty()) return kept(b->name() + ": " + job->error);
        if (under_way(b.get()) || !b->disk.same(was))
            return kept(asked ? b->name() + " was saved meanwhile, so it was not reverted." : "");
        if (b->revision != revision) {
            b->conflict = true;
            return kept(b->name() + " was edited while it reloaded. Your edits are kept; saving will ask first.");
        }
        drop_agreed(b.get());
        for (Group *g : every_group())
            if (g->shown == b.get()) save_state(*g);
        const auto bookmarks = bookmarks_of(b.get());
        std::string before;
        if (!bookmarks.empty()) with_doc(b.get(), [&](Editor &e) { before = e.text(); });
        const sptr_t old = b->doc;
        b->doc = reinterpret_cast<sptr_t>(job->take());
        b->bom = job->bom;
        b->charset = job->charset;
        b->eol = job->eol;
        b->reduced = job->reduced;
        b->preview = job->preview || b->path == defaults_path();
        b->indent = job->indent;
        b->disk = job->stamp;
        b->conflict = false;
        set_gone(b.get(), false);
        b->partial.clear();
        ++b->revision;  // Whatever was found out about the old text.
        b->scope.clear();
        b->scope_id = 0;
        b->setup_done = false;
        b->measured = SIZE_MAX;
        b->opened.reset();
        b->as_opened = b->disk.exists;
        b->base_stale = true;
        b->diffed = SIZE_MAX;
        clear_words();
        for (Group *g : every_group()) {
            if (g->shown != b.get()) continue;
            g->shown = nullptr;
            attach(*g, b.get());
            if (Tab *t = tab_of(*g)) restore_state(*g, *t);
        }
        if (!b->setup_done) with_doc(b.get(), [&](Editor &e) { setup(e, b.get()); });
        for (Group *g : every_group()) release_views(*g, b.get());  // Hidden views of the old text.
        follow_bookmarks(b.get(), bookmarks, before);
        python_replaced(b.get());
        lint_soon(b.get(), 60);
        reinterpret_cast<Scintilla::IDocumentEditable *>(old)->Release();
        set_dirty(b.get(), false);
        update_tabs(b.get());
        refresh();
        message("Reloaded " + b->name() + " from disk.");
        let_go(true);
        next_wish();
    });
}

void Window::compare_with_disk(const BufferPtr &b) {
    if (b->path.empty()) return;
    auto copy = make_buffer();
    copy->origin = b->path;
    copy->label = b->name() + " (on disk)";
    copy->lang = b->lang;
    copy->table = b->table;
    copy->wrap = b->wrap;
    copy->minimap = b->minimap;
    ensure_groups(2);
    const int other = focus == 0 ? 1 : 0;
    Group &g = *groups[other];
    const int index = add_tab(g, copy);
    show(g, index);
    message("Showing the disk version of " + b->name() + " beside your unsaved text.");
}

void Window::check_disk() {
    if (closed || dialog_open) return;
    settings_changed_outside();
    for (const auto &b : std::vector<BufferPtr>(buffers)) check_file(b);
}

void Window::check_file(const BufferPtr &b) {
    if (!b->ready || b->path.empty() || under_way(b.get()) || b->reloading) return;
    if (b->verifying) return;
    const Stamp now = Stamp::of(b->path);
    if (b->gone && now.exists) {  // It is back, as after a checkout. Below it counts like any other change.
        b->conflict = false;
        set_gone(b.get(), false);
    }
    if (now.exactly(b->disk) || (!now.exists && !b->disk.exists)) return;
    if (now.same(b->disk)) return verify_file(b, now);
    if (!now.exists) {
        if (!b->conflict) message(b->name() + " was deleted or moved on disk. Save to recreate it.");
        b->conflict = true;
        set_gone(b.get(), true);
    } else {
        changed_outside(b);
    }
}

// Its mode or its name may have changed, or its text by a program that put the
// time back. Only the bytes tell.
void Window::verify_file(const BufferPtr &b, const Stamp &now) {
    if (b->conflict) return;
    if (!b->disk.content) {  // Kept by a version that did not read them.
        b->disk.ctime_ns = now.ctime_ns;
        return;
    }
    b->verifying = true;
    auto still = std::make_shared<bool>(false), unknown = std::make_shared<bool>(false);
    background([still, unknown, now, path = b->path, was = b->disk] {
        *still = unchanged(path, now, was);
        *unknown = !*still && unverified(path, now, was);
    },
               [this, still, unknown, now, weak = std::weak_ptr<Buffer>(b), path = b->path, was = b->disk] {
        if (closed) return;
        const BufferPtr b = weak.lock();
        if (b) b->verifying = false;
        if (is_open(b) && !under_way(b.get()) && !b->reloading && b->path == path && b->disk.exactly(was)) {
            const Stamp then = Stamp::of(path);
            if (trace) std::fprintf(stderr, "verified %s same=%d\n", b->name().c_str(), int(*still));
            if (!then.exactly(now)) check_file(b);
            else if (*still) b->disk.ctime_ns = now.ctime_ns;
            else if (*unknown) {}  // A save asks.
            else changed_outside(b);
        }
        next_wish();
    });
}

void Window::changed_outside(const BufferPtr &b) {
    if (!b->dirty) {
        revert(b, false);
    } else if (!b->conflict) {
        b->conflict = true;
        message(b->name() + (b->disk.exists ? " changed" : " was created") + " on disk. Your unsaved edits are kept; saving will ask first.");
    }
}

// One whose text was discarded is waited for by the save of it.
bool Window::reading() const {
    return std::any_of(buffers.begin(), buffers.end(), [](const BufferPtr &b) { return (b->reloading && !b->discarded) || b->verifying; });
}

// What runs a file uses the one on the disk. Another program may have changed it
// while STC kept the focus, and then the tab shows it first.
void Window::when_read(const Buffer *b, std::function<void()> then) {
    AfterRead a{std::move(then), !dialog_open, false, {}};
    // What the one that runs may use: a module, a chapter, a bibliography.
    const auto kind = [](Language l) { return l == Language::BibTeX ? Language::LaTeX : l; };
    for (const auto &other : buffers)
        if (b && (other.get() == b || kind(other->lang) == kind(b->lang))) a.of.push_back(other);
    if (!dialog_open) {
        check_disk();
        if (!reading()) return a.then();
    }
    after_reads.push_back(std::move(a));
    if (dialog_open) wish_later();
}

bool Window::is_open(const BufferPtr &b) const {
    return b && std::find(buffers.begin(), buffers.end(), b) != buffers.end();
}

void Window::request_quit(bool signal) {
    quit_signal = quit_signal || signal;
    quit_requested = true;
    if (quitting) return;
    if (dialog_open && !quit_signal) return next_wish();  // After its answer.
    if (!quit_signal && !std::exchange(terminals_left, true) && !leave_terminals()) return cancel_quit();
    // Asked before the saves that it waits for. At the end of the session nobody
    // may answer, and what has not begun is in the recovery log.
    if (std::any_of(buffers.begin(), buffers.end(), [this](const BufferPtr &b) { return quit_signal ? b->saving && !b->asking : under_way(b.get()); }) ||
        (!quit_signal && !wishes.empty()))
        return message("Waiting for saves to finish…");
    // Its text was discarded, and would be kept as unsaved.
    for (auto &b : buffers)
        if (b->reloading && b->dirty) return message("Waiting until " + b->name() + " is read from the disk…");
    // The settings are not kept unsaved: their window has no session.
    // Without the journal unsaved text cannot be kept either.
    if (!quit_signal && (!settings.hot_exit || kind == WindowKind::Settings || !journal_works())) {
        std::vector<BufferPtr> dirty;
        for (auto &b : buffers)
            if (b->unsaved()) dirty.push_back(b);
        // Their text is read first, so that it can be saved. This goes on after each.
        bool reads = false;
        for (auto &b : dirty)
            if (!b->ready) {
                reads = true;
                if (!b->loading) load(b);
            }
        if (reads) return message("Reading the unsaved text of tabs that were not shown yet…");
        if (!dirty.empty()) {
            std::string names;
            for (size_t i = 0; i < dirty.size() && i < 8; ++i) names += (i ? ", " : "") + dirty[i]->name() + (dirty[i]->gone ? " (deleted or moved on disk)" : "");
            const int answer = ask("Save changes to " + std::to_string(dirty.size()) + " file"
                                       + (dirty.size() > 1 ? "s" : "") + " before closing?",
                                   names, {{"_Don't Save", 1}, {"_Cancel", 0}, {"_Save", 2}}, 0);
            if (answer == 0) return cancel_quit();
            if (answer == 2) {
                // What is typed before a file's turn comes was not asked about. The
                // first one's comes now.
                try {
                    for (auto &b : dirty)
                        if (b != dirty.front() && !b->path.empty())
                            with_doc(b.get(), [&](Editor &e) {
                                b->agreed = Buffer::Saved{e.text(), b->revision, static_cast<int>(e.send(SCI_GETUNDOCURRENT)), {}};
                                e.send(SCI_BEGINUNDOACTION);  // Undo stops here, though one types on without a pause.
                                e.send(SCI_ENDUNDOACTION);
                            });
                } catch (const std::bad_alloc &) {
                    cancel_quit();
                    return message("There is not enough memory to save them all at once. Save them one by one first.");
                }
                for (auto &b : dirty) wish(Wish::Save, b);
                return next_wish();  // Which comes back here after the last one.
            }
            for (auto &b : dirty) {
                journal_clean(b.get());
                b->dirty = b->gone = false;
            }
        }
    }
    if (!quit_signal && settings.hot_exit && journal && journal->ok()) {
        // Hot exit keeps unsaved text only through the journal. Write it now
        // and ask before quitting if that failed, such as on a full disk.
        journal_failures();
        flush_journal();
        journal->drain();
        std::string lost;
        const auto failed = journal->take_failures();
        for (auto &b : buffers) {
            const bool here = b->need_base || std::any_of(failed.begin(), failed.end(), [&](const auto &f) { return f.id == b->id; });
            if (here && b->ready && b->unsaved() && !b->preview && b->setup_done) lost += (lost.empty() ? "" : ", ") + b->name();
        }
        if (!lost.empty()) {
            const int answer = ask("Unsaved changes cannot be kept",
                                   "The recovery journal could not be written for " + lost +
                                       ". Quitting now loses those changes. Save them elsewhere with Save As first.",
                                   {{"_Cancel", 0}, {"_Quit Anyway", 1}}, 0);
            if (answer != 1) {
                cancel_quit();
                for (auto &b : buffers)
                    if (b->unsaved()) b->need_base = true;
                schedule_flush();  // Tries again, and marks what it cannot keep.
                return;
            }
        }
    }
    finish_quit();
}

void Window::finish_quit() {
    if (project_closing) launch({"--no-project"});
    quitting = true;
    if (journal_timer) g_source_remove(std::exchange(journal_timer, 0));
    if (retry_timer) g_source_remove(std::exchange(retry_timer, 0));
    flush_journal();
    if (start_guard_timer) start_guard_done();  // Quitting early is not a failed start.
    write_session();
    remember_last();
    if (!(quit_signal && !settings.hot_exit)) journal->mark_closed();
    journal->drain();
    if (keeper) keeper->drain();
    for (auto &b : buffers) b->repl.reset();  // Stops what runs in REPL tabs.
    terminals.clear();
    if (project_app) g_object_unref(std::exchange(project_app, nullptr));
    if (own_app) g_object_unref(std::exchange(own_app, nullptr));
    if (trace) std::fprintf(stderr, "quit\n");
    if (dialog_open) std::_Exit(0);  // Everything is on disk; avoid tearing down a nested loop.
    closed = true;
    // Language servers and their callbacks go before the widgets they update.
    stop_timers();
    copilot.reset();  // Its pause and its answers would find no window.
    if (file_search) {
        // Results must not reach the widgets destroyed below.
        file_search->cancel();
        std::thread([search = std::move(file_search)] {}).detach();
    }
    stop_name_search();
    search_places.clear();
    for (auto &b : buffers) b->workspace = nullptr;
    workspaces.clear();
    tool_install.reset();
    latex_roots.clear();  // Stops running builds; the PDF viewer keeps running.
    build_shown = last_latex_root = nullptr;
    gtk_widget_destroy(window);
}

JournalMeta Window::meta_for(Buffer *b) {
    JournalMeta m;
    m.id = b->id;
    m.path = b->path;
    m.untitled = b->untitled;
    m.partial = b->partial;
    m.bom = b->bom;
    m.charset = b->charset;
    m.eol = b->eol;
    m.disk = b->disk;
    m.gen = b->gen;
    return m;
}

void Window::journal_record(Buffer *b, const SCNotification *n) {
    if (!journal || !journal->ok() || b->preview || b->repl) return;
    if (!b->gen || b->need_base) {
        b->need_base = true;
    } else if ((n->modificationType & SC_MOD_INSERTTEXT) && n->text) {
        try {
            record_insert(b->pending, n->position, n->text, n->length);
        } catch (const std::bad_alloc &) {  // The whole text is tried instead, and says so if it fails.
            b->pending = {};
            b->need_base = true;
        }
    } else if (n->modificationType & SC_MOD_DELETETEXT) {
        record_delete(b->pending, n->position, n->length);
    } else {
        b->need_base = true;
    }
    schedule_flush();
}

void Window::schedule_flush() {
    if (journal_timer || quitting) return;
    journal_timer = g_timeout_add(1000, [](gpointer data) -> gboolean {
        auto *w = static_cast<Window *>(data);
        w->journal_timer = 0;
        w->flush_journal();
        return G_SOURCE_REMOVE;
    }, this);
}

void Window::flush_journal() {
    if (!journal || !journal->ok()) return;
    journal_failures();
    std::vector<std::pair<std::string, uint64_t>> again;  // The texts that could not be kept before.
    for (auto &b : buffers) {
        if (!b->ready || !b->unsaved() || b->preview || !b->setup_done) {
            b->pending.clear();
            continue;
        }
        if (b->need_base || !b->gen || b->logged > checkpoint_bytes) {
            if (checkpoint(b.get()) && !b->unkept.empty()) again.emplace_back(b->id, b->gen);
        } else if (!b->pending.empty()) {
            b->logged += b->pending.size();
            journal->append(b->id, b->gen, std::move(b->pending));
            b->pending.clear();
        }
    }
    journal->then([this, again = std::move(again)] {
        if (closed || quitting) return;
        journal_failures();
        for (const auto &[id, gen] : again)
            for (auto &b : buffers)
                if (b->id == id && b->gen == gen && !b->need_base) b->unkept.clear();
        show_unkept();
    });
}

void Window::journal_failures() {
    std::vector<std::pair<Buffer *, std::string>> failed;
    for (const auto &f : journal->take_failures())
        for (auto &b : buffers)
            if (b->id == f.id && !b->need_base) {
                b->need_base = true;  // The next flush writes the whole text again.
                failed.emplace_back(b.get(), "the recovery journal in " + display_path(journal->dir()) + " could not be written (" + f.error + ")");
            }
    not_kept(failed);
}

// Says it once for each text, and the mark in the bottom bar stays until it is kept.
void Window::not_kept(const std::vector<std::pair<Buffer *, std::string>> &failed) {
    std::string names;
    for (const auto &[b, why] : failed)
        if (std::exchange(b->unkept, why).empty()) names += (names.empty() ? "" : ", ") + b->name();
    if (!names.empty())
        message("Unsaved changes to " + names + " are not protected against a crash: " + failed.back().second + ".");
    if (!failed.empty()) show_unkept();
}

void Window::show_unkept() {
    if (!unkept_label || closed) return;
    std::string tip;
    if (!journal_works()) {
        if (journal && kind != WindowKind::Settings)
            tip = "Unsaved text is not protected, so save often: the folder " + display_path(own_state / "recovery") +
                  " cannot be used (" + journal->problem() + ").";
    } else {
        std::string names, why;
        for (auto &b : buffers)
            if (!b->unkept.empty()) {
                names += (names.empty() ? "" : ", ") + b->name();
                why = b->unkept;
            }
        if (!names.empty()) tip = "Unsaved changes to " + names + " are not protected against a crash: " + why + ". STC keeps trying.";
        // What was in the way may be gone, also when nobody types.
        if (!names.empty() && !retry_timer && !quitting)
            retry_timer = g_timeout_add_seconds(15, [](gpointer data) -> gboolean {
                auto *w = static_cast<Window *>(data);
                w->retry_timer = 0;
                w->flush_journal();
                return G_SOURCE_REMOVE;
            }, this);
    }
    if (tip == unkept_said) return;
    unkept_said = tip;
    gtk_widget_set_tooltip_text(unkept_label, tip.empty() ? nullptr : tip.c_str());
    gtk_widget_set_visible(unkept_label, !tip.empty());
    if (trace) std::fprintf(stderr, "unkept %s\n", tip.empty() ? "none" : tip.c_str());
}

// False when there is no memory for a copy of the text.
bool Window::checkpoint(Buffer *b) {
    try {
        std::string text;
        with_doc(b, [&](Editor &e) { text = e.text(); });
        ++b->gen;
        journal->checkpoint(meta_for(b), std::move(text));
    } catch (const std::bad_alloc &) {
        b->need_base = true;
        b->pending = {};
        not_kept({{b, "there is not enough memory for a copy of it"}});
        return false;
    }
    b->need_base = false;
    b->pending.clear();
    b->logged = 0;
    return true;
}

void Window::journal_clean(Buffer *b) {
    if (b->gen && journal) journal->remove(b->id);
    b->gen = 0;
    b->need_base = false;
    b->pending.clear();
    b->logged = 0;
    if (!std::exchange(b->unkept, {}).empty()) show_unkept();
}

}  // namespace stc
