#include "app/window.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <tuple>
#include <set>
#include <optional>
#include <thread>

namespace stc {
namespace {
GtkWidget *toggle(GtkWidget *box, const char *text, const char *tip) {
    auto *b = gtk_toggle_button_new_with_label(text);
    gtk_widget_set_tooltip_text(b, tip);
    gtk_widget_set_focus_on_click(b, false);
    gtk_box_pack_start(GTK_BOX(box), b, false, false, 0);
    return b;
}

bool active(GtkWidget *t) {
    return gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(t));
}

std::string plural(size_t n, const char *word) {
    const std::string w = word;
    return grouped(n) + " " + w + (n == 1 ? "" : w.ends_with("ch") ? "es" : "s");
}
}  // namespace

std::string grouped(size_t n) {
    std::string digits = std::to_string(n), out;
    for (size_t i = 0; i < digits.size(); ++i) {
        if (i && (digits.size() - i) % 3 == 0) out += ',';
        out += digits[i];
    }
    return out;
}

// Three rows as in Sublime Text: the options, then a named field and its button.
// What the search found is told under the options.
void Window::build_search_bar() {
    search_bar = gtk_grid_new();
    gtk_widget_set_name(search_bar, "findbar");
    auto *grid = GTK_GRID(search_bar);
    gtk_grid_set_row_spacing(grid, 5);
    gtk_grid_set_column_spacing(grid, 8);
    auto *options = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    gtk_grid_attach(grid, options, 0, 0, 1, 1);
    search_regex = toggle(options, ".*", "Regular expression (PCRE)");
    search_case = toggle(options, "Aa", "Match case");
    search_word = toggle(options, "“”", "Whole words");
    search_context = toggle(options, "≡", "Show two lines around each match");
    search_status = gtk_label_new("");
    gtk_widget_set_name(search_status, "findcount");
    gtk_label_set_xalign(GTK_LABEL(search_status), 0);
    gtk_label_set_yalign(GTK_LABEL(search_status), 0);
    gtk_label_set_line_wrap(GTK_LABEL(search_status), true);
    gtk_label_set_lines(GTK_LABEL(search_status), 3);
    gtk_label_set_ellipsize(GTK_LABEL(search_status), PANGO_ELLIPSIZE_END);
    gtk_label_set_max_width_chars(GTK_LABEL(search_status), 1);  // As wide as the options above it.
    gtk_grid_attach(grid, search_status, 0, 1, 1, 2);
    auto field = [&](int row, const char *name, const char *placeholder) {
        auto *l = gtk_label_new(name);
        gtk_label_set_xalign(GTK_LABEL(l), 1);
        gtk_grid_attach(grid, l, 1, row, 1, 1);
        auto *e = gtk_entry_new();
        if (*placeholder) gtk_entry_set_placeholder_text(GTK_ENTRY(e), placeholder);
        gtk_widget_set_hexpand(e, true);
        gtk_grid_attach(grid, e, 2, row, 1, 1);
        return e;
    };
    auto press = [&](int row, const char *text, const char *tip, void (*run)(Window *)) {
        auto *b = gtk_button_new_with_label(text);
        gtk_widget_set_tooltip_text(b, tip);
        gtk_widget_set_focus_on_click(b, false);
        g_signal_connect_swapped(b, "clicked", G_CALLBACK(run), this);
        gtk_grid_attach(grid, b, 3, row, 1, 1);
        return b;
    };
    search_entry = field(0, "Find:", "");
    where_entry = field(1, "Where:", "The project  ·  ~/a/folder/, src/, *.py, -build/, <open files>");
    search_replace = field(2, "Replace:", "");
    search_go = press(0, "Find", "Search  ·  Enter", [](Window *w) {
        if (w->file_search) w->cancel_search(true);
        else w->start_search(false);
    });
    press(1, "…", "Add folders and filters to Where", [](Window *w) { w->where_menu(); });
    press(2, "Replace", "Replace in the found files, as unsaved changes  ·  Enter in Replace",
          [](Window *w) { w->replace_in_files(); });
    auto keys = callback([](GtkWidget *e, GdkEventKey *ev, Window *w) -> gboolean {
        if (ev->keyval == GDK_KEY_Tab || ev->keyval == GDK_KEY_ISO_Left_Tab) {
            GtkWidget *order[] = {w->search_entry, w->where_entry, w->search_replace};
            int at = 0;
            for (int i = 0; i < 3; ++i)
                if (order[i] == e) at = i;
            const int step = ev->keyval == GDK_KEY_ISO_Left_Tab || (ev->state & GDK_SHIFT_MASK) ? 2 : 1;
            gtk_widget_grab_focus(order[(at + step) % 3]);
            return true;
        }
        if (ev->keyval != GDK_KEY_Return && ev->keyval != GDK_KEY_KP_Enter) return false;
        if (e == w->search_replace) w->replace_in_files();
        else w->start_search(false);
        return true;
    });
    for (auto *e : {search_entry, where_entry, search_replace}) g_signal_connect(e, "key-press-event", keys, this);
    gtk_box_pack_start(GTK_BOX(body_box), search_bar, false, false, 0);
    gtk_box_reorder_child(GTK_BOX(body_box), search_bar, 1);
    gtk_widget_set_no_show_all(search_bar, true);
}

