#include <algorithm>
#include "app/process.hpp"
#include "app/window.hpp"

#include <cstdio>
#include <set>

namespace stc {

void Window::add_command(const std::string &id, const std::string &title, std::function<void()> run, bool text) {
    // These change whole lines, so in a REPL they could change its output.
    static const std::set<std::string> not_in_repl = {
        "insert_line_after", "insert_line_before", "toggle_comment", "toggle_block_comment", "duplicate",
        "delete_line", "move_line_up", "move_line_down", "join_lines", "indent", "unindent", "trim_whitespace",
        "line_endings_lf", "line_endings_crlf"};
    if (not_in_repl.count(id))
        run = [this, run = std::move(run)] {
            if (Buffer *b = current().shown; !b || !b->repl) run();
        };
    command_index[id] = commands.size();
    commands.push_back({id, title, text, std::move(run)});
}

std::string Window::way_to(const std::string &command) const {
    if (std::string keys = keymap.label(command); !keys.empty()) return keys;
    const auto it = command_index.find(command);
    return it == command_index.end() ? command : commands[it->second].title;
}

bool Window::run_command(const std::string &id) {
    auto it = command_index.find(id);
    if (it == command_index.end()) return false;
    commands[it->second].run();
    return true;
}

void Window::register_commands() {
    // Helpers bound to the focused group at run time.
    auto editor = [this]() -> Editor & { return current().view->edit; };
    auto editable = [this]() {
        Buffer *b = current().shown;
        return b && !b->preview;
    };
    auto lang = [this]() {
        Buffer *b = current().shown;
        return b ? b->lang : Language::Plain;
    };
    auto active = [this]() -> BufferPtr {
        Group &g = current();
        if (g.active < 0 || g.active >= static_cast<int>(g.tabs.size())) return nullptr;
        return g.tabs[g.active].buf;
    };

    // Files.
    add_command("new_file", "File: New File", [this] { new_file(); });
    add_command("open_file", "File: Open…", [this] {
        if (auto path = choose_path(false, nullptr)) open_path(*path);
    });
    add_command("save", "File: Save", [this, active] { if (auto b = active()) save(b); });
    add_command("save_as", "File: Save As…", [this, active] { if (auto b = active()) save(b, true); });
    add_command("save_all", "File: Save All", [this] { save_all(); });
    add_command("revert", "File: Revert to Disk Version", [this, active] { if (auto b = active()) revert(b); });
    add_command("compare_with_disk", "File: Compare With Disk Version", [this, active] {
        if (auto b = active()) compare_with_disk(b);
    });
    add_command("close_tab", "File: Close Tab", [this] {
        Group &g = current();
        if (g.tabs.empty()) request_quit(false);
        else close_tab(g, g.active);
    });
    add_command("close_all", "File: Close All Tabs", [this] {
        for (Group *g : every_group())
            for (int i = static_cast<int>(g->tabs.size()) - 1; i >= 0; --i)
                if (!close_tab(*g, i)) return;  // Cancelled.
    });
    add_command("close_other_tabs", "File: Close Other Tabs", [this] {
        Group &g = current();
        if (g.active < 0) return;
        const Buffer *keep = g.tabs[g.active].buf.get();
        close_tabs(g, 0, [keep](const Buffer &b) { return &b != keep; });
    });
    // A running REPL counts as modified: closing it would end its process.
    auto unmodified = [](const Buffer &b) { return !b.unsaved() && !(b.repl && !b.repl->ended); };
    add_command("close_to_right", "File: Close Tabs to the Right", [this] {
        close_tabs(current(), current().active + 1, [](const Buffer &) { return true; });
    });
    add_command("close_unmodified", "File: Close Unmodified Tabs", [this, unmodified] { close_tabs(current(), 0, unmodified); });
    add_command("close_unmodified_to_right", "File: Close Unmodified Tabs to the Right", [this, unmodified] {
        close_tabs(current(), current().active + 1, unmodified);
    });
    add_command("close_deleted_files", "File: Close Tabs with Deleted Files", [this] {
        auto deleted = [](const Buffer &b) {
            std::error_code ec;
            return !b.path.empty() && b.disk.exists && !fs::exists(b.path, ec) && !ec;
        };
        const auto &tabs = current().tabs;
        if (std::none_of(tabs.begin(), tabs.end(), [&](const Tab &t) { return deleted(*t.buf); })) message("No tab here has a deleted file.");
        else {
            // That is what was asked for, so only changes of your own bring a question.
            for (const Tab &t : tabs)
                if (deleted(*t.buf) && !t.buf->dirty) set_gone(t.buf.get(), false);
            close_tabs(current(), 0, deleted);
        }
    });
    add_command("copy_path", "File: Copy Path", [this, active] {
        auto b = active();
        if (!b || b->path.empty()) return message("This tab has no file.");
        gtk_clipboard_set_text(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD), b->path.c_str(), -1);
        message("Copied " + b->path.string());
    });
    add_command("reopen_closed", "File: Reopen Closed Tab", [this] {
        while (!closed_files.empty()) {
            const auto path = closed_files.front();
            closed_files.pop_front();
            if (std::error_code ec; fs::exists(path, ec)) {
                open_path(path);
                return;
            }
        }
        message("No recently closed files.");
    });
    add_command("open_folder", "File: Open Folder…", [this] {
        for (const auto &folder : choose_folders("Open Folder", "_Open", false)) use_folder(folder);
    });
    add_command("add_folder", "Project: Add Folder to Project…", [this] {
        for (const auto &folder : choose_folders("Add Folder to Project", "_Add", true)) add_folder(folder);
    });
    add_command("open_recent_folder", "File: Open Recent Folder…", [this] {
        palette_items.clear();
        for (const auto &folder : recent_folders) {
            const fs::path f = folder;
            palette_items.push_back({f.filename().string(), display_path(f.parent_path()), [this, f] { use_folder(f); }});
        }
        if (palette_items.empty()) return message("No recent folders.");
        show_items("Open a recent folder");
    });
    add_command("close_folder", "File: Close Folder", [this] { close_folder(); });
    // A window without a session. Save Project As makes a project of it.
    add_command("new_project", "Project: New Project", [this] {
        if (launch({"--new-project"})) message("Opening an empty window for the new project.");
    });
    add_command("open_project", "Project: Open Project…", [this] { choose_project(); });
    add_command("open_recent_project", "Project: Open Recent Project…", [this] { recent_projects(); });
    add_command("save_project", "Project: Save Project", [this] { save_project(true); });
    add_command("save_project_as", "Project: Save Project As…", [this] { save_project_as(); });
    add_command("close_project", "Project: Close Project", [this] {
        if (project_file.empty()) return message("This window does not show a project.");
        project_closing = true;
        request_quit(false);
        if (!quit_requested) project_closing = false;  // Cancelled.
    });
    add_command("quit", "File: Quit", [this] { request_quit(false); });
    add_command("restart", "STC: Restart", [this] { restart(); });
    add_command("about", "STC: About", [this] { show_about(); });

