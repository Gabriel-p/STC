#include <algorithm>
#include "app/process.hpp"
#include "app/window.hpp"
#include "io/encoding.hpp"

#include <cstdio>
#include <fstream>
#include <iterator>
#include <set>
#include <sstream>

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
    // Opens settings.ini, made with every default written out, at a section.
    auto open_settings = [this](const char *section) {
        const auto path = config_dir / "settings.ini";
        std::error_code ec;
        std::string note;
        if (!fs::exists(path, ec)) {
            fs::create_directories(config_dir, ec);
            std::ofstream(path) << Settings::template_text();
        } else if (!find_buffer(path)) {
            // The file keeps what it had when it was made: add the settings
            // of later versions, with their defaults and explanations.
            std::ifstream in(path, std::ios::binary);
            const std::string text((std::istreambuf_iterator<char>(in)), {});
            int added = 0;
            const std::string full = Settings::with_new_keys(text, added);
            if (added && !in.bad()) {
                SaveJob job;
                job.target = path;
                job.bytes = full;
                job.expected = Stamp::of(path);
                job.break_links = true;
                job.run();
                if (job.status == SaveJob::Ok) {
                    note = "Added " + std::to_string(added) + (added == 1 ? " setting" : " settings") +
                           " that this file did not have yet, with the default values.";
                    if (trace) std::fprintf(stderr, "settings added %d\n", added);
                }
            }
        }
        sptr_t at = 0;
        if (section) {
            const BufferPtr open = find_buffer(path);
            auto look = [&](const std::string &text) {
                std::istringstream lines(text);
                std::string line;
                for (sptr_t n = 1; std::getline(lines, line); ++n)
                    if (line.starts_with(section)) return at = n;
                return at = 0;
            };
            std::string text;
            if (open && open->ready) {
                with_doc(open.get(), [&](Editor &e) { text = e.text(); });
            } else {
                std::ifstream in(path, std::ios::binary);
                text.assign(std::istreambuf_iterator<char>(in), {});
            }
            if (!look(text)) {
                // Files from before 0.6.6 have no [keys]: add it, for the user to save.
                const std::string add = (text.empty() || text.back() == '\n' ? "\n" : "\n\n") + std::string(Keymap::template_text());
                if (open && open->ready) {
                    with_doc(open.get(), [&](Editor &e) { e.send(SCI_APPENDTEXT, add.size(), add); });
                } else {
                    std::ofstream(path, std::ios::app | std::ios::binary) << add;
                }
                look(text + add);
            }
        }
        open_path(path, at);
        if (!note.empty()) {
            const BufferPtr b = find_buffer(path);
            if (b && !b->ready) b->when_ready.push_back([this, note] { message(note); });
            else message(note);
        }
    };

    // Files.
    add_command("new_file", "File: New File", [this] { new_file(); });
    add_command("new_python_file", "File: New Python File", [this] {
        new_file();
        run_command("syntax_python");
    });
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
        for (auto &g : groups)
            for (int i = static_cast<int>(g->tabs.size()) - 1; i >= 0; --i) {
                const size_t before = g->tabs.size();
                close_tab(*g, i);
                if (g->tabs.size() == before) return;  // Cancelled.
            }
    });
    add_command("close_other_tabs", "File: Close Other Tabs", [this] {
        Group &g = current();
        if (g.active < 0) return;
        BufferPtr keep = g.tabs[g.active].buf;
        for (int i = static_cast<int>(g.tabs.size()) - 1; i >= 0; --i) {
            if (g.tabs[i].buf == keep) continue;
            const size_t before = g.tabs.size();
            close_tab(g, i);
            if (g.tabs.size() == before) return;  // Cancelled.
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
            if (fs::exists(path)) {
                open_path(path);
                return;
            }
        }
        message("No recently closed files.");
    });
    add_command("open_folder", "File: Open Folder…", [this] {
        for (const auto &folder : choose_folders("Open Folder", "_Open", false)) open_folder(folder);
    });
    add_command("add_folder", "Project: Add Folder to Project…", [this] {
        for (const auto &folder : choose_folders("Add Folder to Project", "_Add", true)) add_folder(folder);
    });
    add_command("open_recent_folder", "File: Open Recent Folder…", [this] {
        palette_items.clear();
        for (const auto &folder : recent_folders) {
            const fs::path f = folder;
            palette_items.push_back({f.filename().string(), display_path(f.parent_path()), [this, f] { open_folder(f); }});
        }
        if (palette_items.empty()) return message("No recent folders.");
        show_palette(PaletteMode::Items);
        gtk_entry_set_placeholder_text(GTK_ENTRY(palette_entry), "Open a recent folder");
    });
    add_command("close_folder", "File: Close Folder", [this] { close_folder(); });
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
    static const char *select_ids[] = {"select_tab_1", "select_tab_2", "select_tab_3", "select_tab_4",
                                       "select_tab_5", "select_tab_6", "select_tab_7", "select_tab_8",
                                       "select_tab_9"};
    for (int i = 0; i < 9; ++i) {
        add_command(select_ids[i], select_ids[i], [this, i] {
            Group &g = current();
            const int n = static_cast<int>(g.tabs.size());
            if (n) show(g, i == 8 ? n - 1 : std::min(i, n - 1));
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
        if (columns <= i) ensure_groups(i + 1, true);  // New groups start with an empty tab.
        focus_group(i);
    };
    auto move_to = [this](int i) {
        if (focus != i) move_tab(focus, current().active, i);
    };
    add_command("focus_group_1", "Layout: Focus Group 1", [focus_to] { focus_to(0); });
    add_command("focus_group_2", "Layout: Focus Group 2", [focus_to] { focus_to(1); });
    add_command("focus_group_3", "Layout: Focus Group 3", [focus_to] { focus_to(2); });
    add_command("focus_group_4", "Layout: Focus Group 4", [focus_to] { focus_to(3); });
    add_command("move_to_group_1", "Layout: Move Tab to Group 1", [move_to] { move_to(0); });
    add_command("move_to_group_2", "Layout: Move Tab to Group 2", [move_to] { move_to(1); });
    add_command("move_to_group_3", "Layout: Move Tab to Group 3", [move_to] { move_to(2); });
    add_command("move_to_group_4", "Layout: Move Tab to Group 4", [move_to] { move_to(3); });
    add_command("clone_view", "Layout: New View into File (Other Group)", [this, active] {
        auto b = active();
        if (!b) return;
        ensure_groups(2);
        const int other = focus == 0 ? 1 : 0;
        Group &g = *groups[other];
        for (size_t i = 0; i < g.tabs.size(); ++i)
            if (g.tabs[i].buf == b) return select(g, static_cast<int>(i));
        select(g, add_tab(g, b));
    });

    // Editing.
    add_command("undo", "Edit: Undo", [editor] { editor().send(SCI_UNDO); }, true);
    add_command("redo", "Edit: Redo", [editor] { editor().send(SCI_REDO); }, true);
    // Scintilla and text fields handle Ctrl+X, Ctrl+C, Ctrl+V and Ctrl+A
    // themselves; these serve the menu and the palette.
    auto clipboard = [this, editor](const char *signal, unsigned message) {
        GtkWidget *focused = gtk_window_get_focus(GTK_WINDOW(window));
        if (focused && GTK_IS_ENTRY(focused)) {
            if (g_signal_lookup(signal, G_OBJECT_TYPE(focused))) g_signal_emit_by_name(focused, signal);
            return;
        }
        editor().send(message);
    };
    add_command("cut", "Edit: Cut", [clipboard] { clipboard("cut-clipboard", SCI_CUT); });
    add_command("copy", "Edit: Copy", [clipboard] { clipboard("copy-clipboard", SCI_COPY); });
    add_command("paste", "Edit: Paste", [this, clipboard] {
        if (current().tabs.empty()) new_file();  // As when typing into an empty group.
        clipboard("paste-clipboard", SCI_PASTE);
    });
    add_command("select_all", "Selection: Select All", [this, editor] {
        GtkWidget *focused = gtk_window_get_focus(GTK_WINDOW(window));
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
    add_command("select_next", "Selection: Add Next Occurrence", [editor] { editor().select_next(false); }, true);
    add_command("skip_next", "Selection: Skip to Next Occurrence", [editor] { editor().select_next(true); }, true);
    add_command("select_all_matches", "Selection: Select All Occurrences",
                [editor] { editor().select_all_matches(); }, true);
    add_command("split_selection", "Selection: Split into Lines", [editor] { editor().split_into_lines(); }, true);
    add_command("add_caret_above", "Selection: Add Caret Above", [editor] { editor().add_caret(-1); }, true);
    add_command("add_caret_below", "Selection: Add Caret Below", [editor] { editor().add_caret(1); }, true);
    add_command("select_line", "Selection: Expand to Line", [editor] { editor().select_lines(); }, true);
    add_command("toggle_comment", "Edit: Toggle Comment", [editor, lang, editable] {
        if (editable()) editor().toggle_comment(lang());
    }, true);
    add_command("toggle_block_comment", "Edit: Toggle Block Comment", [editor, lang, editable] {
        if (editable()) editor().toggle_comment(lang());  // No block syntax: line comments.
    }, true);
    add_command("duplicate", "Edit: Duplicate Line or Selection",
                [editor] { editor().send(SCI_SELECTIONDUPLICATE); }, true);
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

    // Find and navigation.
    add_command("find", "Find: Find…", [this] { show_find(false); });
    add_command("replace", "Find: Replace…", [this] { show_find(true); });
    add_command("find_next", "Find: Next", [this] { find_step(true); });
    add_command("find_previous", "Find: Previous", [this] { find_step(false); });
    add_command("find_under", "Find: Find Selected Text", [this] { find_under(); });
    add_command("find_all", "Find: Select All Matches", [this] { find_all(); });
    add_command("replace_all", "Find: Replace All", [this] { replace_all(); });
    add_command("goto_line", "Go to Line…", [this] { show_palette(PaletteMode::Line); });
    add_command("goto_anything", "Go to File…", [this] { show_palette(PaletteMode::Goto); });
    add_command("goto_symbol", "Go to Symbol…", [this] { show_palette(PaletteMode::Goto, "@"); });
    add_command("find_in_files", "Find: Find in Files…", [this] { show_search(); });
    add_command("cancel_search", "Find: Cancel Find in Files", [this] {
        if (file_search) cancel_search("cancelled");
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
    add_command("toggle_monitor", "View: Toggle CPU and Memory", [this] {
        show_monitor(!monitor_visible);
        schedule_session();
    });
    add_command("toggle_minimap", "View: Toggle Minimap", [this] {
        show_minimaps(!minimap_visible);
        schedule_session();
    });
    add_command("toggle_menu", "View: Toggle Menu", [this] {
        show_menu(!menu_visible);
        schedule_session();
    });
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
        for (auto &other : groups)
            if (other->shown == b) other->view->edit.send(SCI_SETWRAPMODE, b->wrap ? SC_WRAP_WORD : SC_WRAP_NONE);
        message(b->wrap ? "Word wrap on" : "Word wrap off");
        schedule_session();
    });
    auto set_zoom = [this](int level) {
        zoom = std::clamp(level, -10, 20);
        for (auto &g : groups)
            for (auto &v : g->views) {
                v->edit.send(SCI_SETZOOM, zoom);
                if (v->edit.removal_shape) v->edit.shape_removals();
            }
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
        editor().send(SCI_CONVERTEOLS, eol);
        editor().send(SCI_SETEOLMODE, eol);
        b->eol = eol;
        refresh();
    };
    // Like Sublime's Save with Encoding: writes the file at once.
    auto save_with = [this, active](const char *charset, bool bom) {
        auto b = active();
        if (!b || !b->ready || b->preview || b->repl || b->results) return;
        b->charset = charset;
        b->bom = bom;
        if (b->dirty) b->need_base = true;  // Its journal names the encoding.
        save(b);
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
        Buffer *b = current().shown;
        if (!b) return;
        if (b->reduced) {
            message("Highlighting is off for large files.");
            return;
        }
        python_untrack(b);
        b->lang = lang;
        b->setup_done = false;
        with_doc(b, [&](Editor &e) { setup(e, b); });
        for (auto &g : groups)
            if (g->shown == b) apply_look(*g, false);
        python_track(b);
        refresh();
    };
    for (Language lang : {Language::Python, Language::LaTeX, Language::BibTeX, Language::Ini, Language::Markdown, Language::Plain}) {
        std::string name = language_name(lang), id = "syntax_";
        for (char c : name) id += c == ' ' ? '_' : static_cast<char>(g_ascii_tolower(c));
        add_command(id, "Syntax: " + name, [set_syntax, lang] { set_syntax(lang); });
    }

    // Python.
    add_command("python_run", "Python: Run File", [this] { python_run(false); });
    add_command("python_repl", "Python: New REPL", [this] { python_run(true); });
    add_command("python_interrupt", "Python: Interrupt REPL", [this] { python_interrupt(); });
    add_command("python_kill", "Python: Kill REPL", [this] { python_kill(); });
    add_command("repl_clear", "Python: Clear REPL Output", [this] { repl_clear(); });
    add_command("traceback_location", "Python: Go to Traceback Location", [this] { repl_traceback(); });
    auto latex_shown = [this] {
        Buffer *b = current().shown;
        return b && (b->lang == Language::LaTeX || b->lang == Language::BibTeX);
    };
    add_command("complete", "Complete", [this, latex_shown] {
        if (latex_shown()) latex_complete(true);
        else complete(true);
    }, true);
    add_command("show_hover", "Python: Show Type and Documentation", [this] {
        show_hover(current(), current().view->edit.send(SCI_GETCURRENTPOS), false);
    });
    add_command("goto_definition", "Go to Definition", [this, latex_shown] {
        if (latex_shown()) latex_goto_definition();
        else goto_definition();
    });
    add_command("find_references", "Python: Find References", [this] { find_references(); });
    add_command("show_problems", "Show Problems in File", [this] { show_diagnostic_list(); });
    add_command("next_problem", "Next Problem in File", [this] { next_diagnostic(1); });
    add_command("previous_problem", "Previous Problem in File", [this] { next_diagnostic(-1); });
    add_command("quick_fix", "Quick Fix or Spelling Suggestions", [this, latex_shown] {
        if (latex_shown()) spell_suggest();
        else quick_fix();
    });
    add_command("organize_imports", "Python: Organize Imports", [this] { organize_imports(); });
    add_command("format_file", "Python: Format File", [this, active] {
        LspClient *s = nullptr;
        if (!python_buffer(&s, false)) return;
        BufferPtr b = active();
        if (!b) return;
        format_python(b, [this, b](bool formatted, bool late) {
            const std::string problem = std::exchange(b->save_note, {});
            message(formatted ? "Formatted." : late ? "Ruff did not answer in time."
                    : !problem.empty() ? b->name() + " was " + problem : "Already formatted.");
        });
    });
    add_command("select_interpreter", "Python: Select Interpreter", [this] { choose_interpreter(); });
    add_command("choose_type_checker", "Python: Choose Type Checker", [this] { choose_checker(); });
    add_command("install_python_tools", "Python: Install ty and Ruff…", [this] { install_python_tools(); });
    add_command("restart_language_servers", "Python: Restart Language Servers", [this] {
        Buffer *b = current().shown;
        if (b && b->workspace) {
            restart_python_servers(*b->workspace);
            message("Restarted the Python language servers.");
        } else if (!workspaces.empty()) {
            for (auto &w : workspaces) restart_python_servers(*w);
            message("Restarted the Python language servers.");
        } else {
            message("No Python language servers are running.");
        }
    });
    add_command("language_server_log", "Python: Show Language Server Log", [this] { show_python_log(); });

    // LaTeX.
    add_command("build", "LaTeX: Build", [this] { latex_build(); });
    add_command("cancel_build", "LaTeX: Cancel Build", [this] { latex_cancel(); });
    add_command("toggle_build_output", "View: Toggle Build Output", [this] { toggle_build_panel(); });
    add_command("next_build_problem", "LaTeX: Next Build Problem", [this] { latex_step_problem(1); });
    add_command("previous_build_problem", "LaTeX: Previous Build Problem", [this] { latex_step_problem(-1); });
    add_command("forward_search", "LaTeX: Show in PDF (SyncTeX)", [this] { latex_forward_search(false); });
    add_command("view_pdf", "LaTeX: Open PDF", [this] {
        latex_with_root(current().shown, true, [this](LatexRoot &r) {
            const fs::path pdf = r.output(".pdf");
            if (!fs::exists(pdf)) {
                message("No PDF yet. Ctrl+B builds " + r.main.filename().string() + ".");
                return;
            }
            GError *error = nullptr;
            const std::string uri = "file://" + pdf.string();
            if (!g_app_info_launch_default_for_uri(uri.c_str(), nullptr, &error)) {
                message(std::string("Could not open the PDF: ") + error->message);
                g_clear_error(&error);
            }
        });
    });
    add_command("inverse_search_setup", "LaTeX: Set Up Inverse Search (PDF to Source)", [this] { latex_inverse_setup(); });
    add_command("set_main_document", "LaTeX: Set Main Document", [this] { latex_choose_root(); });
    add_command("choose_engine", "LaTeX: Choose Engine", [this] { latex_choose_engine(); });
    add_command("trust_latex_project", "LaTeX: Trust Project Build Configuration", [this] { latex_trust(); });
    add_command("open_build_log", "LaTeX: Open TeX Log", [this] {
        latex_with_root(current().shown, true, [this](LatexRoot &r) {
            if (fs::exists(r.output(".log"))) open_path(r.output(".log"));
            else message("No log yet.");
        });
    });
    add_command("spelling_toggle", "LaTeX: Toggle Spellcheck", [this] {
        settings.latex.spellcheck = !settings.latex.spellcheck;
        for (auto &b : buffers) {
            b->spell_lines.clear();
            if (b->doc && b->lang == Language::LaTeX && !settings.latex.spellcheck)
                with_doc(b.get(), [](Editor &e) {
                    e.send(SCI_SETINDICATORCURRENT, spell_indicator);
                    e.send(SCI_INDICATORCLEARRANGE, 0, e.send(SCI_GETLENGTH));
                });
        }
        if (settings.latex.spellcheck) schedule_spell(1);
        message(settings.latex.spellcheck ? "Spellcheck on." : "Spellcheck off until restart or settings change.");
    });

    // Preferences.
    add_command("open_settings", "Preferences: Settings", [open_settings] { open_settings(nullptr); });
    add_command("open_keymap", "Preferences: Key Bindings", [open_settings] { open_settings("[keys]"); });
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
    if (gtk_dialog_run(GTK_DIALOG(picker)) == GTK_RESPONSE_ACCEPT) {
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