// The file "<current file>" means: the one shown when the bar opened.
const Buffer *Window::searched_from() const {
    for (const auto &b : buffers)
        if (b->serial == search_from) return b.get();
    return nullptr;
}

void Window::add_where(const std::string &item) {
    std::string text = gtk_entry_get_text(GTK_ENTRY(where_entry));
    while (!text.empty() && (text.back() == ' ' || text.back() == ',')) text.pop_back();
    text += (text.empty() ? "" : ", ") + item;
    gtk_entry_set_text(GTK_ENTRY(where_entry), text.c_str());
    gtk_widget_grab_focus(where_entry);
    gtk_editable_set_position(GTK_EDITABLE(where_entry), -1);
}

// Folders to search, chosen one or several at a time.
void Window::add_where_folders() {
    if (trace) std::fprintf(stderr, "dialog where\n");
    dialog_open = true;
    auto *picker = gtk_file_chooser_dialog_new("Find in Folders", GTK_WINDOW(window), GTK_FILE_CHOOSER_ACTION_SELECT_FOLDER,
                                               "_Cancel", GTK_RESPONSE_CANCEL, "_Add", GTK_RESPONSE_ACCEPT, nullptr);
    gtk_file_chooser_set_select_multiple(GTK_FILE_CHOOSER(picker), true);
    if (!project_root.empty()) gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(picker), project_root.c_str());
    std::vector<std::string> chosen;
    if (gtk_dialog_run(GTK_DIALOG(picker)) == GTK_RESPONSE_ACCEPT) {
        GSList *names = gtk_file_chooser_get_filenames(GTK_FILE_CHOOSER(picker));
        for (GSList *n = names; n; n = n->next) chosen.push_back(static_cast<const char *>(n->data));
        g_slist_free_full(names, g_free);
    }
    gtk_widget_destroy(picker);
    dialog_open = false;
    for (const auto &path : chosen) add_where(where_text(path));
}

// How Where names just this folder: ./… inside the project, ~/… or absolute outside.
std::string Window::where_text(const fs::path &folder) const {
    if (folder == project_root) return "./";
    return (project_relative(folder) ? "./" + *project_relative(folder) : home_path(folder)) + "/";
}

void Window::where_menu() {
    auto *menu = gtk_menu_new();
    gtk_menu_attach_to_widget(GTK_MENU(menu), where_entry, nullptr);
    auto item = [&](const char *title, std::function<void()> run) {
        auto *i = gtk_menu_item_new_with_label(title);
        g_signal_connect_data(i, "activate", callback([](GtkMenuItem *, std::function<void()> *f) { (*f)(); }),
                              new std::function<void()>(std::move(run)),
                              [](gpointer d, GClosure *) { delete static_cast<std::function<void()> *>(d); }, GConnectFlags(0));
        gtk_menu_shell_append(GTK_MENU_SHELL(menu), i);
        return i;
    };
    item("Add Folders…", [this] { add_where_folders(); });
    if (!project_root.empty()) item("Add Project Folder", [this] { add_where("<open folders>"); });
    item("Add Open Files", [this] { add_where("<open files>"); });
    item("Add Current File", [this] { add_where("<current file>"); });
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), gtk_separator_menu_item_new());
    item("Only Python Files", [this] { add_where("*.py"); });
    item("Only LaTeX Files", [this] { add_where("*.tex, *.bib"); });
    item("Leave Out…", [this] { add_where("-"); });
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), gtk_separator_menu_item_new());
    item("Clear", [this] {
        gtk_entry_set_text(GTK_ENTRY(where_entry), "");
        gtk_widget_grab_focus(where_entry);
    });
    gtk_widget_show_all(menu);
    g_signal_connect(menu, "deactivate", G_CALLBACK(+[](GtkWidget *m, gpointer) {
        g_idle_add([](gpointer data) -> gboolean {
            gtk_widget_destroy(GTK_WIDGET(data));
            return G_SOURCE_REMOVE;
        }, m);
    }), nullptr);
    if (trace) std::fprintf(stderr, "where menu\n");
    gtk_menu_popup_at_widget(GTK_MENU(menu), where_entry, GDK_GRAVITY_NORTH_EAST, GDK_GRAVITY_SOUTH_EAST, nullptr);
}