    // Tabs and groups.
    add_command("next_tab", "Tabs: Next", [this] { cycle_tab(1); });
    add_command("previous_tab", "Tabs: Previous", [this] { cycle_tab(-1); });
    add_command("move_tab_left", "Tabs: Move Left", [this] {
        Group &g = current();
        if (g.active <= 0) return;
        std::swap(g.tabs[g.active], g.tabs[g.active - 1]);
        gtk_box_reorder_child(GTK_BOX(g.strip), g.tabs[g.active - 1].box, g.active - 1);
        show(g, g.active - 1);
    });
    add_command("move_tab_right", "Tabs: Move Right", [this] {
        Group &g = current();
        if (g.active < 0 || g.active + 1 >= static_cast<int>(g.tabs.size())) return;
        std::swap(g.tabs[g.active], g.tabs[g.active + 1]);
        gtk_box_reorder_child(GTK_BOX(g.strip), g.tabs[g.active + 1].box, g.active + 1);
        show(g, g.active + 1);
    });
    add_command("show_next_beside", "Tabs: Show Next Tab Side by Side", [this] { show_neighbour_beside(1); });
    add_command("show_previous_beside", "Tabs: Show Previous Tab Side by Side", [this] { show_neighbour_beside(-1); });
    add_command("show_alone", "Tabs: Show Only This Tab", [this] { show_alone(current()); });
    static const char *select_ids[] = {"select_tab_1", "select_tab_2", "select_tab_3", "select_tab_4",
                                       "select_tab_5", "select_tab_6", "select_tab_7", "select_tab_8",
                                       "select_tab_9"};
    for (int i = 0; i < 9; ++i) {
        add_command(select_ids[i], select_ids[i], [this, i] {
            Group &g = current();
            const int n = static_cast<int>(g.tabs.size());
            if (n) show(g, i == 8 ? n - 1 : std::min(i, n - 1));
            settle_beside(g);
        });
    }
    add_command("layout_single", "Layout: Single", [this] { set_layout(Layout::Columns, 1); });
    add_command("layout_columns", "Layout: Columns: 2", [this] { set_layout(Layout::Columns, 2); });
    add_command("layout_columns_3", "Layout: Columns: 3", [this] { set_layout(Layout::Columns, 3); });
    add_command("layout_columns_4", "Layout: Columns: 4", [this] { set_layout(Layout::Columns, 4); });
    add_command("layout_rows", "Layout: Rows: 2", [this] { set_layout(Layout::Rows, 2); });
    add_command("layout_rows_3", "Layout: Rows: 3", [this] { set_layout(Layout::Rows, 3); });
    add_command("layout_grid", "Layout: Grid: 4", [this] { set_layout(Layout::Grid, 4); });
    // Panes as in Sublime's Origami package: each direction has a command to
    // make a pane, go to it, carry or clone the file there, or close it.
    using D = Direction;
    add_command("create_pane_left", "Layout: New Pane Left", [this] { create_pane(current(), D::Left, true); });
    add_command("create_pane_right", "Layout: New Pane Right", [this] { create_pane(current(), D::Right, true); });
    add_command("create_pane_up", "Layout: New Pane Above", [this] { create_pane(current(), D::Up, true); });
    add_command("create_pane_down", "Layout: New Pane Below", [this] { create_pane(current(), D::Down, true); });
    add_command("create_pane_with_file_left", "Layout: Move File to New Pane Left", [this] { create_pane_with_file(D::Left); });
    add_command("create_pane_with_file_right", "Layout: Move File to New Pane Right", [this] { create_pane_with_file(D::Right); });
    add_command("create_pane_with_file_up", "Layout: Move File to New Pane Above", [this] { create_pane_with_file(D::Up); });
    add_command("create_pane_with_file_down", "Layout: Move File to New Pane Below", [this] { create_pane_with_file(D::Down); });
    add_command("travel_to_pane_left", "Layout: Go to Pane Left", [this] { travel_to_pane(D::Left); });
    add_command("travel_to_pane_right", "Layout: Go to Pane Right", [this] { travel_to_pane(D::Right); });
    add_command("travel_to_pane_up", "Layout: Go to Pane Above", [this] { travel_to_pane(D::Up); });
    add_command("travel_to_pane_down", "Layout: Go to Pane Below", [this] { travel_to_pane(D::Down); });
    add_command("carry_file_to_pane_left", "Layout: Move File to Pane Left", [this] { carry_file_to_pane(D::Left, false); });
    add_command("carry_file_to_pane_right", "Layout: Move File to Pane Right", [this] { carry_file_to_pane(D::Right, false); });
    add_command("carry_file_to_pane_up", "Layout: Move File to Pane Above", [this] { carry_file_to_pane(D::Up, false); });
    add_command("carry_file_to_pane_down", "Layout: Move File to Pane Below", [this] { carry_file_to_pane(D::Down, false); });
    add_command("clone_file_to_pane_left", "Layout: Clone File to Pane Left", [this] { carry_file_to_pane(D::Left, true); });
    add_command("clone_file_to_pane_right", "Layout: Clone File to Pane Right", [this] { carry_file_to_pane(D::Right, true); });
    add_command("clone_file_to_pane_up", "Layout: Clone File to Pane Above", [this] { carry_file_to_pane(D::Up, true); });
    add_command("clone_file_to_pane_down", "Layout: Clone File to Pane Below", [this] { carry_file_to_pane(D::Down, true); });
    add_command("destroy_pane_left", "Layout: Remove Pane to the Left", [this] { destroy_pane(D::Left); });
    add_command("destroy_pane_right", "Layout: Remove Pane to the Right", [this] { destroy_pane(D::Right); });
    add_command("destroy_pane_up", "Layout: Remove Pane Above", [this] { destroy_pane(D::Up); });
    add_command("destroy_pane_down", "Layout: Remove Pane Below", [this] { destroy_pane(D::Down); });
    add_command("zoom_pane", "Layout: Zoom Pane", [this] { zoom_pane(0.9); });
    add_command("unzoom_pane", "Layout: Even Out Panes", [this] { even_out_panes(); });
    add_command("close_group", "Layout: Close Pane", [this] { close_group(focus); });
    auto focus_to = [this](int i) {
        if (columns <= i) ensure_groups(i + 1, true);  // New panes start with an empty tab.
        focus_group(i);
    };
    auto move_to = [this](int i) {
        if (focus != i) move_tab(focus, current().active, i);
    };
    add_command("focus_group_1", "Layout: Go to Pane 1", [focus_to] { focus_to(0); });
    add_command("focus_group_2", "Layout: Go to Pane 2", [focus_to] { focus_to(1); });
    add_command("focus_group_3", "Layout: Go to Pane 3", [focus_to] { focus_to(2); });
    add_command("focus_group_4", "Layout: Go to Pane 4", [focus_to] { focus_to(3); });
    add_command("move_to_group_1", "Layout: Move File to Pane 1", [move_to] { move_to(0); });
    add_command("move_to_group_2", "Layout: Move File to Pane 2", [move_to] { move_to(1); });
    add_command("move_to_group_3", "Layout: Move File to Pane 3", [move_to] { move_to(2); });
    add_command("move_to_group_4", "Layout: Move File to Pane 4", [move_to] { move_to(3); });
    add_command("clone_view", "Layout: New View into File (Other Pane)", [this, active] {
        auto b = active();
        if (!b) return;
        ensure_groups(2);
        const int other = focus == 0 ? 1 : 0;
        Group &g = *groups[other];
        for (size_t i = 0; i < g.tabs.size(); ++i)
            if (g.tabs[i].buf == b) return select(g, static_cast<int>(i));
        select(g, add_tab(g, b));
    });

