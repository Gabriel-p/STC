// The menu behind the gear button, and the menus of a right click. Every item runs a command from
// commands.cpp and shows its current key binding.
#include "app/window.hpp"
#include "app/process.hpp"

#include <algorithm>
#include <cstdio>
#include <utility>

namespace stc {
// The choice follows after the menu closed, so it is destroyed later. Its window
// may have gone by then, and the menu with it.
void destroy_once_closed(GtkWidget *menu) {
    g_signal_connect(menu, "deactivate", G_CALLBACK(+[](GtkWidget *m, gpointer) {
        g_idle_add_full(G_PRIORITY_DEFAULT_IDLE, [](gpointer data) -> gboolean {
            if (!gtk_widget_in_destruction(GTK_WIDGET(data))) gtk_widget_destroy(GTK_WIDGET(data));
            return G_SOURCE_REMOVE;
        }, g_object_ref(m), g_object_unref);
    }), nullptr);
}


namespace {
struct MenuBuilder {
    Window *w;

    GtkWidget *submenu(GtkWidget *menu, const char *title) {
        auto *item = gtk_menu_item_new_with_label(title);
        auto *sub = gtk_menu_new();
        gtk_menu_item_set_submenu(GTK_MENU_ITEM(item), sub);
        gtk_menu_shell_append(GTK_MENU_SHELL(menu), item);
        g_signal_connect(sub, "show", callback([](GtkWidget *, Window *win) {
            win->update_menu_checks();
            win->refresh_menu_keys();
        }), w);
        return sub;
    }

    void separator(GtkWidget *menu) { gtk_menu_shell_append(GTK_MENU_SHELL(menu), gtk_separator_menu_item_new()); }

    // The title on the left and the key binding on the right.
    void fill(GtkWidget *item, const char *title, const std::string &id, const char *fixed_keys) {
        auto *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 24);
        auto *label = gtk_label_new(title);
        gtk_label_set_xalign(GTK_LABEL(label), 0);
        auto *accel = gtk_label_new(fixed_keys ? fixed_keys : w->keymap.label(id).c_str());
        gtk_style_context_add_class(gtk_widget_get_style_context(accel), "accel");
        gtk_box_pack_start(GTK_BOX(row), label, true, true, 0);
        gtk_box_pack_end(GTK_BOX(row), accel, false, false, 0);
        gtk_container_add(GTK_CONTAINER(item), row);
        if (!fixed_keys) w->menu_keys.emplace_back(accel, id);
        g_object_set_data_full(G_OBJECT(item), "command", g_strdup(id.c_str()), g_free);
    }

    bool known(const std::string &id) {
        if (w->command_index.count(id)) return true;
        std::fprintf(stderr, "stc: menu names an unknown command %s\n", id.c_str());
        return false;
    }

    GtkWidget *item(GtkWidget *menu, const char *title, const std::string &id, const char *fixed_keys = nullptr) {
        if (!known(id)) return nullptr;
        auto *it = gtk_menu_item_new();
        fill(it, title, id, fixed_keys);
        g_signal_connect(it, "activate", callback([](GtkMenuItem *mi, Window *win) {
            win->run_command(static_cast<const char *>(g_object_get_data(G_OBJECT(mi), "command")));
        }), w);
        gtk_menu_shell_append(GTK_MENU_SHELL(menu), it);
        return it;
    }

    // Shows state(); choosing it runs the command, which changes the state.
    void check(GtkWidget *menu, const char *title, const std::string &id, std::function<bool()> state,
               bool radio = false) {
        if (!known(id)) return;
        auto *it = gtk_check_menu_item_new();
        gtk_check_menu_item_set_draw_as_radio(GTK_CHECK_MENU_ITEM(it), radio);
        fill(it, title, id, nullptr);
        g_signal_connect(it, "toggled", callback([](GtkCheckMenuItem *mi, Window *win) {
            if (win->menu_updating) return;
            win->run_command(static_cast<const char *>(g_object_get_data(G_OBJECT(mi), "command")));
            win->update_menu_checks();
        }), w);
        w->menu_checks.emplace_back(it, std::move(state));
        gtk_menu_shell_append(GTK_MENU_SHELL(menu), it);
    }

    void encodings(GtkWidget *menu) {
        item(menu, "UTF-8", "encoding_utf_8");
        item(menu, "UTF-8 with BOM", "encoding_utf_8_bom");
        item(menu, "UTF-16 LE", "encoding_utf_16_le");
        item(menu, "UTF-16 BE", "encoding_utf_16_be");
        item(menu, "Western (Windows-1252)", "encoding_windows_1252");
        item(menu, "Western (ISO-8859-1)", "encoding_iso_8859_1");
        item(menu, "Western (ISO-8859-15)", "encoding_iso_8859_15");
    }

    void indentation(GtkWidget *menu) {
        const auto now = [win = w](int message, sptr_t value) {
            return [win, message, value] { return win->current().shown && win->current().view->edit.send(static_cast<unsigned>(message)) == value; };
        };
        check(menu, "Indent Using Spaces", "indent_spaces", now(SCI_GETUSETABS, 0), true);
        check(menu, "Indent Using Tabs", "indent_tabs", now(SCI_GETUSETABS, 1), true);
        separator(menu);
        check(menu, "Tab Width: 2", "tab_width_2", now(SCI_GETTABWIDTH, 2), true);
        check(menu, "Tab Width: 4", "tab_width_4", now(SCI_GETTABWIDTH, 4), true);
        check(menu, "Tab Width: 8", "tab_width_8", now(SCI_GETTABWIDTH, 8), true);
    }

