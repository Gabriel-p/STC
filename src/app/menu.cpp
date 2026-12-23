// The menu behind the gear button, and the menus of a right click. Every item runs a command from
// commands.cpp and shows its current key binding.
#include "app/window.hpp"
#include "app/process.hpp"

#include <algorithm>
#include <cstdio>
#include <utility>

namespace stc {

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

    void themes(GtkWidget *menu) {
        Window *win = w;
        check(menu, "Dark (Mariana)", "theme_dark", [win] { return win->settings.theme != "light"; }, true);
        check(menu, "Light (Solarized)", "theme_light", [win] { return win->settings.theme == "light"; }, true);
    }

    void syntaxes(GtkWidget *menu) {
        for (const Language lang : {Language::Python, Language::LaTeX, Language::BibTeX, Language::Ini, Language::Markdown, Language::Rst,
                                    Language::Csv, Language::Plain}) {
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
        check(menu, "CPU and Memory in Side Bar", "toggle_monitor", [win] { return win->monitor_visible; });
        check(menu, "Minimap", "toggle_minimap", [win] { return win->minimap_visible; });
    }
};
}  // namespace

// Made in the idle time after the first frame, one submenu per pass, or all at
// once when the menu is opened before that.
void Window::build_menu() {
    main_menu = gtk_menu_new();
    gtk_widget_set_name(main_menu, "main-menu");
    gtk_menu_attach_to_widget(GTK_MENU(main_menu), gear, nullptr);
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
        GtkWidget *encoding = m.submenu(file, "Save with Encoding");
        m.item(encoding, "UTF-8", "encoding_utf_8");
        m.item(encoding, "UTF-8 with BOM", "encoding_utf_8_bom");
        m.item(encoding, "UTF-16 LE", "encoding_utf_16_le");
        m.item(encoding, "UTF-16 BE", "encoding_utf_16_be");
        m.item(encoding, "Western (Windows-1252)", "encoding_windows_1252");
        m.item(encoding, "Western (ISO-8859-1)", "encoding_iso_8859_1");
        m.item(encoding, "Western (ISO-8859-15)", "encoding_iso_8859_15");
        m.item(file, "Save All", "save_all");
        m.item(file, "Revert to Disk Version", "revert");
        m.item(file, "Compare with Disk Version", "compare_with_disk");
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

    });
    top("Selection", [](MenuBuilder &m, GtkWidget *selection) {
        m.item(selection, "Select All", "select_all", "Ctrl+A");
        m.item(selection, "Expand to Line", "select_line");
        m.separator(selection);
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
        m.separator(find);
        m.item(find, "Find in Files…", "find_in_files");
        m.item(find, "Next Result", "next_result");
        m.item(find, "Previous Result", "previous_result");
        m.item(find, "Cancel Find in Files", "cancel_search");

    });
    top("View", [](MenuBuilder &m, GtkWidget *view) {
        m.view_toggles(view);
        m.separator(view);
        m.layouts(m.submenu(view, "Layout"));
        m.separator(view);
        m.item(view, "Word Wrap", "toggle_wrap");
        m.item(view, "Zoom In", "zoom_in");
        m.item(view, "Zoom Out", "zoom_out");
        m.item(view, "Reset Zoom", "zoom_reset");
        m.syntaxes(m.submenu(view, "Syntax"));
        GtkWidget *indentation = m.submenu(view, "Indentation");
        m.item(indentation, "Indent Using Spaces", "indent_spaces");
        m.item(indentation, "Indent Using Tabs", "indent_tabs");
        m.item(indentation, "Tab Width: 2", "tab_width_2");
        m.item(indentation, "Tab Width: 4", "tab_width_4");
        m.item(indentation, "Tab Width: 8", "tab_width_8");
        GtkWidget *endings = m.submenu(view, "Line Endings");
        m.item(endings, "Unix (LF)", "line_endings_lf");
        m.item(endings, "Windows (CRLF)", "line_endings_crlf");

    });
    top("Goto", [](MenuBuilder &m, GtkWidget *go) {
        m.item(go, "Go to File…", "goto_anything");
        m.item(go, "Go to Symbol…", "goto_symbol");
        m.item(go, "Go to Line…", "goto_line");
        m.item(go, "Go to Definition", "goto_definition");
        m.item(go, "Find References", "find_references");
        m.separator(go);
        m.item(go, "Back", "jump_back");
        m.item(go, "Forward", "jump_forward");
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
        m.item(python, "New REPL", "python_repl");
        m.item(python, "Interrupt REPL", "python_interrupt");
        m.item(python, "Kill REPL", "python_kill");
        m.item(python, "Clear REPL Output", "repl_clear");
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
        m.table(m.submenu(tools, "CSV"));
        GtkWidget *latex = m.submenu(tools, "LaTeX");
        m.item(latex, "Build", "build");
        m.item(latex, "Cancel Build", "cancel_build");
        m.item(latex, "Show in PDF (SyncTeX)", "forward_search");
        m.item(latex, "Open PDF", "view_pdf");
        m.item(latex, "Next Build Problem", "next_build_problem");
        m.item(latex, "Previous Build Problem", "previous_build_problem");
        m.item(latex, "Show or Hide Build Output", "toggle_build_output");
        m.item(latex, "Open TeX Log", "open_build_log");
        m.separator(latex);
        m.item(latex, "Set Main Document", "set_main_document");
        m.item(latex, "Choose Engine", "choose_engine");
        m.item(latex, "Trust Project Build Configuration", "trust_latex_project");
        m.item(latex, "Set Up Inverse Search", "inverse_search_setup");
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
        m.themes(m.submenu(preferences, "Theme"));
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
    if (trace) std::fprintf(stderr, "about picture=%s\n", logo ? picture.c_str() : "theme");
    gtk_about_dialog_set_comments(about, ("A fast editor for Python and LaTeX.\n\n" + details).c_str());
    gtk_about_dialog_set_license_type(about, GTK_LICENSE_CUSTOM);
    gtk_about_dialog_set_license(about,
        "STC uses Scintilla 5.7.0 and selected Lexilla 5.6.0 lexers, Copyright 1998-2021 Neil Hodgson, "
        "under the Scintilla license (see THIRD_PARTY.txt).\n\n"
        "DejaVu Sans Mono 2.37, STC's default editor font, is Copyright 2003 Bitstream, Inc., with the DejaVu "
        "changes in the public domain, under its own free license (data/fonts/LICENSE.txt).\n\n"
        "The spelling dictionaries are from SCOWL (English), Copyright 2000-2011 Kevin Atkinson, and RLA-ES "
        "(Spanish), Copyright Santiago Bosio, under the MPL 1.1 (data/dictionaries/LICENSE.txt).\n\n"
        "The side bar's file icons are from FileIcons (github.com/braver/FileIcons), Copyright 2018 Koen Lageveen, "
        "under the MIT License (data/icons/LICENSE.txt).\n\n"
        "The colours for Markdown are from MarkdownEditing (github.com/SublimeText-Markdown/MarkdownEditing), "
        "under the MIT License (see THIRD_PARTY.txt).\n\n"
        "The light theme is Solarized Light (ethanschoonover.com/solarized), Copyright 2011 Ethan Schoonover, "
        "under the MIT License (see THIRD_PARTY.txt).\n\n"
        "The dark theme has the colours of Mariana, by Sublime HQ Pty Ltd and Dmitri Voronianski.\n\n"
        "Parts of STC are modelled on Sublime Text, Rainbow CSV (github.com/mechatroner/sublime_rainbow_csv), Origami "
        "(github.com/SublimeText/Origami), pythonREPL (github.com/Gabriel-p/pythonREPL), LSP and LSP-ruff "
        "(github.com/sublimelsp), fzf (github.com/junegunn/fzf) and the line comparison of git, by Davide Libenzi and "
        "others. See THIRD_PARTY.txt.");
    gtk_about_dialog_set_wrap_license(about, true);
    g_signal_connect(dialog, "response", G_CALLBACK(gtk_widget_destroy), nullptr);
    gtk_widget_show(dialog);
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

// Right-click in a file. Tables, and text that could be one, have the commands
// for tables there.
void Window::editor_menu(View &v, GdkEventButton *event) {
    static GtkWidget *menu = nullptr, *tables = nullptr, *spelled = nullptr;
    if (!menu) {
        MenuBuilder m{this};
        menu = gtk_menu_new();
        spelled = m.item(menu, "Spelling Suggestions…", "spelling_suggestions");
        m.item(menu, "Undo", "undo");
        m.item(menu, "Redo", "redo");
        m.separator(menu);
        m.item(menu, "Cut", "cut", "Ctrl+X");
        m.item(menu, "Copy", "copy", "Ctrl+C");
        m.item(menu, "Paste", "paste", "Ctrl+V");
        m.separator(menu);
        m.item(menu, "Select All", "select_all", "Ctrl+A");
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
    // The caret goes there, but selected text stays selected, as in Sublime.
    Editor &e = v.edit;
    if (e.send(SCI_GETSELECTIONEMPTY) && e.send(SCI_GETSELECTIONS) == 1)
        e.send(SCI_SETEMPTYSELECTION, e.send(SCI_POSITIONFROMPOINT, static_cast<uptr_t>(event->x), static_cast<sptr_t>(event->y)));
    gtk_widget_set_visible(spelled, misspelled_at(e, e.send(SCI_GETCURRENTPOS)).has_value());
    const bool table = v.buf && !v.buf->results && (v.buf->lang == Language::Csv || v.buf->lang == Language::Plain);
    gtk_widget_set_visible(tables, table);
    gtk_widget_set_visible(GTK_WIDGET(g_object_get_data(G_OBJECT(tables), "item")), table);
    refresh_menu_keys();
    if (trace) std::fprintf(stderr, "editor menu%s\n", table ? " csv" : "");
    gtk_menu_popup_at_pointer(GTK_MENU(menu), reinterpret_cast<GdkEvent *>(event));
}

void Window::syntax_menu() {
    const Buffer *b = current().shown;
    if (!b || b->repl || b->results) return;
    static GtkWidget *menu = nullptr;
    if (!menu) {
        MenuBuilder m{this};
        menu = gtk_menu_new();
        m.syntaxes(menu);
        gtk_widget_show_all(menu);
        gtk_menu_attach_to_widget(GTK_MENU(menu), mode_button, nullptr);
    }
    update_menu_checks();
    if (trace) std::fprintf(stderr, "syntax menu\n");
    gtk_menu_popup_at_widget(GTK_MENU(menu), mode_button, GDK_GRAVITY_NORTH_WEST, GDK_GRAVITY_SOUTH_WEST, nullptr);
}

// Right-click in a REPL's text.
void Window::repl_menu(GdkEventButton *event) {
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
        m.item(menu, "Interrupt", "python_interrupt");
        m.item(menu, "Kill REPL", "python_kill");
        gtk_widget_show_all(menu);
        gtk_menu_attach_to_widget(GTK_MENU(menu), window, nullptr);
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