    add_command("jump_back", "Go: Back", [this] { jump(true); });
    add_command("jump_forward", "Go: Forward", [this] { jump(false); });
    add_command("toggle_bookmark", "Bookmarks: Toggle Bookmark", [this] { toggle_bookmark(); });
    add_command("next_bookmark", "Bookmarks: Next Bookmark", [this] { next_bookmark(false); });
    add_command("previous_bookmark", "Bookmarks: Previous Bookmark", [this] { next_bookmark(true); });
    add_command("select_bookmarks", "Bookmarks: Carets at All Bookmarks", [this] { select_bookmarks(); });
    add_command("clear_bookmarks", "Bookmarks: Clear Bookmarks", [this] { clear_bookmarks(); });

    // Editing.
    add_command("undo", "Edit: Undo", [editor] { editor().send(SCI_UNDO); }, true);
    add_command("redo", "Edit: Redo", [editor] { editor().send(SCI_REDO); }, true);
    // Scintilla and text fields handle Ctrl+X, Ctrl+C, Ctrl+V and Ctrl+A
    // themselves; these serve the menu and the palette.
    auto clipboard = [this, editor](const char *signal, unsigned message) {
        GtkWidget *focused = gtk_window_get_focus(GTK_WINDOW(window));
        if (terminal_edit(message == SCI_COPY ? "copy" : message == SCI_PASTE ? "paste" : "")) return;
        if (focused && GTK_IS_ENTRY(focused)) {
            if (g_signal_lookup(signal, G_OBJECT_TYPE(focused))) g_signal_emit_by_name(focused, signal);
            return;
        }
        editor().send(message);
    };
    add_command("cut", "Edit: Cut", [clipboard] { clipboard("cut-clipboard", SCI_CUT); });
    add_command("copy", "Edit: Copy", [clipboard] { clipboard("copy-clipboard", SCI_COPY); });
    add_command("paste", "Edit: Paste", [this, clipboard] {
        if (current().tabs.empty() && !terminal_focused()) new_file();  // As when typing into an empty group.
        clipboard("paste-clipboard", SCI_PASTE);
    });
    add_command("paste_and_indent", "Edit: Paste and Indent", [this] { paste_and_indent(); });
    add_command("paste_from_history", "Edit: Paste from History…", [this] { paste_from_history(); });
    add_command("expand_selection", "Selection: Expand Selection", [this] { expand_selection(); });
    add_command("shrink_selection", "Selection: Shrink Selection", [this] { shrink_selection(); });
    add_command("fold", "View: Fold", [this] { fold_here(true); });
    add_command("unfold", "View: Unfold", [this] { fold_here(false); });
    add_command("fold_all", "View: Fold All", [this] { fold_all(true); });
    add_command("unfold_all", "View: Unfold All", [this] { fold_all(false); });
    add_command("select_all", "Selection: Select All", [this, editor] {
        GtkWidget *focused = gtk_window_get_focus(GTK_WINDOW(window));
        if (terminal_edit("select_all")) return;
        if (focused && GTK_IS_ENTRY(focused)) gtk_editable_select_region(GTK_EDITABLE(focused), 0, -1);
        else editor().send(SCI_SELECTALL);
    });
    add_command("escape", "Edit: Single Selection / Close Panel", [this, editor] {
        if (palette && gtk_widget_get_visible(palette)) return hide_palette(false);
        if (find_bar && gtk_widget_get_visible(find_bar)) return hide_find();
        if (search_bar && gtk_widget_get_visible(search_bar)) return hide_search();
        if (editor().single_selection()) return;
        editor().send(SCI_CANCEL);
        if (Buffer *b = current().shown; b && b->repl && repl_escape()) return;
        // Then the build panel below the editors goes, as Sublime's output
        // panels do; a running build keeps running.
        if (panel_showing(build_box)) show_build_panel(false, false);
        if (panel_showing(notes_box)) show_messages(false);
    });
    add_command("newline", "Edit: Insert Newline", [this, editor, lang, editable] {
        if (Buffer *b = current().shown; b && b->results) {
            // Enter in Find Results opens the result under the caret.
            return jump_to_result(editor().line_of(editor().send(SCI_GETCURRENTPOS)));
        }
        if (Buffer *b = current().shown; b && b->repl) return repl_enter();
        if (!editable()) return;
        const Values &v = settings.get(lang());
        editor().newline(lang(), v.auto_indent, v.auto_match);
    }, true);
    add_command("insert_line_after", "Edit: Insert Line After", [this, editor, lang, editable] {
        if (editable()) editor().open_line(false, lang(), settings.get(lang()).auto_indent);
    }, true);
    add_command("insert_line_before", "Edit: Insert Line Before", [this, editor, lang, editable] {
        if (editable()) editor().open_line(true, lang(), settings.get(lang()).auto_indent);
    }, true);
    add_command("undo_selection", "Selection: Undo Selection", [this] { undo_selection(); }, true);
    add_command("select_next", "Selection: Add Next Occurrence", [this] { pick([this](Editor &e) { e.select_next(false, match_case()); }); find_follows(); }, true);
    add_command("skip_next", "Selection: Skip to Next Occurrence", [this] { pick([this](Editor &e) { e.select_next(true, match_case()); }); find_follows(); }, true);
    add_command("select_all_matches", "Selection: Select All Occurrences",
                [this, editor] {
                    if (!many_places(editor().matches_of_selection(match_case()))) return;
                    pick([this](Editor &e) { e.select_all_matches(match_case()); });
                    find_follows();
                }, true);
    add_command("split_selection", "Selection: Split into Lines", [this, editor] {
        if (many_places(editor().lines_selected())) pick([](Editor &e) { e.split_into_lines(); });
    }, true);
    add_command("add_caret_above", "Selection: Add Caret Above", [this] { pick([](Editor &e) { e.add_caret(-1); }); }, true);
    add_command("add_caret_below", "Selection: Add Caret Below", [this] { pick([](Editor &e) { e.add_caret(1); }); }, true);
    add_command("select_line", "Selection: Expand to Line", [this] { pick([](Editor &e) { e.select_lines(); }); }, true);
    add_command("toggle_comment", "Edit: Toggle Comment", [editor, lang, editable] {
        if (editable()) editor().toggle_comment(lang());
    }, true);
    add_command("toggle_block_comment", "Edit: Toggle Block Comment", [editor, lang, editable] {
        if (editable()) editor().toggle_comment(lang());  // No block syntax: line comments.
    }, true);
    add_command("duplicate", "Edit: Duplicate Line or Selection",
                [editor] { editor().duplicate(); }, true);
    add_command("delete_line", "Edit: Delete Line", [editor, editable] {
        if (editable()) editor().delete_lines();
    }, true);
    add_command("move_line_up", "Edit: Move Line Up", [editor] { editor().send(SCI_MOVESELECTEDLINESUP); }, true);
    add_command("move_line_down", "Edit: Move Line Down",
                [editor] { editor().send(SCI_MOVESELECTEDLINESDOWN); }, true);
    add_command("join_lines", "Edit: Join Lines", [editor, editable] {
        if (editable()) editor().join_lines();
    }, true);
    add_command("indent", "Edit: Indent", [editor, editable] { if (editable()) editor().indent(true); }, true);
    add_command("unindent", "Edit: Unindent", [editor, editable] { if (editable()) editor().indent(false); }, true);
    add_command("upper_case", "Edit: Convert to Upper Case", [editor] { editor().change_case(true); }, true);
    add_command("lower_case", "Edit: Convert to Lower Case", [editor] { editor().change_case(false); }, true);
    add_command("insert_breakpoint", "Python: Insert breakpoint()", [editor, lang, editable] {
        if (editable() && lang() == Language::Python) editor().insert("breakpoint()");
    }, true);
    add_command("trim_whitespace", "Edit: Trim Trailing White Space", [editor, editable] {
        if (editable()) editor().trim_trailing_whitespace();
    });
    add_command("toggle_hard_wrap", "Edit: Toggle Hard Wrap", [this] { toggle_hard_wrap(); });
    add_command("apply_hard_wrap", "Edit: Apply Hard Wrap to Selection", [this] { apply_hard_wrap(); }, true);