    void layouts(GtkWidget *menu) {
        item(menu, "New Pane Right", "create_pane_right");
        item(menu, "New Pane Below", "create_pane_down");
        item(menu, "New Pane Left", "create_pane_left");
        item(menu, "New Pane Above", "create_pane_up");
        GtkWidget *carry = submenu(menu, "Move File to New Pane");
        item(carry, "Right", "create_pane_with_file_right");
        item(carry, "Below", "create_pane_with_file_down");
        item(carry, "Left", "create_pane_with_file_left");
        item(carry, "Above", "create_pane_with_file_up");
        item(menu, "Close Pane", "close_group");
        separator(menu);
        GtkWidget *go = submenu(menu, "Go to Pane");
        GtkWidget *carry_to = submenu(menu, "Move File to Pane");
        GtkWidget *clone = submenu(menu, "Clone File to Pane");
        GtkWidget *close = submenu(menu, "Remove Pane");
        const std::pair<const char *, const char *> sides[] = {{"Right", "right"}, {"Below", "down"}, {"Left", "left"}, {"Above", "up"}};
        for (const auto &[title, id] : sides) {
            item(go, title, std::string("travel_to_pane_") + id);
            item(carry_to, title, std::string("carry_file_to_pane_") + id);
            item(clone, title, std::string("clone_file_to_pane_") + id);
            item(close, title, std::string("destroy_pane_") + id);
        }
        separator(go);
        separator(carry_to);
        for (int i = 1; i <= 4; ++i) {
            const std::string n = std::to_string(i), title = "Pane " + n;
            item(go, title.c_str(), "focus_group_" + n);
            item(carry_to, title.c_str(), "move_to_group_" + n);
        }
        separator(menu);
        item(menu, "Zoom Pane", "zoom_pane");
        item(menu, "Even Out Panes", "unzoom_pane");
        item(menu, "New View into File", "clone_view");
    }

    void syntaxes(GtkWidget *menu) {
        for (const Language lang : {Language::Python, Language::LaTeX, Language::BibTeX, Language::Ini, Language::Markdown, Language::Rst,
                                    Language::Csv, Language::Json, Language::Yaml, Language::JavaScript, Language::TypeScript, Language::Html, Language::Css,
                                    Language::Plain}) {
            const std::string name = language_name(lang);
            std::string id = "syntax_";
            for (char c : name) id += c == ' ' ? '_' : static_cast<char>(g_ascii_tolower(c));
            check(menu, name.c_str(), id, [win = w, lang] { const Buffer *b = win->current().shown; return b && b->lang == lang; }, true);
        }
    }

    void table(GtkWidget *menu) {
        item(menu, "Find Errors", "csv_check");
        item(menu, "Query with SQL…", "csv_query");
        separator(menu);
        item(menu, "Align Columns", "csv_align");
        item(menu, "Shrink Columns", "csv_shrink");
        separator(menu);
        item(menu, "Use Selected Text as Separator", "csv_selected_separator");
        item(menu, "Choose Separator…", "csv_separator");
        item(menu, "Turn Off Columns", "syntax_plain_text");
    }

    void view_toggles(GtkWidget *menu) {
        Window *win = w;
        check(menu, "Side Bar", "toggle_sidebar", [win] { return bool(gtk_widget_get_visible(win->sidebar)); });
        check(menu, "Side Bar on the Right", "sidebar_switch_side", [win] { return win->sidebar_right; });
        check(menu, "Hidden Files in Side Bar", "toggle_hidden_files", [win] { return win->hidden_files; });
        check(menu, "CPU, Memory and Disk in Side Bar", "toggle_monitor", [win] { return win->monitor_visible; });
        check(menu, "Minimap", "toggle_minimap", [win] { const Buffer *b = win->current().shown; return b && b->minimap; });
    }
};
}  // namespace

// Under Wayland an item of the bar at the bottom is not told that the pointer
// left it while its menu was open, and would stay lit.
void Window::unlight_once_closed(GtkWidget *menu, GtkWidget *item) {
    g_signal_connect(menu, "deactivate", callback([](GtkMenuShell *, GtkWidget *w) {
        GtkWidget *top = gtk_widget_get_toplevel(w);
        GdkWindow *area = gtk_widget_get_window(top);
        GdkDevice *pointer = gdk_seat_get_pointer(gdk_display_get_default_seat(gtk_widget_get_display(w)));
        if (!area || !pointer) return;
        int x = -1, y = -1, left = 0, up = 0;
        gdk_window_get_device_position(area, pointer, &x, &y, nullptr);
        if (gtk_widget_translate_coordinates(top, w, x, y, &left, &up) && left >= 0 && up >= 0 &&
            left < gtk_widget_get_allocated_width(w) && up < gtk_widget_get_allocated_height(w)) return;
        if (!GTK_IS_BUTTON(w)) return gtk_widget_unset_state_flags(w, GTK_STATE_FLAG_PRELIGHT);
        GdkEvent *leave = gdk_event_new(GDK_LEAVE_NOTIFY);  // A button also keeps it for itself.
        leave->crossing.window = GDK_WINDOW(g_object_ref(gtk_button_get_event_window(GTK_BUTTON(w))));
        leave->crossing.mode = GDK_CROSSING_NORMAL;
        leave->crossing.detail = GDK_NOTIFY_ANCESTOR;
        gdk_event_set_device(leave, pointer);
        gtk_widget_event(w, leave);
        gdk_event_free(leave);
    }), item);
}