// Files of folders outside the project, listed again for each search under the
// same ignore rules. False while a list is being read; the search then starts
// when it is ready.
bool Window::list_places(const std::vector<fs::path> &places) {
    std::error_code ec;
    std::erase_if(search_places, [&](const auto &index) {
        return std::find(places.begin(), places.end(), index->root()) == places.end() ||
               (!index->scanning() && g_get_monotonic_time() - index->finished_us() > 2000000);
    });
    for (const auto &place : places) {
        if (!fs::is_directory(place, ec)) continue;
        if (std::any_of(search_places.begin(), search_places.end(), [&](const auto &i) { return i->root() == place; })) continue;
        search_places.push_back(std::make_unique<ProjectIndex>(
            place, ProjectFilter::defaults(settings.exclude_patterns, settings.binary_patterns, settings.gitignore),
            [this](const SnapshotPtr &snap) {
                if (!snap->complete || !search_waiting) return;
                for (const auto &i : search_places)
                    if (!i->snapshot() || !i->snapshot()->complete) return;
                g_idle_add([](gpointer data) -> gboolean {
                    auto *w = static_cast<Window *>(data);
                    if (!w->closed && std::exchange(w->search_waiting, false)) w->start_search(w->search_replace_after);
                    return G_SOURCE_REMOVE;
                }, this);
            }));
    }
    return std::all_of(search_places.begin(), search_places.end(),
                       [](const auto &i) { return i->snapshot() && i->snapshot()->complete; });
}

void Window::show_search() {
    if (!search_bar) build_search_bar();
    hide_find();
    Group &g = current();
    if (g.shown && !g.shown->results) search_from = g.shown->serial;
    if (g.shown && !g.shown->results) {
        const std::string selection = g.view->edit.selected();
        if (!selection.empty() && selection.find_first_of("\r\n") == std::string::npos) {
            if (active(search_regex)) {
                char *escaped = g_regex_escape_string(selection.c_str(), -1);
                gtk_entry_set_text(GTK_ENTRY(search_entry), escaped);
                g_free(escaped);
            } else {
                gtk_entry_set_text(GTK_ENTRY(search_entry), selection.c_str());
            }
        }
    }
    gtk_widget_set_no_show_all(search_bar, false);
    gtk_widget_show_all(search_bar);
    gtk_widget_grab_focus(search_entry);
}

void Window::hide_search() {
    if (!search_bar || !gtk_widget_get_visible(search_bar)) return;
    gtk_widget_hide(search_bar);
    gtk_widget_grab_focus(current().view->edit.widget);
}