    // Find and navigation.
    add_command("find", "Find: Find…", [this] { show_find(false); });
    add_command("replace", "Find: Replace…", [this] { show_find(true); });
    add_command("find_next", "Find: Next", [this] { find_step(true); });
    add_command("find_previous", "Find: Previous", [this] { find_step(false); });
    add_command("find_under", "Find: Find Selected Text", [this] { find_under(); });
    add_command("find_all", "Find: Select All Matches", [this] { find_all(); });
    add_command("find_in_selection", "Find: Only in Selection", [this] { toggle_scope(); });
    add_command("replace_all", "Find: Replace All", [this] { replace_all(); });
    add_command("goto_line", "Go to Line…", [this] { show_palette(PaletteMode::Line); });
    add_command("goto_anything", "Go to File…", [this] { show_palette(PaletteMode::Goto); });
    add_command("goto_symbol", "Go to Symbol…", [this] { show_palette(PaletteMode::Goto, "@"); });
    add_command("goto_project_symbol", "Go to Symbol in Project…", [this] { goto_project_symbol(); });
    add_command("find_in_files", "Find: Find in Files…", [this] { show_search(); });
    add_command("cancel_search", "Find: Cancel Find in Files", [this] {
        if (file_search || search_waiting) cancel_search(true);
        else message("No search is running.");
    });
    add_command("next_result", "Find: Next Result", [this] { step_result(1); });
    add_command("previous_result", "Find: Previous Result", [this] { step_result(-1); });
    add_command("command_palette", "Command Palette", [this] { show_palette(PaletteMode::Commands); });