// Made in the idle time after the first frame, one submenu per pass, or all at
// once when the menu is opened before that.
void Window::build_menu() {
    main_menu = gtk_menu_new();
    gtk_widget_set_name(main_menu, "main-menu");
    gtk_menu_attach_to_widget(GTK_MENU(main_menu), gear, nullptr);
    unlight_once_closed(main_menu, gear);
    MenuBuilder bar{this};
    bar.item(main_menu, "Command Palette…", "command_palette");
    bar.separator(main_menu);
    auto top = [this](const char *title, void (*fill)(MenuBuilder &, GtkWidget *)) {
        MenuBuilder m{this};
        GtkWidget *sub = m.submenu(main_menu, title);
        menu_fills.emplace_back(sub, [this, sub, fill] {
            MenuBuilder builder{this};
            fill(builder, sub);
            gtk_widget_show_all(sub);
        });
    };

    top("File", [](MenuBuilder &m, GtkWidget *file) {
        m.item(file, "New File", "new_file");
        m.item(file, "Open…", "open_file");
        m.item(file, "Open Folder…", "open_folder");
        m.item(file, "Open Recent Folder…", "open_recent_folder");
        m.item(file, "Reopen Closed Tab", "reopen_closed");
        m.separator(file);
        m.item(file, "Save", "save");
        m.item(file, "Save As…", "save_as");
        m.encodings(m.submenu(file, "Save with Encoding"));
        m.item(file, "Save All", "save_all");
        m.item(file, "Revert to Disk Version", "revert");
        m.item(file, "Compare with Disk Version", "compare_with_disk");
        m.item(file, "Local History…", "local_history");
        m.item(file, "Delete Local History of This File", "forget_local_history");
        m.separator(file);
        m.item(file, "Close Tab", "close_tab");
        m.item(file, "Close All Tabs", "close_all");
        m.separator(file);
        m.item(file, "Restart", "restart");
        m.item(file, "Quit", "quit");

    });
    top("Edit", [](MenuBuilder &m, GtkWidget *edit) {
        m.item(edit, "Undo", "undo");
        m.item(edit, "Redo", "redo");
        m.separator(edit);
        m.item(edit, "Cut", "cut", "Ctrl+X");
        m.item(edit, "Copy", "copy", "Ctrl+C");
        m.item(edit, "Paste", "paste", "Ctrl+V");
        m.item(edit, "Paste and Indent", "paste_and_indent");
        m.item(edit, "Paste from History…", "paste_from_history");
        m.separator(edit);
        m.item(edit, "Toggle Comment", "toggle_comment");
        m.item(edit, "Duplicate Line or Selection", "duplicate");
        m.item(edit, "Delete Line", "delete_line");
        m.item(edit, "Move Line Up", "move_line_up");
        m.item(edit, "Move Line Down", "move_line_down");
        m.item(edit, "Join Lines", "join_lines");
        m.item(edit, "Insert Line After", "insert_line_after");
        m.item(edit, "Insert Line Before", "insert_line_before");
        m.separator(edit);
        m.item(edit, "Indent", "indent");
        m.item(edit, "Unindent", "unindent");
        m.item(edit, "Convert to Upper Case", "upper_case");
        m.item(edit, "Convert to Lower Case", "lower_case");
        m.item(edit, "Trim Trailing White Space", "trim_whitespace");
        m.item(edit, "Complete", "complete");
        m.separator(edit);
        m.check(edit, "Hard Wrap", "toggle_hard_wrap", [w = m.w] { const Buffer *b = w->current().shown; return b && b->hard_wrap; });
        m.item(edit, "Apply Hard Wrap to Selection", "apply_hard_wrap");

    });
    top("Selection", [](MenuBuilder &m, GtkWidget *selection) {
        m.item(selection, "Select All", "select_all", "Ctrl+A");
        m.item(selection, "Expand to Line", "select_line");
        m.item(selection, "Expand Selection", "expand_selection");
        m.item(selection, "Shrink Selection", "shrink_selection");
        m.separator(selection);
        m.item(selection, "Undo Selection", "undo_selection");
        m.item(selection, "Add Next Occurrence", "select_next");
        m.item(selection, "Skip to Next Occurrence", "skip_next");
        m.item(selection, "Select All Occurrences", "select_all_matches");
        m.separator(selection);
        m.item(selection, "Split into Lines", "split_selection");
        m.item(selection, "Add Caret Above", "add_caret_above");
        m.item(selection, "Add Caret Below", "add_caret_below");

    });
    top("Find", [](MenuBuilder &m, GtkWidget *find) {
        m.item(find, "Find…", "find");
        m.item(find, "Replace…", "replace");
        m.item(find, "Find Next", "find_next");
        m.item(find, "Find Previous", "find_previous");
        m.item(find, "Find Selected Text", "find_under");
        m.item(find, "Select All Matches", "find_all");
        m.item(find, "Replace All", "replace_all");
        m.item(find, "Only in Selection", "find_in_selection");
        m.separator(find);
        m.item(find, "Find in Files…", "find_in_files");
        m.item(find, "Next Result", "next_result");
        m.item(find, "Previous Result", "previous_result");
        m.item(find, "Cancel Find in Files", "cancel_search");

    });
    top("View", [](MenuBuilder &m, GtkWidget *view) {
        m.view_toggles(view);
        m.separator(view);
        m.item(view, "Show Terminal", "show_terminal");
        m.item(view, "New Terminal", "new_terminal");
        m.item(view, "Show Messages", "show_messages");
        m.separator(view);
        m.layouts(m.submenu(view, "Layout"));
        m.separator(view);
        m.check(view, "Word Wrap", "toggle_wrap", [w = m.w] { const Buffer *b = w->current().shown; return b && b->wrap; });
        m.item(view, "Zoom In", "zoom_in");
        m.item(view, "Zoom Out", "zoom_out");
        m.item(view, "Reset Zoom", "zoom_reset");
        GtkWidget *folding = m.submenu(view, "Folding");
        m.item(folding, "Fold", "fold");
        m.item(folding, "Unfold", "unfold");
        m.item(folding, "Fold All", "fold_all");
        m.item(folding, "Unfold All", "unfold_all");
        m.syntaxes(m.submenu(view, "Syntax"));
        m.indentation(m.submenu(view, "Indentation"));
        GtkWidget *endings = m.submenu(view, "Line Endings");
        const auto ends = [win = m.w](int eol) { return [win, eol] { const Buffer *b = win->current().shown; return b && b->eol == eol; }; };
        m.check(endings, "Unix (LF)", "line_endings_lf", ends(SC_EOL_LF), true);
        m.check(endings, "Windows (CRLF)", "line_endings_crlf", ends(SC_EOL_CRLF), true);

    });
    top("Goto", [](MenuBuilder &m, GtkWidget *go) {
        m.item(go, "Go to File…", "goto_anything");
        m.item(go, "Go to Symbol…", "goto_symbol");
        m.item(go, "Go to Symbol in Project…", "goto_project_symbol");
        m.item(go, "Go to Line…", "goto_line");
        m.item(go, "Go to Definition", "goto_definition");
        m.item(go, "Find References", "find_references");
        m.separator(go);
        m.item(go, "Back", "jump_back");
        m.item(go, "Forward", "jump_forward");
        GtkWidget *bookmarks = m.submenu(go, "Bookmarks");
        m.item(bookmarks, "Toggle Bookmark", "toggle_bookmark");
        m.item(bookmarks, "Next Bookmark", "next_bookmark");
        m.item(bookmarks, "Previous Bookmark", "previous_bookmark");
        m.item(bookmarks, "Carets at All Bookmarks", "select_bookmarks");
        m.item(bookmarks, "Clear Bookmarks", "clear_bookmarks");
        m.separator(go);
        m.item(go, "Next Tab", "next_tab");
        m.item(go, "Previous Tab", "previous_tab");
        m.item(go, "Move Tab Left", "move_tab_left");
        m.item(go, "Move Tab Right", "move_tab_right");
        m.separator(go);
        m.item(go, "Show Problems in File", "show_problems");
        m.item(go, "Next Problem", "next_problem");
        m.item(go, "Previous Problem", "previous_problem");

    });
    top("Tools", [](MenuBuilder &m, GtkWidget *tools) {
        GtkWidget *python = m.submenu(tools, "Python");
        m.item(python, "Run File", "python_run");
        m.item(python, "Run Selection or Cell", "run_cell");
        m.item(python, "Run Cell and Go to Next", "run_cell_advance");
        m.item(python, "New Python Prompt", "python_repl");
        m.item(python, "Interrupt (Ctrl+C)", "python_interrupt");
        m.item(python, "End Python Process", "python_kill");
        m.item(python, "Clear Python Output", "repl_clear");
        m.item(python, "Go to Traceback Location", "traceback_location");
        m.separator(python);
        m.item(python, "Format File", "format_file");
        m.item(python, "Organize Imports", "organize_imports");
        m.item(python, "Quick Fix", "quick_fix");
        m.item(python, "Show Type and Documentation", "show_hover");
        m.item(python, "Show Arguments of the Call", "show_signature");
        m.item(python, "Insert breakpoint()", "insert_breakpoint");
        m.separator(python);
        m.item(python, "Select Interpreter", "select_interpreter");
        m.item(python, "Choose Type Checker", "choose_type_checker");
        m.item(python, "Install ty and Ruff…", "install_python_tools");
        m.item(python, "Restart Language Servers", "restart_language_servers");
        m.item(python, "Show Language Server Log", "language_server_log");
        GtkWidget *servers = m.submenu(tools, "Language Servers");
        m.item(servers, "Set Up…", "set_up_servers");
        m.item(servers, "Restart", "restart_language_servers");
        m.item(servers, "Show Log", "language_server_log");
        m.separator(servers);
        m.item(servers, "Format File", "format_file");
        m.item(servers, "Find References", "find_references");
        m.item(tools, "Copilot…", "copilot");
        m.table(m.submenu(tools, "CSV"));
        GtkWidget *latex = m.submenu(tools, "LaTeX");
        m.item(latex, "Build", "build");
        m.item(latex, "Cancel Build", "cancel_build");
        m.item(latex, "Show in PDF (SyncTeX)", "forward_search");
        m.item(latex, "Open PDF", "view_pdf");
        m.item(latex, "Add Citation…", "add_citation");
        m.item(latex, "Show Formula or Figure", "show_hover");
        m.item(latex, "Next Build Problem", "next_build_problem");
        m.item(latex, "Previous Build Problem", "previous_build_problem");
        m.item(latex, "Show or Hide Build Output", "toggle_build_output");
        m.item(latex, "Open TeX Log", "open_build_log");
        m.separator(latex);
        m.item(latex, "Set Main Document", "set_main_document");
        m.item(latex, "Choose Engine", "choose_engine");
        m.item(latex, "Trust Project Build Configuration", "trust_latex_project");
        m.item(latex, "Set Up Inverse Search", "inverse_search_setup");
        GtkWidget *changes = m.submenu(tools, "Git and Changes");
        m.item(changes, "Show or Hide the Old Text", "toggle_inline_diff");
        m.item(changes, "Revert Change", "revert_hunk");
        m.item(changes, "Who Changed This Line", "blame_line");
        m.separator(changes);
        m.item(changes, "Open Repository in Program", "open_git_program");
        Window *win = m.w;
        GtkWidget *spelling = m.submenu(tools, "Spelling");
        m.check(spelling, "Check Spelling", "spelling_toggle", [win] { return !win->spelling_off; });
        m.separator(spelling);
        m.item(spelling, "Next Misspelled Word", "next_misspelled");
        m.item(spelling, "Previous Misspelled Word", "previous_misspelled");
        m.item(spelling, "Suggestions", "spelling_suggestions");
        m.separator(spelling);
        m.item(spelling, "Choose Dictionaries…", "spelling_dictionaries");
        m.item(spelling, "Add Dictionary…", "add_dictionary");

    });
    top("Project", [](MenuBuilder &m, GtkWidget *project) {
        m.item(project, "New Project", "new_project");
        m.item(project, "Open Project…", "open_project");
        m.item(project, "Open Recent Project…", "open_recent_project");
        m.item(project, "Save Project", "save_project");
        m.item(project, "Save Project As…", "save_project_as");
        m.item(project, "Close Project", "close_project");
        m.separator(project);
        m.item(project, "Add Folder to Project…", "add_folder");
        m.item(project, "Close Folder", "close_folder");
        m.separator(project);
        m.item(project, "Refresh Folders", "refresh_folders");
    });
    top("Preferences", [](MenuBuilder &m, GtkWidget *preferences) {
        m.item(preferences, "Settings", "open_settings");
        m.item(preferences, "Key Bindings", "open_keymap");
        m.separator(preferences);
        m.item(preferences, "Select Theme…", "select_theme");
    });
    bar.separator(main_menu);
    bar.item(main_menu, "About STC", "about");
    gtk_widget_show_all(main_menu);
}