void Window::start_search(bool then_replace) {
    const gint64 called = g_get_monotonic_time();
    if (!search_bar) build_search_bar();
    step_build = false;  // "Next result" follows the new results.
    SearchOptions options;
    options.pattern = gtk_entry_get_text(GTK_ENTRY(search_entry));
    options.regex = active(search_regex);
    options.case_sensitive = active(search_case);
    options.whole_word = active(search_word);
    options.context = active(search_context) ? 2 : 0;
    options.replacement = gtk_entry_get_text(GTK_ENTRY(search_replace));
    options.replace = then_replace || !options.replacement.empty();
    options.find_only = !then_replace;
    if (const char *delay = g_getenv("STC_SEARCH_DELAY_US")) options.delay_us = std::atoi(delay);
    const std::string where = gtk_entry_get_text(GTK_ENTRY(where_entry));
    if (options.pattern.empty()) {
        message("Type what to find first.");
        gtk_widget_grab_focus(search_entry);
        return;
    }
    if (file_search) cancel_search(false);
    search_waiting = false;
    const WhereFilter filter_where(where, project_root);
    if (!filter_where.missing.empty()) {
        message("Find in Files: there is no " + filter_where.missing.front() + ".");
        gtk_widget_grab_focus(where_entry);
        return;
    }
    const bool whole = filter_where.whole_project() && !project_root.empty();
    const bool indexing = whole && (!files || !files->complete);
    if (!list_places(filter_where.places) || indexing) {
        search_waiting = true;
        search_replace_after = then_replace;
        gtk_label_set_text(GTK_LABEL(search_status), indexing ? "Indexing…" : "Listing files…");
        message(indexing ? "Indexing the project; the search starts when the index is ready." : "Listing the folders' files…");
        return;
    }
    // The text of a tab that came back unsaved and was not shown yet is in the recovery log.
    std::vector<BufferPtr> hidden;
    for (auto &b : buffers)
        if (unread(b.get()) && !b->failed && !b->path.empty()) hidden.push_back(b);
    if (!hidden.empty()) {
        message("Reading the unsaved text of " + plural(hidden.size(), "tab") + "…");
        return when_recovered(hidden, [this, then_replace](const std::string &) { start_search(then_replace); });
    }
    std::string unrecovered;
    for (auto &b : buffers)
        if (unread(b.get()) && unrecovered.empty()) unrecovered = b->name();
    if (!unrecovered.empty()) message("The unsaved text of " + unrecovered + " could not be recovered, so its file on the disk is searched.");
    // Unsaved buffers are searched at their current text instead of the disk.
    struct Unsaved {
        std::shared_ptr<const std::string> text;
        uint64_t buffer = 0, revision = 0;
    };
    std::map<std::string, Unsaved> unsaved;
    for (auto &b : buffers) {
        if (!b->ready || !b->dirty || b->path.empty() || b->preview) continue;
        auto text = std::make_shared<std::string>();
        with_doc(b.get(), [&](Editor &e) { *text = e.text(); });
        unsaved[project_relative(b->path).value_or(b->path.string())] = {std::move(text), b->serial, b->revision};
    }
    auto source = [&](std::string key) {
        const auto it = unsaved.find(key);
        if (it == unsaved.end()) return TextSearch::Source{std::move(key), nullptr};
        return TextSearch::Source{std::move(key), it->second.text, it->second.buffer, it->second.revision};
    };
    std::vector<TextSearch::Source> sources;
    std::set<std::string> listed;  // Absolute or project-relative, to search each file once.
    auto add = [&](std::string key) {
        if (!listed.insert(key).second) return;
        sources.push_back(source(std::move(key)));
    };
    if (whole) {
        // Alone, the project's files cannot repeat: skip the check for speed.
        const bool alone = filter_where.places.empty() && !filter_where.open_files && !filter_where.current_file;
        const std::string root = project_root.string();
        for (auto &chunk : files->chunks)
            for (size_t i = 0; i < chunk->size(); ++i) {
                const std::string_view rel = chunk->path(i);
                if (!filter_where.accepts(rel, chunk->base.empty() ? root : chunk->base)) continue;
                std::string key = chunk->base.empty() ? std::string(rel) : chunk->base + "/" + std::string(rel);
                auto it = unsaved.find(key);
                if (it != unsaved.end() || !alone) listed.insert(key);
                sources.push_back(source(std::move(key)));
            }
        // Unsaved files that are not on disk yet.
        for (auto &[key, text] : unsaved) {
            const fs::path path = project_root / key, folder = project_folder(path);
            if (!folder.empty() && !listed.count(key) && filter_where.accepts(path.lexically_relative(folder).string(), folder.string())) sources.push_back(source(key));
        }
    }
    for (const auto &place : filter_where.places) {
        std::error_code ec;
        if (!fs::is_directory(place, ec)) {
            add(project_relative(place).value_or(place.string()));
            continue;
        }
        for (const auto &index : search_places) {
            if (index->root() != place) continue;
            const SnapshotPtr list = index->snapshot();
            for (auto &chunk : list->chunks)
                for (size_t i = 0; i < chunk->size(); ++i) {
                    const std::string_view rel = chunk->path(i);
                    if (!filter_where.matches(rel, place.string())) continue;
                    const fs::path path = place / rel;
                    add(project_relative(path).value_or(path.string()));
                }
        }
    }
    if (filter_where.open_files || filter_where.current_file || (project_root.empty() && filter_where.places.empty())) {
        const Buffer *shown = filter_where.current_file ? searched_from() : nullptr;
        for (auto &b : buffers) {
            if (b->path.empty() || b->preview) continue;
            if (filter_where.current_file && !filter_where.open_files && b.get() != shown) continue;
            const std::string key = project_relative(b->path).value_or(b->path.string());
            if (filter_where.matches(key, project_root.string())) add(key);
        }
    }
    const size_t total = sources.size();
    const gint64 listed_at = g_get_monotonic_time();
    file_search = std::make_unique<TextSearch>(project_root.empty() ? fs::path("/") : project_root, std::move(sources), options);
    if (!file_search->error().empty()) {
        message("Find in Files: " + file_search->error());
        gtk_label_set_text(GTK_LABEL(search_status), file_search->error().starts_with("Replacement") ? "Invalid replacement" : "Invalid pattern");
        file_search.reset();
        return;
    }
    options.replace = file_search->replacing();
    const gint64 created_at = g_get_monotonic_time();
    search_options = options;
    search_where = where;
    search_started = g_get_monotonic_time();
    search_files = search_matches = 0;
    search_found.clear();
    search_done = false;
    search_replace_after = then_replace;
    result_files.clear();
    result_refs.clear();
    result_cursor = 0;

    // Reuse the Find Results tab, or make one.
    bool alive = results && std::find(buffers.begin(), buffers.end(), results) != buffers.end();
    Group &g = current();
    if (!alive) {
        results = make_buffer();
        results->label = "Find Results";
        results->preview = true;
        results->results = true;
        results->ready = true;
        results->doc = util.send(SCI_CREATEDOCUMENT, 0, SC_DOCUMENTOPTION_DEFAULT);
        with_doc(results.get(), [&](Editor &e) { setup(e, results.get()); });
    }
    const gint64 clearing = g_get_monotonic_time();
    if (alive) {
        // Deleting 50,000 result lines takes about 100 ms; releasing the old
        // document and starting a new one takes about 1 ms.
        const sptr_t old = results->doc;
        results->doc = util.send(SCI_CREATEDOCUMENT, 0, SC_DOCUMENTOPTION_DEFAULT);
        for (auto &grp : groups)
            for (auto &v : grp->views)
                if (v->buf == results.get()) {
                    v->edit.send(SCI_SETDOCPOINTER, 0, results->doc);
                    v->edit.send(SCI_SETSCROLLWIDTH, 1);
                    v->doc = results->doc;
                }
        with_doc(results.get(), [&](Editor &e) { setup(e, results.get()); });
        util.send(SCI_RELEASEDOCUMENT, 0, old);
    }
    const gint64 cleared = g_get_monotonic_time();
    int at = -1;
    Group *home = &g;
    for (auto &grp : groups)
        for (size_t i = 0; i < grp->tabs.size(); ++i)
            if (grp->tabs[i].buf == results) {
                home = grp.get();
                at = static_cast<int>(i);
            }
    if (at < 0) at = add_tab(g, results);
    home->tabs[at].placed = false;
    hide_search();
    select(*home, at);
    std::string flags;
    if (options.regex) flags += ", regex";
    if (options.case_sensitive) flags += ", case";
    if (options.whole_word) flags += ", whole word";
    std::string head = "Searching " + plural(total, "file") + " for “" + options.pattern + "”"
                       + (flags.empty() ? "" : " (" + flags.substr(2) + ")");
    if (!where.empty()) head += " in " + where;
    if (options.replace) head += " · replacing with “" + options.replacement + "”";
    append_results(head + "\n\n", {{0, static_cast<sptr_t>(head.size()), dim_indicator}});
    result_refs.resize(2);
    gtk_label_set_text(GTK_LABEL(search_status), "Searching…");
    if (trace)
        std::fprintf(stderr, "search started files=%zu setup_ms=%ld list_ms=%ld create_ms=%ld clear_ms=%ld\n", total,
                     long((g_get_monotonic_time() - called) / 1000), long((listed_at - called) / 1000),
                     long((created_at - listed_at) / 1000), long((cleared - clearing) / 1000));
    search_timer = g_timeout_add(40, [](gpointer data) -> gboolean {
        auto *w = static_cast<Window *>(data);
        w->poll_search();
        return w->search_timer ? G_SOURCE_CONTINUE : G_SOURCE_REMOVE;
    }, this);
}