    // Project.
    add_command("toggle_sidebar", "View: Toggle Side Bar", [this] {
        sidebar_hidden = gtk_widget_get_visible(sidebar);
        show_sidebar(!sidebar_hidden);
        schedule_session();
    });
    add_command("sidebar_left", "View: Side Bar on the Left", [this] {
        sidebar_right = false;
        sidebar_hidden = false;
        place_sidebar();
        show_sidebar(true);
        schedule_session();
    });
    add_command("sidebar_right", "View: Side Bar on the Right", [this] {
        sidebar_right = true;
        sidebar_hidden = false;
        place_sidebar();
        show_sidebar(true);
        schedule_session();
    });
    add_command("sidebar_switch_side", "View: Move Side Bar to the Other Side", [this] {
        run_command(sidebar_right ? "sidebar_left" : "sidebar_right");
    });
    add_command("focus_sidebar", "View: Focus Side Bar", [this] {
        sidebar_hidden = false;
        show_sidebar(true);
        if (project_root.empty()) return message("No folder is open. Project: Add Folder to Project… opens one.");
        gtk_widget_grab_focus(tree);
    });
    add_command("toggle_hidden_files", "View: Toggle Hidden Files", [this] {
        show_hidden_files(!hidden_files);
        message(hidden_files ? "Hidden files are shown in the side bar." : "Hidden files are not shown in the side bar.");
    });
    add_command("toggle_monitor", "View: Toggle CPU, Memory and Disk", [this] {
        show_monitor(!monitor_visible);
        schedule_session();
    });
    add_command("toggle_minimap", "View: Toggle Minimap", [this] {
        Buffer *b = current().shown;
        if (!b) return;
        b->minimap = !b->minimap;
        show_minimaps();
        schedule_session();
    });
    add_command("select_theme", "UI: Select Theme", [this] { choose_theme(); });
    add_command("edit_theme", "UI: Edit Theme", [this] { edit_theme(); });
    add_command("toggle_theme", "UI: Switch between Dark and Light Theme", [this] {
        set_theme(theme::counterpart(settings.theme, theme::now.light()).name);
    });
    add_command("show_terminal", "View: Show Terminal", [this] { show_terminal(); });
    add_command("new_terminal", "View: New Terminal", [this] { new_terminal(terminal_folder()); });
    add_command("open_terminal_here", "File: Open Terminal Here", [this] {
        // In the folder of the file. One without a file has no folder of its own.
        const Buffer *b = active_buffer();
        open_terminal(b && !b->path.empty() ? b->path.parent_path() : terminal_folder());
    });
    add_command("toggle_terminal_tabs", "Terminal: Stack Tabs Vertically", [this] {
        change_setting("terminal", "vertical_tabs", settings.terminal_vertical ? "false" : "true");
    });
    add_command("name_terminal", "Terminal: Change Name…", [this] {
        if (Terminal *t = terminal_shown()) name_terminal(t);
        else message("No terminal is shown.");
    });
    add_command("close_terminals", "Terminal: Close All Tabs", [this] { close_terminals(); });
    add_command("forget_terminal_commands", "Terminal: Forget Remembered Commands", [this] { forget_commands(); });
    add_command("show_messages", "View: Show Messages", [this] { show_messages(!panel_showing(notes_box)); });
    add_command("open_menu", "View: Open Menu", [this] { popup_gear(); });
    add_command("reveal_in_sidebar", "File: Reveal in Side Bar", [this, active] {
        if (auto b = active(); b && !b->path.empty()) reveal(b->path);
    });
    add_command("refresh_folders", "Project: Refresh Folders", [this] {
        if (!index) return message("No folder is open.");
        index->rescan();
        refresh_dir("");
        for (auto &f : more_folders) f->index->rescan();
        for (const auto &[dir, monitor] : monitors) refresh_dir(dir);
        message("Rescanning " + project_root.filename().string() + "…");
    });