void Window::fill_menus(size_t most) {
    if (!main_menu) {
        build_menu();
        if (most == 1) return;
    }
    for (auto &[sub, fill] : menu_fills) {
        if (!fill) continue;
        if (most-- == 0) return;
        std::exchange(fill, nullptr)();
    }
    if (menu_fill_idle) g_source_remove(std::exchange(menu_fill_idle, 0));
}

void Window::schedule_menu_fill() {
    if (menu_fill_idle) return;
    // One submenu every 40 ms, starting 300 ms after the first frame and
    // pausing while keys are typed, so filling never delays an early edit.
    menu_fill_after = g_get_monotonic_time() + 300000;
    menu_fill_idle = g_timeout_add_full(G_PRIORITY_LOW, 40, [](gpointer data) -> gboolean {
        auto *w = static_cast<Window *>(data);
        if (w->closed) {
            w->menu_fill_idle = 0;
            return G_SOURCE_REMOVE;
        }
        if (g_get_monotonic_time() < w->menu_fill_after || w->typing_recently()) return G_SOURCE_CONTINUE;
        w->fill_menus(1);
        const bool more = std::any_of(w->menu_fills.begin(), w->menu_fills.end(), [](const auto &f) { return bool(f.second); });
        if (!more) {
            w->menu_fill_idle = 0;
            // The desktop entry gives most desktops the icon. Loading it for
            // the window too reads the icon theme, which is slow: do it last.
            gtk_window_set_icon_name(GTK_WINDOW(w->window), kAppId);
            if (w->trace) std::fprintf(stderr, "menus filled\n");
        }
        return more ? G_SOURCE_CONTINUE : G_SOURCE_REMOVE;
    }, this, nullptr);
}

