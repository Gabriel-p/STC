// Python in tabs, after the pythonREPL package for Sublime Text. A run or a
// prompt is a process on pipes. Its tab holds the output, which cannot be
// edited, followed by the input being typed, which Enter sends.
#include "app/window.hpp"

#include <gdk/gdkkeysyms.h>
#include <signal.h>

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace stc {
namespace {

// Bytes of output in one tab. Removing the oldest takes about 10 ms per MiB, so little goes at a time.
constexpr sptr_t kKeptOutput = 6 << 20, kMostOutput = kKeptOutput + (512 << 10);
constexpr int kLoginTimeoutMs = 10000;

// A desktop session may start STC without what ~/.profile adds, such as PATH
// entries, so Python gets the environment of a bash login shell.
std::vector<std::string> login_environment(std::string &error) {
    SpawnOptions shell;
    shell.argv = {"/bin/bash", "--login", "-c", "env -0"};
    return parse_environment(run_captured(shell, kLoginTimeoutMs, error));
}

std::string value_of(const std::vector<std::string> &env, const std::string &name) {
    for (const auto &e : env)
        if (e.starts_with(name + "=")) return e.substr(name.size() + 1);
    return {};
}

bool has_selection(const Editor &e) { return !e.send(SCI_GETSELECTIONEMPTY); }

// The row, counting those of wrapped lines, where the last line begins.
sptr_t last_row(const Editor &e) { return e.send(SCI_VISIBLEFROMDOCLINE, e.send(SCI_GETLINECOUNT) - 1); }

bool at_end(const Editor &e) { return e.send(SCI_GETFIRSTVISIBLELINE) + e.send(SCI_LINESONSCREEN) >= last_row(e); }

// With the line at the top and which of its rows. The number of rows above it is
// no measure: it changes when lines are wrapped.
View::Seen seen_now(const Editor &e) {
    const sptr_t row = e.send(SCI_GETFIRSTVISIBLELINE), line = e.send(SCI_DOCLINEFROMVISIBLE, row);
    return {{line, row - e.send(SCI_VISIBLEFROMDOCLINE, line)}, last_row(e), e.send(SCI_LINESONSCREEN)};
}

}  // namespace

// ── Starting ────────────────────────────────────────────────────────────

// Runs the current file, or opens a prompt when it is not asked to or the tab
// has no file. Every changed file is saved first, unless save_all_on_run is off.
void Window::python_run(bool interactive) {
    BufferPtr b;
    for (auto &open : buffers)
        if (open.get() == active_buffer()) b = open;
    const bool named_soon = b && b->saving && b->saving_to != b->path;  // By Save As.
    const bool runs = !interactive && b && (!b->path.empty() || named_soon), all = settings.python.save_all_on_run;
    if (replacing && (runs || all)) return message("Not run: files are still being replaced. Try again once that is done.");
    const auto not_python = [this](const BufferPtr &b) {
        if (b->lang == Language::Python) return false;
        message(way_to("python_run") + " runs Python files; this is " + std::string(language_name(b->lang)) + ".");
        return true;
    };
    if (runs && !named_soon && not_python(b)) return;
    // All that is unsaved, or only the file that runs, as it is now, whatever is
    // typed until it runs. A tab without a mark may be on its way to the disk as well.
    std::vector<BufferPtr> of;
    for (auto &other : buffers) {
        const bool saved = all || (runs && other == b);
        if (!other->preview && (!other->path.empty() || (other == b && named_soon)) && ((saved && (other->dirty || unread(other.get()))) || under_way(other.get())))
            of.push_back(other);
    }
    std::vector<Taken> texts;  // What is typed in the others stays unsaved.
    if (!all) {
        texts = take_unsaved();
        std::erase_if(texts, [&](const Taken &t) { return !runs || t.of.lock() != b; });
    }
    once_saved(of, [this, interactive, runs, from = focus, name = b ? b->name() : "", weak = std::weak_ptr<Buffer>(b)](const std::string &problem) {
        if (!problem.empty()) return message("Run cancelled: " + problem + ".");
        if (runs) return python_start(weak, name, from);
        when_read(weak.lock().get(), [this, interactive, weak, from] {
            const BufferPtr b = weak.lock();
            open_repl(interactive, is_open(b) ? b->path : fs::path(), from);
        });
    }, all ? nullptr : &texts);
}

// The saves can have taken a while, so the disk is looked at after them. So it is
// if you saved it again meanwhile.
void Window::python_start(const std::weak_ptr<Buffer> &of, const std::string &name, int from) {
    when_read(of.lock().get(), [this, of, name, from] {
        const BufferPtr b = of.lock();
        if (!is_open(b)) return message("Not run: " + name + " was closed.");
        if (under_way(b.get())) {
            const std::vector<Taken> none;
            return once_saved({b}, [this, of, name, from](const std::string &problem) {
                if (!problem.empty()) return message("Run cancelled: " + problem + ".");
                python_start(of, name, from);
            }, &none);
        }
        if (b->lang != Language::Python)
            return message(way_to("python_run") + " runs Python files; this is " + std::string(language_name(b->lang)) + ".");
        if (b->gone) return message("Not run: " + b->name() + " was deleted or moved on disk. Save it first.");
        if (b->dirty && b->conflict)  // Typed and changed since the save.
            return message("Not run: " + b->name() + " changed on disk, and you have changes too. Save it first.");
        open_repl(false, b->path, from);
    });
}

// The group for a new REPL tab: the next pane on the screen, as pythonREPL
// does by default, a fixed one, or the one it was started from.
int Window::repl_group(int from) {
    const std::string &where = settings.python.open_repl_in_group;
    if (where == "false") return from;
    if (where != "true") {
        const int wanted = std::atoi(where.c_str());
        return wanted < columns ? wanted : from;
    }
    const auto order = ordered_groups();
    for (size_t i = 0; i + 1 < order.size(); ++i)
        if (order[i]->index == from) return order[i + 1]->index;
    return from;
}

void Window::open_repl(bool interactive, const fs::path &file, int from) {
    if (from >= columns) from = focus;
    const bool runs_file = !interactive && !file.empty();
    BufferPtr b = make_repl(runs_file ? file : fs::path(), file.empty() ? fs::path(g_get_home_dir()) : file.parent_path());
    b->repl->from_group = from;
    last_repl = b;
    Group &g = *groups[repl_group(from)];
    select(g, add_tab(g, b));
    if (trace) std::fprintf(stderr, "repl opened group=%d interactive=%d\n", g.index, int(b->repl->interactive));
    launch_repl(b, runs_file ? file : fs::path(), file.empty() ? fs::path() : file.parent_path());
}

BufferPtr Window::make_repl(const fs::path &file, const fs::path &cwd) {
    const bool runs_file = !file.empty();
    BufferPtr b = make_buffer();
    b->label = runs_file ? "Python" : "Python >>";
    b->lang = Language::Python;
    b->wrap = settings.get(Language::Python).wrap || force_wrap;
    b->minimap = settings.get(Language::Python).minimap;
    b->doc = util.send(SCI_CREATEDOCUMENT, 0, SC_DOCUMENTOPTION_DEFAULT);
    b->ready = true;
    b->repl = std::make_unique<Repl>();
    Repl &r = *b->repl;
    r.interactive = !runs_file;
    r.cwd = cwd;
    r.file = file;
    r.command = runs_file ? "python -u " + file.string() : "python -u -i in " + display_path(r.cwd);
    return b;
}

// The tab is there at once; the login shell takes a few hundredths of a second.
void Window::launch_repl(const BufferPtr &b, const fs::path &file, const fs::path &folder) {
    struct Shell {
        std::vector<std::string> env;
        std::string error;
    };
    auto shell = std::make_shared<Shell>();
    std::weak_ptr<Buffer> weak = b;
    background([shell] { shell->env = login_environment(shell->error); }, [this, shell, weak, file, folder] {
        BufferPtr b = weak.lock();
        if (!b || !b->repl || closed || quitting) return;
        if (!shell->error.empty())
            message("Python uses STC's own environment: the login shell gave none (" + shell->error + ").");
        start_repl(b, file, folder, std::move(shell->env));
    });
}

void Window::start_repl(const BufferPtr &b, const fs::path &file, const fs::path &folder,
                        std::vector<std::string> base) {
    Repl &r = *b->repl;
    const PythonEnv env = resolve_python(folder, value_of(base, "PATH"));
    if (!env.problem.empty()) {
        message(env.problem);
        repl_write(b.get(), "[" + env.problem + "]\n");
    }
    const auto drop_cells = [&] {
        if (!r.cells.empty()) message("Not run: Python could not be started.");
        r.cells.clear();
    };
    if (env.python.empty()) {
        r.ended = true;
        drop_cells();
        repl_write(b.get(), "No Python interpreter found. “Python: Select Interpreter” sets one for a project.\n");
        return;
    }
    repl_write(b.get(), "[Python interpreter (" + env.origin + "): " + env.python.string() + "]\n\n");
    SpawnOptions options;
    options.argv = {env.python.string(), "-u"};
    options.argv.push_back(file.empty() ? "-i" : file.string());
    options.cwd = r.cwd.string();
    options.base = std::move(base);
    options.unset = {"PYTHONHOME"};  // Would point this Python at another one's library.
    if (env.venv) {
        // As after activating it, for the programs the script starts.
        std::string path = value_of(options.base, "PATH");
        if (path.empty())
            if (const char *own = g_getenv("PATH")) path = own;
        options.env = {{"VIRTUAL_ENV", env.prefix.string()}, {"PATH", (env.prefix / "bin").string() + ":" + path}};
    }
    Buffer *raw = b.get();  // The process goes with the buffer.
    r.process.on_output = [this, raw](const std::string &chunk) {
        if (closed) return;
        repl_output(raw, raw->repl->text.feed(chunk));
        if (!raw->repl->cells.empty()) feed_cells(raw);
    };
    r.process.on_exit = [this, raw](int) {
        if (!closed) repl_ended(raw);
    };
    std::string error;
    if (!r.process.start(options, error, true)) {
        r.ended = true;
        drop_cells();
        repl_write(raw, "Could not start Python: " + error + "\n");
        return;
    }
    r.started = true;
    if (trace)
        std::fprintf(stderr, "repl started pid=%d python=%s source=%s cwd=%s args=%s\n", int(r.process.pid()),
                     env.python.c_str(), env.origin.c_str(), r.cwd.c_str(), options.argv.back().c_str());
}

// ── Output ──────────────────────────────────────────────────────────────

// Where the last bytes before `end` start: with a line, but not at the cost of
// most of a long one.
sptr_t tail_start(const Editor &e, sptr_t end, sptr_t most) {
    sptr_t from = end - most;
    const sptr_t line = e.send(SCI_POSITIONFROMLINE, e.line_of(from) + 1);
    if (line >= from && line <= end && line - from <= (64 << 10)) return line;
    while (from < end && (e.send(SCI_GETCHARAT, from) & 0xc0) == 0x80) ++from;  // Whole letters.
    return from;
}

void Window::repl_write(Buffer *b, const std::string &text) {
    ReplText::Edit edit;
    edit.text = text;
    repl_output(b, edit);
}

// Changes the end of the output. The typed input after it moves along, and so
// does a caret in it.
void Window::repl_output(Buffer *b, const ReplText::Edit &edit) {
    if (edit.text.empty() && !edit.back && !edit.restart_line) return;
    Repl &r = *b->repl;
    struct Place {
        View *view;
        bool caret, anchor;
    };
    std::vector<Place> places;
    for (Group *g : every_group())
        for (auto &v : g->views) {
            if (v->buf != b) continue;
            repl_looked(*v);  // One may have scrolled since the last frame.
            places.push_back({v.get(), v->edit.send(SCI_GETCURRENTPOS) == r.output_end, v->edit.send(SCI_GETANCHOR) == r.output_end});
        }
    with_doc(b, [&](Editor &e) {
        r.writing = true;
        e.send(SCI_SETREADONLY, 0);
        // Undo covers the input being typed, never the output. Its steps hold
        // positions, so they do not survive a change before them.
        e.send(SCI_SETUNDOCOLLECTION, 0);
        sptr_t from = r.output_end;
        if (edit.restart_line) from = e.send(SCI_POSITIONFROMLINE, e.line_of(from));
        else
            for (size_t i = 0; i < edit.back && from > 0; ++i) from = e.send(SCI_POSITIONBEFORE, from);
        if (from < r.output_end) e.send(SCI_DELETERANGE, from, r.output_end - from);
        e.send(SCI_INSERTTEXT, from, edit.text);
        r.output_end = from + static_cast<sptr_t>(edit.text.size());
        if (r.output_end > kMostOutput) {
            const sptr_t gone = tail_start(e, r.output_end, kKeptOutput);
            // The colours move with the text. Without this, Scintilla would
            // highlight all that is left again.
            const sptr_t styled = e.send(SCI_GETENDSTYLED);
            e.send(SCI_DELETERANGE, 0, gone);
            e.send(SCI_STARTSTYLING, std::max<sptr_t>(0, styled - gone));
            r.output_end -= gone;
            if (trace) std::fprintf(stderr, "repl trimmed bytes=%ld\n", long(gone));
        }
        e.send(SCI_SETUNDOCOLLECTION, 1);
        e.send(SCI_EMPTYUNDOBUFFER);
        r.writing = false;
    });
    for (const auto &p : places) {
        const Editor &e = p.view->edit;
        if (p.caret || p.anchor)
            e.send(SCI_SETSELECTION, p.caret ? r.output_end : e.send(SCI_GETCURRENTPOS),
                   p.anchor ? r.output_end : e.send(SCI_GETANCHOR));
        // Follow the output unless the user scrolled up to read it.
        if (p.view->follow) repl_scroll(*p.view);
        p.view->seen = seen_now(e);
    }
    repl_guard(b);
    repl_changed(b);
}

void Window::repl_looked(View &v) {
    const View::Seen now = seen_now(v.edit);
    const bool moved = std::exchange(v.moved, false);
    if (at_end(v.edit)) {
        v.follow = true;
    } else if (now.top < v.seen.top) {
        // Scintilla also goes up by itself, while it wraps or gets a new size.
        const bool own = !moved && (now.rows != v.seen.rows || now.screen != v.seen.screen);
        if (trace && v.follow)
            std::fprintf(stderr, "repl %s top=%ld+%ld from=%ld+%ld rows=%ld from=%ld screen=%ld from=%ld\n", own ? "pushed" : "left", long(now.top.first),
                         long(now.top.second), long(v.seen.top.first), long(v.seen.top.second), long(now.rows), long(v.seen.rows), long(now.screen), long(v.seen.screen));
        if (!own) v.follow = false;
    }
    v.seen = now;
}

// Long lines take their rows only when they are drawn, and a panel, a pane or a
// scroll bar can take some of the view. None of that is scrolling up.
void Window::repl_follow(View &v) {
    repl_looked(v);
    if (trace) std::fprintf(stderr, "repl drawn follow=%d end=%d\n", int(v.follow), int(at_end(v.edit)));
    if (!v.follow || v.follow_tick || at_end(v.edit)) return;
    v.follow_tick = gtk_widget_add_tick_callback(v.edit.widget, [](GtkWidget *, GdkFrameClock *, gpointer data) -> gboolean {
        auto *v = static_cast<View *>(data);
        if (!v->buf || !v->buf->repl) return G_SOURCE_REMOVE;
        v->group->win->repl_looked(*v);
        if (v->follow) v->group->win->repl_scroll(*v);
        v->seen = seen_now(v->edit);
        return G_SOURCE_REMOVE;
    }, &v, [](gpointer data) { static_cast<View *>(data)->follow_tick = 0; });
}

void Window::repl_scroll(View &v) {
    const Editor &e = v.edit;
    if (e.send(SCI_GETCURRENTPOS) >= v.buf->repl->output_end) {
        e.send(SCI_SCROLLCARET);
        return;
    }
    const sptr_t top = last_row(e) + 1 - e.send(SCI_LINESONSCREEN);
    if (top > e.send(SCI_GETFIRSTVISIBLELINE)) e.send(SCI_SETFIRSTVISIBLELINE, top);
}

// The text can be changed only while every selection is in the input.
void Window::repl_guard(Buffer *b) {
    const Repl &r = *b->repl;
    bool locked = r.ended;
    Group *g = current().shown == b ? &current() : group_showing(b);
    if (g) {
        const Editor &e = g->view->edit;
        for (sptr_t i = 0, n = e.send(SCI_GETSELECTIONS); i < n; ++i)
            locked |= e.send(SCI_GETSELECTIONNSTART, i) < r.output_end;
        if (locked != bool(e.send(SCI_GETREADONLY))) e.send(SCI_SETREADONLY, locked);
    } else if (r.ended) {
        with_doc(b, [](Editor &e) { e.send(SCI_SETREADONLY, 1); });
    }
}

void Window::repl_ended(Buffer *b) {
    Repl &r = *b->repl;
    repl_output(b, r.text.feed({}, true));
    r.ended = true;
    r.cells.clear();
    repl_write(b, r.killed ? "\n***Python stopped***\n" : "\n***Python ended***\n");
    if (trace) std::fprintf(stderr, "repl ended killed=%d row=%ld\n", int(r.killed),
                            long(current().view->edit.send(SCI_TEXTHEIGHT, 0)));
    refresh();
    schedule_session();
    keep_repls(true);
    if (!settings.python.view_auto_close) return;
    // Later: closing the tab destroys the process that is reporting this.
    struct Close {
        Window *w;
        std::weak_ptr<Buffer> buffer;
    };
    auto *close = new Close{this, {}};
    for (auto &other : buffers)
        if (other.get() == b) close->buffer = other;
    g_idle_add_full(G_PRIORITY_DEFAULT, [](gpointer data) -> gboolean {
        auto *c = static_cast<Close *>(data);
        BufferPtr b = c->buffer.lock();
        if (!b || c->w->closed) return G_SOURCE_REMOVE;
        for (Group *g : c->w->every_group())
            for (int i = static_cast<int>(g->tabs.size()) - 1; i >= 0; --i)
                if (g->tabs[i].buf == b) c->w->close_tab(*g, i);
        return G_SOURCE_REMOVE;
    }, close, [](gpointer data) { delete static_cast<Close *>(data); });
}

// ── Input ───────────────────────────────────────────────────────────────

std::string Window::repl_input(Buffer *b) {
    std::string text;
    with_doc(b, [&](Editor &e) { text = e.range(b->repl->output_end, e.send(SCI_GETLENGTH)); });
    return text;
}

void Window::repl_set_input(const std::string &text) {
    Buffer *b = current().shown;
    const Editor &e = current().view->edit;
    const sptr_t end = b->repl->output_end;
    e.send(SCI_SETREADONLY, 0);
    e.send(SCI_BEGINUNDOACTION);
    e.send(SCI_DELETERANGE, end, e.send(SCI_GETLENGTH) - end);
    e.send(SCI_INSERTTEXT, end, text);
    e.send(SCI_ENDUNDOACTION);
    e.send(SCI_GOTOPOS, e.send(SCI_GETLENGTH));
    repl_guard(b);
}

void Window::repl_enter() {
    Buffer *b = current().shown;
    Repl &r = *b->repl;
    if (!r.process.running()) return;
    const Editor &e = current().view->edit;
    const std::string input = repl_input(b);
    r.history.push(input);
    r.writing = true;
    e.send(SCI_SETREADONLY, 0);
    e.send(SCI_INSERTTEXT, e.send(SCI_GETLENGTH), std::string("\n"));
    r.output_end = e.send(SCI_GETLENGTH);  // What was typed is now part of the output.
    r.writing = false;
    e.send(SCI_EMPTYUNDOBUFFER);
    e.send(SCI_GOTOPOS, r.output_end);
    repl_guard(b);
    r.process.write(input + "\n");
    repl_changed(b);
    if (trace) std::fprintf(stderr, "repl sent bytes=%zu\n", input.size() + 1);
}

// Keys that differ from a file's: history, and stops at the start of the input.
bool Window::repl_key(guint key, unsigned mods) {
    Buffer *b = current().shown;
    Repl &r = *b->repl;
    Editor &e = current().view->edit;
    repl_guard(b);
    const bool plain = !mods, shift = mods == GDK_SHIFT_MASK, control = mods == GDK_CONTROL_MASK;
    const sptr_t caret = e.send(SCI_GETCURRENTPOS);
    const bool arrows = settings.python.history_arrows;
    const bool older = arrows ? plain && (key == GDK_KEY_Up || key == GDK_KEY_KP_Up)
                              : mods == GDK_MOD1_MASK && key == GDK_KEY_p;
    const bool newer = arrows ? plain && (key == GDK_KEY_Down || key == GDK_KEY_KP_Down)
                              : mods == GDK_MOD1_MASK && key == GDK_KEY_n;
    if (older || newer) {
        if (r.ended) return false;  // The arrows move the caret in what is left.
        repl_set_input(r.history.step(repl_input(b), older ? -1 : 1));
        return true;
    }
    switch (key) {
    case GDK_KEY_BackSpace:
        if (plain || shift) {
            for (sptr_t i = 0, n = e.send(SCI_GETSELECTIONS); i < n; ++i)
                if (e.send(SCI_GETSELECTIONNSTART, i) == r.output_end && e.send(SCI_GETSELECTIONNEND, i) == r.output_end)
                    return true;
            return false;
        }
        if ((control || mods == (GDK_CONTROL_MASK | GDK_SHIFT_MASK)) && !has_selection(e)) {
            // A word or the line back, but not past the start of the input.
            if (caret <= r.output_end) return true;
            e.single_selection();
            e.send(control ? SCI_WORDLEFTEXTEND : SCI_HOMEEXTEND);
            if (e.send(SCI_GETCURRENTPOS) < r.output_end) e.send(SCI_SETSELECTION, r.output_end, caret);
            e.send(SCI_REPLACESEL, 0, std::string());
            return true;
        }
        return false;
    case GDK_KEY_Left:
    case GDK_KEY_KP_Left:
        return caret == r.output_end && (shift || (plain && !has_selection(e)));
    case GDK_KEY_Home:
    case GDK_KEY_KP_Home: {
        if (!(plain || shift) || caret < r.output_end) return false;
        const sptr_t home = std::max(r.output_end, e.send(SCI_POSITIONFROMLINE, e.line_of(caret)));
        e.send(SCI_SETSELECTION, home, shift ? e.send(SCI_GETANCHOR) : home);
        e.send(SCI_SCROLLCARET);
        return true;
    }
    case GDK_KEY_l:
        if (!control) return false;
        repl_clear();
        return true;
    case GDK_KEY_c:
        // As in a terminal, but a selection is copied.
        if (!control || has_selection(e) || !r.process.running()) return false;
        python_interrupt();
        return true;
    }
    return false;
}

// Empties the input. False when there is none.
bool Window::repl_escape() {
    if (current().shown->repl->ended || repl_input(current().shown).empty()) return false;
    repl_set_input({});
    return true;
}

// ── Commands ────────────────────────────────────────────────────────────

// The REPL a command is about: the tab in front, or the last one used.
BufferPtr Window::command_repl() {
    if (Buffer *b = current().shown; b && b->repl)
        for (auto &other : buffers)
            if (other.get() == b) return other;
    BufferPtr b = last_repl.lock();
    if (!b) message("No Python tab is open.");
    return b;
}

// Deletes the output but for its last line, which holds the prompt.
void Window::repl_clear() {
    BufferPtr b = command_repl();
    if (!b) return;
    Repl &r = *b->repl;
    if (current().shown == b.get()) repl_escape();
    with_doc(b.get(), [&](Editor &e) {
        r.writing = true;
        e.send(SCI_SETREADONLY, 0);
        e.send(SCI_SETUNDOCOLLECTION, 0);
        const sptr_t gone = e.send(SCI_POSITIONFROMLINE, e.line_of(r.output_end));
        e.send(SCI_DELETERANGE, 0, gone);
        r.output_end -= gone;
        e.send(SCI_SETUNDOCOLLECTION, 1);
        e.send(SCI_EMPTYUNDOBUFFER);
        r.writing = false;
    });
    if (current().shown == b.get()) {
        const Editor &e = current().view->edit;
        e.send(SCI_GOTOPOS, e.send(SCI_GETLENGTH));
    }
    repl_guard(b.get());
    repl_changed(b.get());
    if (trace) std::fprintf(stderr, "repl cleared\n");
}

void Window::python_interrupt() {
    BufferPtr b = command_repl();
    if (!b) return;
    if (!b->repl->process.running()) return message("Nothing is running in " + b->name() + ".");
    b->repl->process.kill(SIGINT);
}

void Window::python_kill() {
    BufferPtr b = command_repl();
    if (!b) return;
    if (!b->repl->process.running()) return message("Nothing is running in " + b->name() + ".");
    b->repl->killed = true;
    b->repl->process.kill(SIGKILL);
}

// Opens a `File "x.py", line 3` or `> x.py(3)` location.
bool Window::repl_open_location(Buffer *b, const std::string &text, bool own_code) {
    static GRegex *location = g_regex_new(R"re(File "([^"\n]+)", line ([0-9]+)|^> ([^\s(]+\.pyw?)\(([0-9]+)\)|([^\s:"'()]+\.pyw?):([0-9]+))re",
                                          GRegexCompileFlags(G_REGEX_OPTIMIZE | G_REGEX_MULTILINE), GRegexMatchFlags(0), nullptr);
    std::string file;
    long line = 0;
    GMatchInfo *info = nullptr;
    g_regex_match(location, text.c_str(), GRegexMatchFlags(0), &info);
    for (; g_match_info_matches(info); g_match_info_next(info, nullptr)) {
        for (int form = 1; form <= 5; form += 2) {
            char *name = g_match_info_fetch(info, form), *number = g_match_info_fetch(info, form + 1);
            // The last one counts. A traceback's last frames may be in the
            // standard library or a package, which own_code skips.
            if (name && *name && *name != '<' && !(own_code && (form == 5 || std::strstr(name, "/lib/python")))) {
                file = name;
                line = std::strtol(number, nullptr, 10);
            }
            g_free(name);
            g_free(number);
        }
    }
    g_match_info_free(info);
    if (file.empty()) return false;
    fs::path path = file;
    if (path.is_relative()) path = b->repl->cwd / path;
    path = path.lexically_normal();
    std::error_code ec;
    if (!fs::exists(path, ec)) {
        message("Not found: " + path.string());
        return true;
    }
    if (trace) std::fprintf(stderr, "repl location %s:%ld\n", path.c_str(), line);
    open_path(path, line, 1, b->repl->from_group);
    return true;
}

void Window::repl_traceback() {
    BufferPtr b = command_repl();
    if (!b) return;
    std::string text;
    with_doc(b.get(), [&](Editor &e) { text = e.text(); });
    if (!repl_open_location(b.get(), text, true)) message("No traceback location in " + b->name() + ".");
}

}  // namespace stc