void Window::append_results(const std::string &text, const std::vector<std::tuple<sptr_t, sptr_t, int>> &marks) {
    if (!results || text.empty()) return;
    with_doc(results.get(), [&](Editor &e) {
        const sptr_t base = e.send(SCI_GETLENGTH);
        e.send(SCI_SETREADONLY, 0);
        e.send(SCI_APPENDTEXT, text.size(), reinterpret_cast<sptr_t>(text.data()));
        int current_indicator = -1;
        for (const auto &[offset, length, indicator] : marks) {
            if (indicator != current_indicator) {
                e.send(SCI_SETINDICATORCURRENT, indicator);
                current_indicator = indicator;
            }
            if (length > 0) e.send(SCI_INDICATORFILLRANGE, base + offset, length);
        }
        e.send(SCI_SETREADONLY, 1);
        e.send(SCI_SETSAVEPOINT);
    });
}

void Window::poll_search() {
    if (!file_search || closed) {
        search_timer = 0;
        return;
    }
    // 600 one-line results take about 3 ms to format and write here.
    constexpr size_t kSliceFiles = 600;
    std::vector<SearchFile> found;
    const bool done = file_search->take(found, kSliceFiles);
    std::string text;
    std::vector<std::tuple<sptr_t, sptr_t, int>> marks;
    for (auto &file : found) {
        const int index = static_cast<int>(result_files.size());
        result_files.push_back(file.path);
        const std::string shown = file.path.starts_with("/") ? display_path(file.path) : file.path;
        const std::string heading = shown + (file.buffer ? " (unsaved):" : ":");
        marks.emplace_back(text.size(), shown.size(), heading_indicator);
        text += heading + "\n";
        result_refs.push_back({index, 0, 0, 0, true, false});
        char number[32];
        const SearchLine *above = nullptr;
        for (const auto &line : file.lines) {
            const bool hit = !line.matches.empty();
            if (search_options.context && above && line.line > above->line + 1) {
                text += "     ..\n";  // As in Sublime, between places that do not touch.
                marks.emplace_back(text.size() - 8, 7, dim_indicator);
                result_refs.push_back({});
            }
            above = &line;
            const int width = std::snprintf(number, sizeof number, hit ? "%7u:  " : "%7u   ", line.line + 1);
            marks.emplace_back(text.size(), width - 2, dim_indicator);
            const sptr_t start = static_cast<sptr_t>(text.size()) + width;
            text += number;
            text += line.text;
            text += '\n';
            for (const auto &m : line.matches) {
                if (m.column < line.shown_from) continue;
                const uint32_t at = m.column - line.shown_from;
                if (at >= line.text.size()) continue;
                const uint32_t length = std::min<uint32_t>(m.length, static_cast<uint32_t>(line.text.size()) - at);
                marks.emplace_back(start + at, length, result_indicator);
            }
            if (hit) result_refs.push_back({index, line.line, line.matches.front().column, line.matches.front().length, false, false});
            else result_refs.push_back({index, line.line, 0, 0, false, true});
        }
        text += "\n";
        result_refs.push_back({});
        ++search_files;
        search_matches += file.matches;
        if (search_options.replace) search_found.push_back(std::move(file));
    }
    // Marks must be applied in indicator groups; sorting keeps each group's order.
    std::stable_sort(marks.begin(), marks.end(), [](const auto &a, const auto &b) { return std::get<2>(a) < std::get<2>(b); });
    append_results(text, marks);
    gtk_label_set_text(GTK_LABEL(search_status),
                       (grouped(file_search->searched()) + "/" + grouped(file_search->total()) + " files · "
                        + plural(search_matches, "match"))
                           .c_str());
    if (!done) show_search_going(true);
    if (done) {
        finish_search();
    } else if (found.size() == kSliceFiles && !search_idle && g_get_monotonic_time() - last_key_us > 150000) {
        // Input and painting run first; the rest follows when they are done.
        // While keys arrive, only the 40 ms timer writes results, so the
        // keys keep the main thread even when the CPUs are busy.
        search_idle = g_idle_add_full(G_PRIORITY_DEFAULT_IDLE, [](gpointer data) -> gboolean {
            auto *w = static_cast<Window *>(data);
            w->search_idle = 0;
            w->poll_search();
            return G_SOURCE_REMOVE;
        }, this, nullptr);
    }
}