void Window::update_menu_checks() {
    if (closed) return;  // The menus are being destroyed.
    menu_updating = true;
    for (auto &[item, state] : menu_checks) {
        const bool on = state();
        if (gtk_check_menu_item_get_active(GTK_CHECK_MENU_ITEM(item)) != on)
            gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(item), on);
    }
    menu_updating = false;
}

// Key bindings may have changed since the menus were made.
void Window::refresh_menu_keys() {
    for (auto &[label, id] : menu_keys) {
        const std::string text = keymap.label(id);
        if (text != gtk_label_get_text(GTK_LABEL(label))) gtk_label_set_text(GTK_LABEL(label), text.c_str());
    }
}

void Window::show_about() {
    const auto &p = process::info();
    const std::string details = "Executable: " + display_path(p.exe) + "\nSettings: " + display_path(config_dir) +
                                "\nState, logs and crash reports: " + display_path(state_dir) +
                                "\n\nGTK " + std::to_string(gtk_get_major_version()) + "." +
                                std::to_string(gtk_get_minor_version()) + "." + std::to_string(gtk_get_micro_version()) +
                                " · Scintilla 5.7.0 · Lexilla 5.6.0";
    auto *dialog = gtk_about_dialog_new();
    auto *about = GTK_ABOUT_DIALOG(dialog);
    gtk_window_set_transient_for(GTK_WINDOW(dialog), GTK_WINDOW(window));
    gtk_window_set_modal(GTK_WINDOW(dialog), true);
    gtk_window_set_title(GTK_WINDOW(dialog), "About STC");
    gtk_about_dialog_set_program_name(about, "STC");
    gtk_about_dialog_set_version(about, p.version.c_str());
    // Its own picture, also when it is not installed in the icon theme.
    const fs::path picture = process::data_file(std::string(kAppId) + ".svg");
    GdkPixbuf *logo = picture.empty() ? nullptr : gdk_pixbuf_new_from_file_at_size(picture.c_str(), 96, 96, nullptr);
    if (logo) {
        gtk_about_dialog_set_logo(about, logo);
        g_object_unref(logo);
    } else {
        gtk_about_dialog_set_logo_icon_name(about, kAppId);
    }
    gtk_about_dialog_set_website(about, "https://github.com/Gabriel-p/STC");
    gtk_about_dialog_set_website_label(about, "github.com/Gabriel-p/STC");
    if (trace) std::fprintf(stderr, "about picture=%s\n", logo ? picture.c_str() : "theme");
    gtk_about_dialog_set_comments(about, ("A fast editor for Python and LaTeX.\n\n" + details).c_str());
    gtk_about_dialog_set_license_type(about, GTK_LICENSE_CUSTOM);
    gtk_about_dialog_set_license(about,
        "STC uses Scintilla 5.7.0 and selected Lexilla 5.6.0 lexers, Copyright 1998-2021 Neil Hodgson, "
        "under the Scintilla license (see THIRD_PARTY.txt).\n\n"
        "libyaml 0.2.5, which checks YAML, Copyright 2017-2020 Ingy döt Net and 2006-2016 Kirill Simonov, "
        "under the MIT License (see THIRD_PARTY.txt).\n\n"
        "DejaVu Sans Mono 2.37, STC's default editor font, is Copyright 2003 Bitstream, Inc., with the DejaVu "
        "changes in the public domain, under its own free license (data/fonts/LICENSE.txt).\n\n"
        "The spelling dictionaries are from SCOWL (English), Copyright 2000-2011 Kevin Atkinson, and RLA-ES "
        "(Spanish), Copyright Santiago Bosio, under the MPL 1.1 (data/dictionaries/LICENSE.txt).\n\n"
        "The side bar's file icons are from FileIcons (github.com/braver/FileIcons), Copyright 2018 Koen Lageveen, "
        "under the MIT License (data/icons/LICENSE.txt).\n\n"
        "The colours for Markdown are from MarkdownEditing (github.com/SublimeText-Markdown/MarkdownEditing), "
        "under the MIT License (see THIRD_PARTY.txt).\n\n"
        "The default theme has the colours of Mariana, by Sublime HQ Pty Ltd and Dmitri Voronianski. The others have "
        "those of Solarized by Ethan Schoonover, Catppuccin, Dracula, Gruvbox by Pavel Pertsev, Monokai by Wimer "
        "Hazenberg, Nord by Sven Greb, One by GitHub and Tokyo Night by Enkia, under the MIT License (see "
        "THIRD_PARTY.txt).\n\n"
        "Parts of STC are modelled on Sublime Text, Rainbow CSV (github.com/mechatroner/sublime_rainbow_csv), Origami "
        "(github.com/SublimeText/Origami), pythonREPL (github.com/Gabriel-p/pythonREPL), LSP and LSP-ruff "
        "(github.com/sublimelsp) and fzf (github.com/junegunn/fzf). See THIRD_PARTY.txt.\n\n"
        "The comparison of lines (src/project/linediff.cpp) is based on that of git, Copyright 2003 Davide Libenzi "
        "and others, and is under the GNU Lesser General Public License 2.1 or later (LICENSE.LGPL-2.1). The source "
        "of STC is at github.com/Gabriel-p/STC.");
    gtk_about_dialog_set_wrap_license(about, true);
    g_signal_connect(dialog, "response", G_CALLBACK(gtk_widget_destroy), nullptr);
    gtk_widget_show(dialog);
    if (trace) std::fprintf(stderr, "about link=%s\n", gtk_about_dialog_get_website(about));
    if (trace) std::fprintf(stderr, "about shown version=%s\n", p.version.c_str());
}