    // View.
    add_command("toggle_wrap", "View: Toggle Word Wrap", [this] {
        Group &g = current();
        Buffer *b = g.shown;
        if (!b) return;
        if (b->reduced) return message("Wrap is off for large files.");
        b->wrap = !b->wrap;
        for (Group *other : every_group())
            if (other->shown == b) other->view->edit.send(SCI_SETWRAPMODE, b->wrap ? SC_WRAP_WORD : SC_WRAP_NONE);
        message(b->wrap ? "Word wrap on" : "Word wrap off");
        schedule_session();
    });
    auto set_zoom = [this](int level) {
        zoom = std::clamp(level, -10, 20);
        for (Group *g : every_group())
            for (auto &v : g->views) {
                v->edit.send(SCI_SETZOOM, zoom);
                if (v->edit.removal_shape) v->edit.shape_removals();
            }
        style_terminals();
        for (auto *view : {build_view.get(), notes_view.get()})
            if (view) view->send(SCI_SETZOOM, zoom);
    };
    add_command("zoom_in", "View: Zoom In", [this, set_zoom] { set_zoom(zoom + 1); });
    add_command("zoom_out", "View: Zoom Out", [this, set_zoom] { set_zoom(zoom - 1); });
    add_command("zoom_reset", "View: Reset Zoom", [set_zoom] { set_zoom(0); });

    // Indentation and line endings for the active document.
    auto set_indent = [this, editor](bool spaces, int width) {
        Buffer *b = current().shown;
        if (!b) return;
        Editor &e = editor();
        e.send(SCI_SETUSETABS, !spaces);
        if (width) e.send(SCI_SETTABWIDTH, width);
        b->indent = {spaces ? 0 : 1, static_cast<int>(e.send(SCI_GETTABWIDTH))};
        refresh();
    };
    add_command("indent_spaces", "Indentation: Indent Using Spaces", [set_indent] { set_indent(true, 0); });
    add_command("indent_tabs", "Indentation: Indent Using Tabs", [set_indent] { set_indent(false, 0); });
    add_command("tab_width_2", "Indentation: Tab Width 2", [this, set_indent, editor] {
        set_indent(!editor().send(SCI_GETUSETABS), 2);
    });
    add_command("tab_width_4", "Indentation: Tab Width 4", [this, set_indent, editor] {
        set_indent(!editor().send(SCI_GETUSETABS), 4);
    });
    add_command("tab_width_8", "Indentation: Tab Width 8", [this, set_indent, editor] {
        set_indent(!editor().send(SCI_GETUSETABS), 8);
    });
    auto set_eol = [this, editor, editable](int eol) {
        Buffer *b = current().shown;
        if (!b || !editable()) return;
        Editor &e = editor();
        const size_t before = b->revision;
        e.send(SCI_BEGINUNDOACTION);
        e.send(SCI_CONVERTEOLS, eol);
        // Undo tells of this step too. A text without line ends has none, and stays as it was saved.
        if (b->revision != before && b->eol != eol) e.send(SCI_ADDUNDOACTION, LineEndStep{b->eol, eol}.token());
        e.send(SCI_ENDUNDOACTION);
        set_line_ends(b, e, eol);
        refresh();
    };
    // Like Sublime's Save with Encoding: writes the file at once.
    auto save_with = [this, active](const char *charset, bool bom) {
        auto b = active();
        if (!b || !b->ready || b->preview || b->repl || b->results) return;
        save(b, false, Buffer::Format{charset, bom});
        refresh();
    };
    add_command("encoding_utf_8", "Save with Encoding: UTF-8", [save_with] { save_with("", false); });
    add_command("encoding_utf_8_bom", "Save with Encoding: UTF-8 with BOM", [save_with] { save_with("", true); });
    add_command("encoding_utf_16_le", "Save with Encoding: UTF-16 LE", [save_with] { save_with("UTF-16LE", true); });
    add_command("encoding_utf_16_be", "Save with Encoding: UTF-16 BE", [save_with] { save_with("UTF-16BE", true); });
    add_command("encoding_windows_1252", "Save with Encoding: Windows-1252", [save_with] { save_with("Windows-1252", false); });
    add_command("encoding_iso_8859_1", "Save with Encoding: ISO-8859-1", [save_with] { save_with("ISO-8859-1", false); });
    add_command("encoding_iso_8859_15", "Save with Encoding: ISO-8859-15", [save_with] { save_with("ISO-8859-15", false); });
    add_command("line_endings_lf", "Line Endings: Unix (LF)", [set_eol] { set_eol(SC_EOL_LF); });
    add_command("line_endings_crlf", "Line Endings: Windows (CRLF)", [set_eol] { set_eol(SC_EOL_CRLF); });