// While a search runs its button stops it.
void Window::show_search_going(bool going) {
    if (!search_go) return;
    const char *text = going ? "Stop" : "Find";
    if (std::string_view(text) == gtk_button_get_label(GTK_BUTTON(search_go))) return;
    gtk_button_set_label(GTK_BUTTON(search_go), text);
    gtk_widget_set_tooltip_text(search_go, going ? "Cancel the running search" : "Search  ·  Enter");
}

void Window::finish_search() {
    if (search_timer) {
        g_source_remove(search_timer);
        search_timer = 0;
    }
    if (search_idle) g_source_remove(std::exchange(search_idle, 0));
    if (!file_search) return;
    const bool stopped = file_search->cancelled() && !file_search->limited();
    std::string summary = plural(search_matches, "match") + " in " + plural(search_files, "file");
    if (file_search->limited()) summary += " · stopped at " + grouped(search_options.max_matches) + " matches";
    else if (stopped) summary += " · cancelled after " + grouped(file_search->searched()) + " of " + grouped(file_search->total()) + " files";
    if (file_search->skipped()) summary += " · " + grouped(file_search->skipped()) + " binary skipped";
    if (file_search->oversized()) summary += " · " + grouped(file_search->oversized()) + " over 64 MiB skipped";
    search_trouble = file_search->trouble();
    if (search_trouble.unread) summary += " · " + grouped(search_trouble.unread) + " could not be read";
    if (search_trouble.partial) summary += " · " + grouped(search_trouble.partial) + " not searched to the end";
    if (search_trouble.unread + search_trouble.partial) summary += " (" + search_trouble.example + ": " + search_trouble.reason + ")";
    if (file_search->leaves_empty()) summary += " · empty matches are not listed";
    search_cut = file_search->limited();
    const long ms = long((g_get_monotonic_time() - search_started) / 1000);
    append_results(summary + "\n", {{0, static_cast<sptr_t>(summary.size()), dim_indicator}});
    result_refs.push_back({});
    if (trace)
        std::fprintf(stderr, "search done files=%zu matches=%zu ms=%ld cancelled=%d searched=%zu\n", search_files,
                     search_matches, ms, int(stopped), file_search->searched());
    message("Find in Files: " + summary + " · " + std::to_string(ms) + " ms  ·  " + keymap.label("next_result") + " next result");
    show_search_going(false);
    if (search_status) gtk_label_set_text(GTK_LABEL(search_status), summary.c_str());
    file_search.reset();
    search_done = !stopped;
    if (search_replace_after && search_done) {
        search_replace_after = false;
        when_read(nullptr, [this] { replace_in_files(); });  // Not over the question of another dialog.
    }
    search_replace_after = false;
}

void Window::cancel_search(bool summary) {
    const bool waited = std::exchange(search_waiting, false);
    if (!file_search) {
        if (waited && summary) {
            gtk_label_set_text(GTK_LABEL(search_status), "");
            message("Search cancelled.");
        }
        return;
    }
    file_search->cancel();
    if (summary) {
        poll_search();  // Writes what finished, then the summary once it is all written.
    } else {
        if (search_timer) {
            g_source_remove(search_timer);
            search_timer = 0;
        }
        if (search_idle) g_source_remove(std::exchange(search_idle, 0));
        show_search_going(false);
        if (trace) std::fprintf(stderr, "search superseded\n");
        // Its workers run at low priority and may take a while to see the
        // cancellation on a busy machine; wait for them off the main thread.
        std::thread([search = std::move(file_search)] {}).detach();
    }
}

void Window::jump_to_result(sptr_t line) {
    if (line < 0 || static_cast<size_t>(line) >= result_refs.size()) return;
    const ResultRef ref = result_refs[line];
    if (ref.file < 0 || static_cast<size_t>(ref.file) >= result_files.size()) return;
    result_cursor = static_cast<size_t>(line);
    const std::string &where = result_files[ref.file];
    const fs::path path = where.starts_with("/") ? fs::path(where) : project_root / where;
    open_path(path);
    if (ref.header) return;
    BufferPtr b = find_buffer(path);
    if (!b) return;
    std::weak_ptr<Buffer> weak = b;
    auto place = [this, weak, ref] {
        auto buf = weak.lock();
        if (!buf) return;
        Group *g = group_showing(buf.get());
        if (!g) return;
        Editor &e = g->view->edit;
        const sptr_t start = e.send(SCI_POSITIONFROMLINE, ref.line);
        if (start < 0) return;
        const sptr_t at = std::min(start + static_cast<sptr_t>(ref.column), e.send(SCI_GETLINEENDPOSITION, ref.line));
        e.send(SCI_SETSEL, at, std::min(at + static_cast<sptr_t>(ref.length), e.send(SCI_GETLENGTH)));
        e.send(SCI_VERTICALCENTRECARET);
        if (g->active >= 0) g->tabs[g->active].placed = true;
    };
    if (b->ready) place();
    else b->when_ready.push_back(place);
}