void Window::popup_gear() {
    fill_menus(SIZE_MAX);
    refresh_menu_keys();
    update_menu_checks();
    if (trace) std::fprintf(stderr, "main menu\n");
    gtk_menu_popup_at_widget(GTK_MENU(main_menu), gear, GDK_GRAVITY_NORTH_WEST, GDK_GRAVITY_SOUTH_WEST, nullptr);
    gtk_menu_shell_select_first(GTK_MENU_SHELL(main_menu), false);
}

namespace {
// The items above the others of a menu, which are about the place that was
// clicked: they go when it opens again.
struct TopItems {
    GtkWidget *menu;
    int count = 0;

    explicit TopItems(GtkWidget *of) : menu(of) {
        GList *all = gtk_container_get_children(GTK_CONTAINER(menu));
        for (GList *at = all; at; at = at->next)
            if (g_object_get_data(G_OBJECT(at->data), "top")) gtk_widget_destroy(GTK_WIDGET(at->data));
        g_list_free(all);
    }
    GtkWidget *put(GtkWidget *item) {
        g_object_set_data(G_OBJECT(item), "top", item);
        gtk_menu_shell_insert(GTK_MENU_SHELL(menu), item, count++);
        gtk_widget_show_all(item);
        return item;
    }
    // Without anything to run it is a heading.
    void add(const std::string &title, std::function<void()> run) {
        auto *item = gtk_menu_item_new_with_label(title.c_str());
        auto *label = GTK_LABEL(gtk_bin_get_child(GTK_BIN(item)));
        gtk_label_set_ellipsize(label, PANGO_ELLIPSIZE_MIDDLE);
        gtk_label_set_max_width_chars(label, 64);
        put(item);
        if (!run) return gtk_widget_set_sensitive(item, false);
        g_signal_connect_data(item, "activate", G_CALLBACK(+[](GtkMenuItem *, gpointer data) {
            (*static_cast<std::function<void()> *>(data))();
        }), new std::function<void()>(std::move(run)), [](gpointer data, GClosure *) {
            delete static_cast<std::function<void()> *>(data);
        }, GConnectFlags(0));
    }
    void rule() { put(gtk_separator_menu_item_new()); }
};

std::string address_at(const Editor &e, const GdkEventButton *event) {
    const sptr_t at = e.send(SCI_CHARPOSITIONFROMPOINTCLOSE, static_cast<uptr_t>(event->x), static_cast<sptr_t>(event->y));
    if (at < 0) return {};
    const sptr_t line = e.line_of(at), first = e.send(SCI_POSITIONFROMLINE, line);
    // Enough of a very long line for any address.
    const sptr_t from = e.send(SCI_POSITIONBEFORE, std::max(first, at - 4000)), start = std::max(first, from);
    const std::string text = e.range(start, std::min(e.send(SCI_GETLINEENDPOSITION, line), e.send(SCI_POSITIONAFTER, at + 4000)));
    const auto [begin, length] = prose::url_at(text, static_cast<size_t>(at - start));
    return length ? prose::url_target(std::string_view(text).substr(begin, length)) : "";
}
}  // namespace

void Window::open_address(const std::string &address) {
    if (trace) std::fprintf(stderr, "open address %s\n", address.c_str());
    GError *error = nullptr;
    if (gtk_show_uri_on_window(GTK_WINDOW(window), address.c_str(), gtk_get_current_event_time(), &error)) return;
    message("Could not open " + address + ": " + error->message);
    g_clear_error(&error);
}