    auto set_syntax = [this](Language lang) {
        if (Buffer *b = current().shown) set_language(b, lang);
    };
    for (Language lang : {Language::Python, Language::LaTeX, Language::BibTeX, Language::Ini, Language::Markdown, Language::Rst, Language::Csv,
                          Language::Json, Language::Yaml, Language::JavaScript, Language::TypeScript, Language::Html, Language::Css, Language::Plain}) {
        std::string name = language_name(lang), id = "syntax_";
        for (char c : name) id += c == ' ' ? '_' : static_cast<char>(g_ascii_tolower(c));
        add_command(id, "Syntax: " + name, [set_syntax, lang] { set_syntax(lang); });
    }

    // Python.
    add_command("python_run", "Python: Run File", [this] { python_run(false); });
    add_command("python_repl", "Python: New Prompt", [this] { python_run(true); });
    add_command("python_interrupt", "Python: Interrupt (Ctrl+C)", [this] { python_interrupt(); });
    add_command("python_kill", "Python: End Process", [this] { python_kill(); });
    add_command("repl_clear", "Python: Clear Output", [this] { repl_clear(); });
    add_command("traceback_location", "Python: Go to Traceback Location", [this] { repl_traceback(); });
    auto latex_shown = [this] {
        Buffer *b = current().shown;
        return b && (b->lang == Language::LaTeX || b->lang == Language::BibTeX);
    };
    add_command("complete", "Complete", [this, latex_shown] {
        if (current().shown && current().shown->lang == Language::LaTeX) latex_complete(true);
        else complete(true);
    }, true);
    add_command("show_signature", "Python: Show Arguments of the Call", [this] { ask_signature(true); });
    add_command("run_cell", "Python: Run Selection or Cell", [this] { run_cell(false); });
    add_command("run_cell_advance", "Python: Run Cell and Go to Next", [this] { run_cell(true); });
    add_command("show_hover", "Show Type and Documentation, or Preview", [this] {
        const sptr_t at = current().view->edit.send(SCI_GETCURRENTPOS);
        const Buffer *b = current().shown;
        if (b && b->lang == Language::Python) show_hover(current(), at, false);
        else if (show_preview(current(), at, false)) return;
        else if (general(b)) show_hover(current(), at, false);
        else message("There is no name, formula or figure at the caret to show.");
    });
    add_command("goto_definition", "Go to Definition", [this, latex_shown] {
        if (latex_shown()) latex_goto_definition();
        else goto_definition();
    });
    add_command("find_references", "Find References", [this] { find_references(); });
    add_command("show_problems", "Show Problems in File", [this] { show_diagnostic_list(); });
    add_command("next_problem", "Next Problem in File", [this] { next_diagnostic(1); });
    add_command("previous_problem", "Previous Problem in File", [this] { next_diagnostic(-1); });
    add_command("quick_fix", "Quick Fix or Spelling Suggestions", [this, latex_shown] {
        const Buffer *b = current().shown;
        const Editor &e = current().view->edit;
        const bool problem = b && (b->lang == Language::Python || general(b)) && std::any_of(b->diagnostics.begin(), b->diagnostics.end(), [at = e.send(SCI_GETCURRENTPOS)](const auto &d) {
            return d.server < 2 && d.start <= at && at <= std::max(d.end, d.start + 1);
        });
        if (!problem && b && (b->lang != Language::Python || misspelled_at(e, e.send(SCI_GETCURRENTPOS)))) spell_suggest();
        else quick_fix();
    });
    add_command("organize_imports", "Python: Organize Imports", [this] { organize_imports(); });
    add_command("format_file", "Format File", [this, active] {
        LspClient *s = nullptr;
        if (!python_buffer(&s, false, "documentFormattingProvider")) return;
        BufferPtr b = active();
        if (!b) return;
        format_python(b, [this, b, name = s->name()](bool formatted, bool late) {
            const std::string problem = std::exchange(b->save_note, {});
            message(formatted ? "Formatted." : late ? name + " did not answer in time."
                    : !problem.empty() ? b->name() + " was " + problem : "Already formatted.");
        });
    });
    add_command("select_interpreter", "Python: Select Interpreter", [this] { choose_interpreter(); });
    add_command("choose_type_checker", "Python: Choose Type Checker", [this] { choose_checker(); });
    add_command("install_python_tools", "Python: Install ty and Ruff…", [this] { install_python_tools(); });
    add_command("restart_language_servers", "Restart Language Servers", [this] {
        Buffer *b = current().shown;
        if (b && b->workspace) {
            restart_python_servers(*b->workspace);
            message("Restarted the language servers.");
        } else if (!workspaces.empty()) {
            for (auto &w : workspaces) restart_python_servers(*w);
            message("Restarted the language servers.");
        } else {
            message("No language servers are running.");
        }
    });
    add_command("language_server_log", "Show Language Server Log", [this] { show_python_log(); });
    add_command("copilot", "Copilot…", [this] { copilot_menu(); });
    add_command("copilot_suggest", "Copilot: Suggest Now", [this] { copilot_suggest(); }, true);
    add_command("set_up_servers", "Set Up Language Servers…", [this] { set_up_servers(); });