void Window::step_result(int direction) {
    if (step_build) {
        latex_step_problem(direction);
        return;
    }
    if (result_refs.empty()) {
        message("No Find in Files results.");
        return;
    }
    const size_t n = result_refs.size();
    size_t at = result_cursor;
    for (size_t step = 0; step < n; ++step) {
        at = (at + n + static_cast<size_t>(direction)) % n;
        if (result_refs[at].file >= 0 && !result_refs[at].header && !result_refs[at].context) break;
    }
    if (result_refs[at].file < 0 || result_refs[at].header || result_refs[at].context) return;
    // Keep the results view in step when it is visible.
    if (Group *g = group_showing(results.get())) {
        g->view->edit.send(SCI_GOTOLINE, static_cast<sptr_t>(at));
        g->view->edit.send(SCI_VERTICALCENTRECARET);
    }
    jump_to_result(static_cast<sptr_t>(at));
}

void Window::replace_in_files() {
    if (!search_bar) build_search_bar();
    if (file_search) {
        message("Wait for the search to finish, or stop it.");
        return;
    }
    if (replacing) return message("Wait until the files of the last replacement are open.");
    const std::string replacement = gtk_entry_get_text(GTK_ENTRY(search_replace));
    const bool current = search_done && search_options.replace && search_options.replacement == replacement
        && search_options.pattern == gtk_entry_get_text(GTK_ENTRY(search_entry))
        && search_options.regex == active(search_regex) && search_options.case_sensitive == active(search_case)
        && search_options.whole_word == active(search_word) && search_where == gtk_entry_get_text(GTK_ENTRY(where_entry));
    if (!current) {
        // Show the matches first; the question follows when the search ends.
        start_search(true);
        return;
    }
    size_t total = 0;
    for (const auto &f : search_found) total += f.matches;
    if (search_trouble.partial) {
        // More matches may follow where the search gave up.
        message("Nothing was replaced, because " + plural(search_trouble.partial, "file") + " could not be searched to the end: " +
                search_trouble.example + ", " + search_trouble.reason + ". Try a simpler pattern, or leave it out under Where.");
        return;
    }
    if (!total) {
        message("Nothing to replace.");
        return;
    }
    // What a replacement really writes shows best in one of them.
    auto shown = [](const std::string &text) {
        std::string out;
        size_t letters = 0;
        for (const char *p = text.c_str(), *end = p + text.size(); p < end; ++letters) {
            if (letters == 60) return "“" + out + "…”";
            const gunichar c = g_utf8_get_char_validated(p, end - p);
            const bool valid = c != static_cast<gunichar>(-1) && c != static_cast<gunichar>(-2);
            const char *next = valid ? g_utf8_next_char(p) : p + 1;
            if (!valid) out += "�";
            else if (c < 32) out += c == '\n' ? "⏎" : c == '\t' ? "⇥" : "\xe2\x90" + std::string(1, static_cast<char>(0x80 + c));  // ␀ to ␟
            else out.append(p, next);
            p = next;
        }
        return "“" + out + "”";
    };
    std::string example;
    for (const auto &line : search_found.front().lines) {
        if (line.matches.empty()) continue;
        const SearchMatch &m = line.matches.front();
        example = m.replacement.empty() ? shown(m.text) + " is deleted" : shown(m.text) + " becomes " + shown(m.replacement);
        example += " in " + search_found.front().path + ", line " + std::to_string(line.line + 1) + ".\n\n";
        break;
    }
    if (search_trouble.unread)
        example += plural(search_trouble.unread, "file") + " could not be read and will not change (" + search_trouble.example + ": " +
            search_trouble.reason + ").\n\n";
    if (search_cut) example += "The search stopped at " + grouped(search_options.max_matches) + " matches, so others will stay.\n\n";
    const int answer = ask("Replace " + plural(total, "match") + " in " + plural(search_found.size(), "file") + "?",
                           example + "Each file opens with the changes unsaved, so you can review them and save (File: Save All). "
                           "Matches whose text changed since the search are skipped.",
                           {{"_Cancel", 0}, {"_Replace", 1}}, 0);
    if (answer != 1) return;
    struct Progress {
        size_t files = 0;
        int done = 0, skipped = 0;
    };
    // Reports once the last file lets go of it, loaded or not.
    std::shared_ptr<Progress> progress(new Progress, [this, wanted = search_found.size()](Progress *p) {
        replacing = save_replaced = false;
        if (!closed) {
            std::string text = "Replaced " + plural(p->done, "match") + " in " + plural(p->files, "file");
            if (p->skipped) text += " · " + grouped(p->skipped) + " skipped because the text changed";
            if (p->files < wanted) text += " · " + plural(wanted - p->files, "file") + " could not be opened";
            message(text + (std::exchange(replaced_saves, false) ? ". Saving…" : ". Review and save the changed files."));
            if (trace) std::fprintf(stderr, "replaced %d skipped=%d\n", p->done, p->skipped);
        }
        delete p;
    });
    if (search_found.size() > 100) message("Opening " + plural(search_found.size(), "file") + "…");
    replacing = true;
    // Some files at a time, so that keys and drawing go on meanwhile.
    replace_some = [this, found = std::make_shared<std::vector<SearchFile>>(std::move(search_found)), progress, options = search_options,
                    root = project_root, pane = this->current().index, next = size_t(0)]() mutable {
        OpeningMany many(this);
        for (const gint64 until = g_get_monotonic_time() + 30000; next < found->size() && g_get_monotonic_time() < until; ++next) {
            const std::string &where = (*found)[next].path;
            const BufferPtr b = open_hidden(where.starts_with("/") ? fs::path(where) : root / where, pane < columns ? ensure_group(pane) : this->current());
            auto apply = [this, weak = std::weak_ptr<Buffer>(b), found, i = next, progress, options] {
                const auto buf = weak.lock();
                if (!buf) return;
                ++progress->files;
                apply_replacements(buf, (*found)[i], options, progress->done, progress->skipped);
            };
            if (b->ready) apply();
            else b->when_ready.push_back(apply);
        }
        return next < found->size();
    };
    progress.reset();
    search_found.clear();
    search_done = false;
    replace_soon(0);
}