// Right-click in a file. A misspelled word has its suggestions at the top. They
// take some milliseconds to find, on a thread; the menu waits for them a little.
void Window::editor_menu(View &v, GdkEventButton *event) {
    // The caret goes there, but selected text stays selected, as in Sublime.
    Editor &e = v.edit;
    const sptr_t at = e.send(SCI_POSITIONFROMPOINT, static_cast<uptr_t>(event->x), static_cast<sptr_t>(event->y));
    if (e.send(SCI_GETSELECTIONEMPTY) && e.send(SCI_GETSELECTIONS) == 1) e.send(SCI_SETEMPTYSELECTION, at);
    if (menu_wait) g_source_remove(std::exchange(menu_wait, 0));
    const uint64_t serial = ++menu_serial;
    const auto word = v.buf && spelling ? misspelled_at(e, at) : std::nullopt;
    const std::string address = address_at(e, event);
    if (!word || !address.empty()) return show_editor_menu(v, reinterpret_cast<GdkEvent *>(event), address, {});
    const std::shared_ptr<GdkEvent> click(gdk_event_copy(reinterpret_cast<GdkEvent *>(event)), gdk_event_free);
    auto show = std::make_shared<std::function<void(const std::vector<std::string> *)>>([this, &v, serial, click](const std::vector<std::string> *found) {
        const auto has = [&v](const auto &g) { return std::any_of(g->views.begin(), g->views.end(), [&v](const auto &each) { return each.get() == &v; }); };
        if (closed || serial != menu_serial || std::ranges::none_of(every_group(), has)) return;
        ++menu_serial;
        if (menu_wait) g_source_remove(std::exchange(menu_wait, 0));
        show_editor_menu(v, click.get(), "", MenuWord{found != nullptr, found ? *found : std::vector<std::string>{}});
    });
    find_suggestions(v, *word, [show](const std::vector<std::string> &found) { (*show)(&found); });
    struct Late {
        Window *win;
        std::shared_ptr<std::function<void(const std::vector<std::string> *)>> show;
    };
    menu_wait = g_timeout_add_full(G_PRIORITY_DEFAULT, 300, [](gpointer data) -> gboolean {
        auto *late = static_cast<Late *>(data);
        const auto show = late->show;
        late->win->menu_wait = 0;
        (*show)(nullptr);
        return G_SOURCE_REMOVE;
    }, new Late{this, show}, [](gpointer data) { delete static_cast<Late *>(data); });
}

// Tables, and text that could be one, have the commands for tables there.
void Window::show_editor_menu(View &v, const GdkEvent *event, const std::string &address, const std::optional<MenuWord> &word) {
    const Editor &e = v.edit;
    static GtkWidget *menu = nullptr, *tables = nullptr, *wrap = nullptr;
    if (!menu) {
        MenuBuilder m{this};
        menu = gtk_menu_new();
        m.item(menu, "Undo", "undo");
        m.item(menu, "Redo", "redo");
        m.separator(menu);
        m.item(menu, "Cut", "cut", "Ctrl+X");
        m.item(menu, "Copy", "copy", "Ctrl+C");
        m.item(menu, "Paste", "paste", "Ctrl+V");
        m.separator(menu);
        m.item(menu, "Select All", "select_all", "Ctrl+A");
        wrap = m.item(menu, "Apply Hard Wrap", "apply_hard_wrap");
        m.separator(menu);
        m.item(menu, "Show or Hide the Old Text", "toggle_inline_diff");
        m.item(menu, "Revert Change", "revert_hunk");
        m.item(menu, "Who Changed This Line", "blame_line");
        m.separator(menu);
        m.item(menu, "Open Terminal Here", "open_terminal_here");
        gtk_widget_show_all(menu);
        tables = gtk_separator_menu_item_new();
        gtk_menu_shell_append(GTK_MENU_SHELL(menu), tables);
        GtkWidget *sub = m.submenu(menu, "CSV");
        m.table(sub);
        gtk_widget_show_all(gtk_menu_get_attach_widget(GTK_MENU(sub)));
        gtk_widget_show_all(sub);
        gtk_menu_attach_to_widget(GTK_MENU(menu), window, nullptr);
        g_object_set_data(G_OBJECT(tables), "item", gtk_menu_get_attach_widget(GTK_MENU(sub)));
    }
    TopItems top(menu);
    if (!address.empty()) {
        top.add("Open " + address, [this, address] { open_address(address); });
        top.rule();
    }
    if (word) {
        const std::string text = spell_target.word;
        top.add("Spelling Suggestions", nullptr);
        for (const auto &s : word->suggestions) top.add(s, [this, &v, s] { replace_misspelled(v, s); });
        if (!word->found) top.add("Show Them…", [this] { run_command("spelling_suggestions"); });
        else if (word->suggestions.empty()) top.add("None found", nullptr);
        top.add("Add \u201c" + text + "\u201d to Dictionary", [this, text] { accept_word(text, true); });
        top.add("Ignore \u201c" + text + "\u201d", [this, text] { accept_word(text, false); });
        top.rule();
    }
    // Not in text files that only look like a table: the main menu and the
    // palette have the commands for those.
    const bool table = v.buf && !v.buf->results && v.buf->lang == Language::Csv &&
                       (!v.buf->table_guessed || language_for(v.buf->path) == Language::Csv);
    gtk_widget_set_visible(tables, table);
    gtk_widget_set_visible(wrap, v.buf && !e.send(SCI_GETSELECTIONEMPTY) && !e.send(SCI_GETREADONLY) && wrap_column(*v.buf) > 0);
    gtk_widget_set_visible(GTK_WIDGET(g_object_get_data(G_OBJECT(tables), "item")), table);
    refresh_menu_keys();
    if (trace) std::fprintf(stderr, "menu top=%d%s%s\neditor menu%s\n", top.count, address.empty() ? "" : " ", address.c_str(), table ? " csv" : "");
    gtk_menu_popup_at_pointer(GTK_MENU(menu), event);
}