    // Tables.
    add_command("csv_separator", "CSV: Choose Separator…", [this] { csv_choose(); });
    add_command("csv_selected_separator", "CSV: Use Selected Text as Separator", [this] { csv_use_selected(); });
    add_command("csv_align", "CSV: Align Columns", [this] { csv_rewrite(true); });
    add_command("csv_shrink", "CSV: Shrink Columns", [this] { csv_rewrite(false); });
    add_command("csv_check", "CSV: Find Errors", [this] { csv_check(); });
    add_command("csv_query", "CSV: Query with SQL…", [this] { csv_query(); });

    // LaTeX.
    add_command("build", "LaTeX: Build", [this] { latex_build(); });
    add_command("cancel_build", "LaTeX: Cancel Build", [this] { latex_cancel(); });
    add_command("toggle_build_output", "LaTeX: Show or Hide Build Output", [this] { toggle_build_panel(); });
    add_command("next_build_problem", "LaTeX: Next Build Problem", [this] { latex_step_problem(1); });
    add_command("previous_build_problem", "LaTeX: Previous Build Problem", [this] { latex_step_problem(-1); });
    add_command("forward_search", "LaTeX: Show in PDF (SyncTeX)", [this] { latex_forward_search(false); });
    add_command("view_pdf", "LaTeX: Open PDF", [this] {
        latex_with_root(current().shown, true, [this](LatexRoot &r) {
            const fs::path pdf = r.output(".pdf");
            if (std::error_code ec; !fs::exists(pdf, ec))
                return message("No PDF yet. " + way_to("build") + " builds " + r.main.filename().string() + ".");
            GError *error = nullptr;
            const std::string uri = file_uri(pdf.string());
            if (!g_app_info_launch_default_for_uri(uri.c_str(), nullptr, &error)) {
                message(std::string("Could not open the PDF: ") + error->message);
                g_clear_error(&error);
            }
        });
    });
    add_command("add_citation", "LaTeX: Add Citation from DOI, arXiv or ADS…", [this] { add_citation(); });
    add_command("inverse_search_setup", "LaTeX: Set Up Inverse Search (PDF to Source)", [this] { latex_inverse_setup(); });
    add_command("set_main_document", "LaTeX: Set Main Document", [this] { latex_choose_root(); });
    add_command("choose_engine", "LaTeX: Choose Engine", [this] { latex_choose_engine(); });
    add_command("trust_latex_project", "LaTeX: Trust Project Build Configuration", [this] { latex_trust(); });
    add_command("open_build_log", "LaTeX: Open TeX Log", [this] {
        latex_with_root(current().shown, true, [this](LatexRoot &r) {
            if (std::error_code ec; fs::exists(r.output(".log"), ec)) open_path(r.output(".log"));
            else message("No log yet.");
        });
    });

    // Spelling.
    add_command("spelling_toggle", "Spelling: Toggle Spell Check", [this] { toggle_spelling(); });
    add_command("next_misspelled", "Spelling: Next Misspelled Word", [this] { next_misspelled(1); });
    add_command("previous_misspelled", "Spelling: Previous Misspelled Word", [this] { next_misspelled(-1); });
    add_command("spelling_suggestions", "Spelling: Suggestions", [this] { spell_suggest(); });
    add_command("spelling_dictionaries", "Spelling: Choose Dictionaries…", [this] { choose_dictionaries(); });
    add_command("add_dictionary", "Spelling: Add Dictionary…", [this] { add_dictionary(); });

    // Changes.
    add_command("toggle_inline_diff", "Changes: Show or Hide the Old Text", [this] { toggle_inline_diff(); });
    add_command("revert_hunk", "Changes: Revert Change", [this] { revert_hunk(); });
    add_command("local_history", "File: Local History…", [this] { show_local_history(); });
    add_command("forget_local_history", "File: Delete Local History of This File", [this] { forget_local_history(); });

    // Git.
    add_command("blame_line", "Git: Who Changed This Line", [this] { blame_line(); });
    add_command("open_git_program", "Git: Open Repository in Program", [this] { open_git_program(); });

    // Preferences.
    add_command("open_settings", "Preferences: Settings", [this] { open_settings(""); });
    add_command("open_keymap", "Preferences: Key Bindings", [this] { open_settings("keys"); });
}

std::vector<fs::path> Window::choose_folders(const char *title, const char *accept, bool several) {
    if (trace) std::fprintf(stderr, "dialog folder %s\n", title);
    dialog_open = true;
    auto *picker = gtk_file_chooser_dialog_new(title, GTK_WINDOW(window), GTK_FILE_CHOOSER_ACTION_SELECT_FOLDER,
                                               "_Cancel", GTK_RESPONSE_CANCEL, accept, GTK_RESPONSE_ACCEPT, nullptr);
    gtk_file_chooser_set_select_multiple(GTK_FILE_CHOOSER(picker), several);
    // Beside the project, else where the file is. Without a folder GTK starts
    // with its list of recent files.
    Buffer *b = active_buffer();
    const fs::path from = !project_root.empty() ? project_root.parent_path()
                          : b && !b->path.empty() ? b->path.parent_path() : fs::path(g_get_home_dir());
    gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(picker), from.c_str());
    std::vector<fs::path> chosen;
    if (run_picker(picker) == GTK_RESPONSE_ACCEPT) {
        GSList *names = gtk_file_chooser_get_filenames(GTK_FILE_CHOOSER(picker));
        for (GSList *n = names; n; n = n->next) chosen.emplace_back(static_cast<const char *>(n->data));
        g_slist_free_full(names, g_free);
    }
    gtk_widget_destroy(picker);
    dialog_open = false;
    gtk_widget_grab_focus(current().view->edit.widget);
    return chosen;
}

}  // namespace stc