void Window::replace_soon(guint delay) {
    replace_idle = g_timeout_add_full(G_PRIORITY_DEFAULT_IDLE, delay, [](gpointer data) -> gboolean {
        auto *w = static_cast<Window *>(data);
        w->replace_idle = 0;
        if (w->dialog_open || w->quit_requested) {  // It may be about the files that are open.
            w->replace_soon(100);
        } else if (w->replace_some()) {
            w->replace_soon(0);
        } else {
            w->replace_some = nullptr;  // The last file to let go of what it holds reports.
        }
        return G_SOURCE_REMOVE;
    }, this, nullptr);
}

void Window::apply_replacements(const BufferPtr &b, const SearchFile &file, const SearchOptions &options, int &done, int &skipped) {
    if (b->preview || b->results) {
        skipped += static_cast<int>(file.matches);
        return;
    }
    // In a text that changed since the search the same letters may no longer
    // match, or become something else: a pattern may ask for what is around
    // them. So it is searched again, and only what is found again goes on.
    const bool same = file.buffer ? b->serial == file.serial && b->revision == file.revision : !b->dirty && b->disk.exactly(file.stamp);
    std::set<std::tuple<uint32_t, uint32_t, std::string, std::string>> still;  // Line, column, text and replacement.
    if (!same) {
        std::optional<SearchFile> now;
        try {
            std::string text;
            with_doc(b.get(), [&](Editor &e) { text = e.text(); });
            now = TextSearch::again(options, std::move(text), 2 * G_USEC_PER_SEC);
        } catch (const std::bad_alloc &) {
        }
        if (!now) {
            skipped += static_cast<int>(file.matches);
            return;
        }
        for (const auto &line : now->lines)
            for (const auto &m : line.matches) still.emplace(line.line, m.column, m.text, m.replacement);
        if (trace) std::fprintf(stderr, "searched again %s matches=%zu\n", b->name().c_str(), now->matches);
    }
    int changed = 0;
    with_doc(b.get(), [&](Editor &e) {
        e.send(SCI_BEGINUNDOACTION);
        for (auto line = file.lines.rbegin(); line != file.lines.rend(); ++line) {
            const sptr_t start = e.send(SCI_POSITIONFROMLINE, line->line);
            for (auto m = line->matches.rbegin(); m != line->matches.rend(); ++m) {
                const sptr_t from = start + m->column, to = from + m->length;
                if (start < 0 || to > e.send(SCI_GETLENGTH)) {
                    ++skipped;
                    continue;
                }
                // Recheck: the text must still be what the search showed.
                if (e.range(from, to) != m->text || (!same && !still.count({line->line, m->column, m->text, m->replacement}))) {
                    ++skipped;
                    continue;
                }
                e.send(SCI_SETTARGETRANGE, from, to);
                e.send(SCI_REPLACETARGET, m->replacement.size(), m->replacement.c_str());
                ++changed;
            }
        }
        e.send(SCI_ENDUNDOACTION);
    });
    done += changed;
    if (changed) {
        b->need_base = true;
        set_dirty(b.get(), true);
        schedule_flush();
        update_tabs(b.get());
        if (save_replaced) {  // Save All was chosen before. What is typed from now on is not part of it.
            replaced_saves = true;
            save(b);
        }
    }
}

}  // namespace stc