void Window::syntax_menu() {
    const Buffer *b = current().shown;
    if (!b || b->repl || b->results) return;
    static GtkWidget *menu = nullptr;
    if (!menu) {
        MenuBuilder m{this};
        menu = gtk_menu_new();
        m.syntaxes(menu);
        bar_menu(menu, mode_button);
    }
    update_menu_checks();
    if (trace) std::fprintf(stderr, "syntax menu\n");
    gtk_menu_popup_at_widget(GTK_MENU(menu), mode_button, GDK_GRAVITY_NORTH_EAST, GDK_GRAVITY_SOUTH_EAST, nullptr);
}

void Window::bar_menu(GtkWidget *menu, GtkWidget *item) {
    gtk_widget_show_all(menu);
    gtk_menu_attach_to_widget(GTK_MENU(menu), item, nullptr);
    unlight_once_closed(menu, item);
}

void Window::indent_menu() {
    static GtkWidget *menu = nullptr;
    if (!menu) {
        MenuBuilder m{this};
        menu = gtk_menu_new();
        m.indentation(menu);
        bar_menu(menu, indent_button);
    }
    update_menu_checks();
    if (trace) std::fprintf(stderr, "indentation menu\n");
    gtk_menu_popup_at_widget(GTK_MENU(menu), indent_button, GDK_GRAVITY_NORTH_EAST, GDK_GRAVITY_SOUTH_EAST, nullptr);
}

// Choosing one writes the file, so the first line says so.
void Window::encoding_menu() {
    static GtkWidget *menu = nullptr;
    if (!menu) {
        MenuBuilder m{this};
        menu = gtk_menu_new();
        auto *title = gtk_menu_item_new_with_label("Save with Encoding");
        gtk_widget_set_sensitive(title, false);
        gtk_menu_shell_append(GTK_MENU_SHELL(menu), title);
        m.separator(menu);
        m.encodings(menu);
        bar_menu(menu, encoding_button);
    }
    if (trace) std::fprintf(stderr, "encoding menu\n");
    gtk_menu_popup_at_widget(GTK_MENU(menu), encoding_button, GDK_GRAVITY_NORTH_EAST, GDK_GRAVITY_SOUTH_EAST, nullptr);
}

// Right-click in a REPL's text.
void Window::repl_menu(View &v, GdkEventButton *event) {
    static GtkWidget *menu = nullptr;
    if (!menu) {
        MenuBuilder m{this};
        menu = gtk_menu_new();
        m.item(menu, "Cut", "cut");
        m.item(menu, "Copy", "copy");
        m.item(menu, "Paste", "paste");
        m.item(menu, "Select All", "select_all");
        m.separator(menu);
        m.item(menu, "Clear Output", "repl_clear");
        m.item(menu, "Interrupt (Ctrl+C)", "python_interrupt");
        m.item(menu, "End Python Process", "python_kill");
        gtk_widget_show_all(menu);
        gtk_menu_attach_to_widget(GTK_MENU(menu), window, nullptr);
    }
    TopItems top(menu);
    if (const std::string address = address_at(v.edit, event); !address.empty()) {
        top.add("Open " + address, [this, address] { open_address(address); });
        top.rule();
    }
    refresh_menu_keys();
    if (trace) std::fprintf(stderr, "repl menu\n");
    gtk_menu_popup_at_pointer(GTK_MENU(menu), reinterpret_cast<GdkEvent *>(event));
}

// Right-click on a tab: the tab becomes active, then the chosen command runs
// on it. The menu is Sublime's, without the two for several selected tabs.
void Window::tab_menu(Group &g, int index, GdkEventButton *event) {
    select(g, index);
    static GtkWidget *menu = nullptr;
    if (!menu) {
        MenuBuilder m{this};
        menu = gtk_menu_new();
        m.item(menu, "Close Tab", "close_tab");
        m.item(menu, "Close Other Tabs", "close_other_tabs");
        m.separator(menu);
        m.item(menu, "Close Tabs to the Right", "close_to_right");
        m.item(menu, "Close Unmodified Tabs", "close_unmodified");
        m.item(menu, "Close Unmodified Tabs to the Right", "close_unmodified_to_right");
        m.item(menu, "Close Tabs with Deleted Files", "close_deleted_files");
        m.separator(menu);
        m.item(menu, "Split View", "clone_file_to_pane_right");
        m.item(menu, "Open Terminal Here", "open_terminal_here");
        m.separator(menu);
        m.item(menu, "New File", "new_file");
        m.item(menu, "Open File…", "open_file");
        gtk_widget_show_all(menu);
        gtk_menu_attach_to_widget(GTK_MENU(menu), window, nullptr);
    }
    refresh_menu_keys();
    if (trace) std::fprintf(stderr, "tab menu group=%d tab=%d\n", g.index, index);
    gtk_menu_popup_at_pointer(GTK_MENU(menu), reinterpret_cast<GdkEvent *>(event));
}

// Right-click on the empty part of a tab bar: View > Layout, for that pane.
void Window::pane_menu(Group &g, GdkEventButton *event) {
    focus_group(g.index);
    static GtkWidget *menu = nullptr;
    if (!menu) {
        MenuBuilder m{this};
        menu = gtk_menu_new();
        m.layouts(menu);
        gtk_widget_show_all(menu);
        gtk_menu_attach_to_widget(GTK_MENU(menu), window, nullptr);
    }
    refresh_menu_keys();
    if (trace) std::fprintf(stderr, "pane menu group=%d\n", g.index);
    gtk_menu_popup_at_pointer(GTK_MENU(menu), reinterpret_cast<GdkEvent *>(event));
}

}  // namespace stc
