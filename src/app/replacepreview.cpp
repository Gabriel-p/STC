// What Replace in Find in Files is about to change, with a mark for each file.
#include "app/window.hpp"
#include "theme.hpp"

#include <algorithm>
#include <cstdio>
#include <utility>

namespace stc {
namespace {
enum Column { kChosen, kPath, kCount, kColumns };
constexpr size_t kMostLines = 500;    // Of one file.
constexpr size_t kMostInOne = 100;    // Matches in lines that become one.
constexpr size_t kMostLetters = 200;  // Of one match, or of what it becomes.

// Text to show: what has no picture of its own gets one. Tabs only as asked, as
// they are part of the indentation too.
std::string visible(std::string_view text, bool tabs, size_t most = SIZE_MAX) {
    std::string out;
    size_t letters = 0;
    for (const char *p = text.data(), *end = p + text.size(); p < end; ++letters) {
        if (letters == most) return out + "…";
        const gunichar c = g_utf8_get_char_validated(p, end - p);
        const bool valid = c != static_cast<gunichar>(-1) && c != static_cast<gunichar>(-2) && c;
        const char *next = valid ? g_utf8_next_char(p) : p + 1;
        if (!valid) out += *p ? "�" : "␀";
        else if (c < 32 && (c != '\t' || tabs)) out += c == '\n' ? "⏎" : c == '\t' ? "⇥" : "\xe2\x90" + std::string(1, static_cast<char>(0x80 + c));  // ␁ to ␟
        else out.append(p, next);
        p = next;
    }
    return out;
}

struct Choice {
    Window *win = nullptr;
    const std::vector<SearchFile> *files = nullptr;
    std::vector<bool> chosen;
    GtkWidget *dialog = nullptr, *heading = nullptr, *all = nullptr, *tree = nullptr, *text = nullptr;
    GtkListStore *store = nullptr;
    int shown = -1;
    bool busy = false;  // The box for all files is being set, not pressed.

    void count();
    void set(int row, bool on);
    void show(int row);
    void toggle_selected();
};

// The heading, the button and the box for all files go with the marks.
void Choice::count() {
    size_t matches = 0, some = 0;
    for (size_t i = 0; i < chosen.size(); ++i)
        if (chosen[i]) ++some, matches += (*files)[i].matches;
    const std::string text = some ? "Replace " + plural(matches, "match") + " in " + plural(some, "file") + "?" : "No file is chosen";
    char *markup = g_markup_printf_escaped("<big><b>%s</b></big>", text.c_str());
    gtk_label_set_markup(GTK_LABEL(heading), markup);
    g_free(markup);
    gtk_dialog_set_response_sensitive(GTK_DIALOG(dialog), 1, some);
    busy = true;
    gtk_toggle_button_set_inconsistent(GTK_TOGGLE_BUTTON(all), some && some < chosen.size());
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(all), some == chosen.size());
    busy = false;
    if (win->trace) std::fprintf(stderr, "replace chosen files=%zu matches=%zu\n", some, matches);
}

void Choice::set(int row, bool on) {
    GtkTreeIter it;
    if (!gtk_tree_model_iter_nth_child(GTK_TREE_MODEL(store), &it, nullptr, row)) return;
    chosen[static_cast<size_t>(row)] = on;
    gtk_list_store_set(store, &it, kChosen, on, -1);
}

// All selected files become the opposite of the one with the focus.
void Choice::toggle_selected() {
    GtkTreePath *at = nullptr;
    gtk_tree_view_get_cursor(GTK_TREE_VIEW(tree), &at, nullptr);
    if (!at) return;
    const bool on = !chosen[static_cast<size_t>(gtk_tree_path_get_indices(at)[0])];
    gtk_tree_path_free(at);
    GList *rows = gtk_tree_selection_get_selected_rows(gtk_tree_view_get_selection(GTK_TREE_VIEW(tree)), nullptr);
    for (GList *row = rows; row; row = row->next) set(gtk_tree_path_get_indices(static_cast<GtkTreePath *>(row->data))[0], on);
    g_list_free_full(rows, [](gpointer p) { gtk_tree_path_free(static_cast<GtkTreePath *>(p)); });
    count();
}

// The lines of one file, each as it is and as it will be.
void Choice::show(int row) {
    if (row == shown) return;
    shown = row;
    const SearchFile &file = (*files)[static_cast<size_t>(row)];
    GtkTextBuffer *buffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(text));
    gtk_text_buffer_set_text(buffer, "", 0);
    const auto put = [&](const std::string &part, const char *tag, const char *also = nullptr) {
        GtkTextIter end;
        gtk_text_buffer_get_end_iter(buffer, &end);
        gtk_text_buffer_insert_with_tags_by_name(buffer, &end, part.data(), static_cast<int>(part.size()), tag, also, nullptr);
    };
    struct Part {
        std::string text;
        bool marked;
    };
    size_t lines = 0, matches = 0;
    int64_t above = -1;
    for (size_t i = 0; i < file.lines.size(); ++i) {
        const SearchLine &line = file.lines[i];
        if (lines == kMostLines) break;
        if (above >= 0 && line.line > above + 1) put("\n", "plain");
        above = std::max(line.line, line.last);
        char number[32];
        std::snprintf(number, sizeof number, "%6u  ", line.line + 1);
        if (line.matches.empty()) {  // Of the context.
            put(number, "dim");
            put("  " + visible(line.text, false) + "\n", "dim");
            continue;
        }
        ++lines;
        std::vector<Part> old, now;
        const auto both = [&](size_t from, size_t to) {
            const std::string part = visible(std::string_view(line.text).substr(from, to - from), false);
            old.push_back({part, false});
            now.push_back({part, false});
        };
        size_t at = 0, hidden = 0;
        if (line.shown_from) old.push_back({"…", false}), now.push_back({"…", false});
        for (const auto &m : line.matches) {
            const size_t from = m.column - std::min(m.column, line.shown_from);
            if (m.column < line.shown_from || from < at || from >= line.text.size()) {
                ++hidden;
                continue;
            }
            both(at, from);
            old.push_back({visible(m.text, true, kMostLetters), true});
            now.push_back({visible(m.replacement, true, kMostLetters), true});
            at = std::min(line.text.size(), from + m.length);
        }
        if (line.last > line.line) {
            // All the lines that change, as one: what is between the matches comes with them.
            old.clear(), now.clear();
            if (line.shown_from) old.push_back({"…", false}), now.push_back({"…", false});
            both(0, line.matches.front().column - std::min(line.matches.front().column, line.shown_from));
            size_t seen = hidden = 0;
            for (size_t k = i; k < file.lines.size() && file.lines[k].line <= line.last; i = k++) {
                if (k > i && !file.lines[k].joined) continue;  // Of the context.
                for (const auto &m : file.lines[k].matches) {
                    ++matches;
                    if (++seen > kMostInOne) {
                        ++hidden;
                        continue;
                    }
                    old.push_back({visible(m.text, true, kMostLetters), true});
                    now.push_back({visible(m.replacement, true, kMostLetters), true});
                    const std::string after = visible(m.after, false);
                    old.push_back({after, false});
                    now.push_back({after, false});
                }
            }
        } else {
            both(at, line.text.size());
            matches += line.matches.size();
        }
        put(number, "dim");
        put("− ", "old");
        for (const Part &part : old) put(part.text, "old", part.marked ? "cut" : nullptr);
        put("\n        ", "dim");
        put("+ ", "new");
        for (const Part &part : now) put(part.text, "new", part.marked ? "put" : nullptr);
        if (hidden) put("  · " + plural(hidden, "more match") + " in " + (line.last > line.line ? "these lines" : "this long line"), "dim");
        put("\n", "plain");
    }
    if (matches < file.matches) put("\n        " + plural(file.matches - matches, "more match") + " in this file\n", "dim");
    GtkTextIter start;
    gtk_text_buffer_get_start_iter(buffer, &start);
    gtk_text_buffer_place_cursor(buffer, &start);
    gtk_text_view_scroll_to_iter(GTK_TEXT_VIEW(text), &start, 0, true, 0, 0);
    if (win->trace) std::fprintf(stderr, "replace preview %s lines=%zu\n", file.path.c_str(), lines);
}

GtkWidget *scrolled(GtkWidget *child) {
    auto *box = gtk_scrolled_window_new(nullptr, nullptr);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(box), GTK_SHADOW_IN);
    gtk_scrolled_window_set_overlay_scrolling(GTK_SCROLLED_WINDOW(box), false);
    gtk_container_add(GTK_CONTAINER(box), child);
    return box;
}
}  // namespace

bool Window::choose_replacements(const std::string &notes) {
    Choice p;
    p.win = this;
    p.files = &search_found;
    size_t total = 0;
    for (const auto &file : search_found) {
        p.chosen.push_back(!replace_left_out.contains(file.path));
        total += file.matches;
    }
    if (trace) std::fprintf(stderr, "dialog Replace %s in %s?\n", plural(total, "match").c_str(), plural(search_found.size(), "file").c_str());
    dialog_open = true;
    p.dialog = gtk_dialog_new_with_buttons("Replace in Files", GTK_WINDOW(window), GTK_DIALOG_MODAL, "_Cancel", 0, "_Replace", 1, nullptr);
    gtk_dialog_set_default_response(GTK_DIALOG(p.dialog), 0);
    int width = 0, height = 0;
    gtk_window_get_size(GTK_WINDOW(window), &width, &height);
    gtk_window_set_default_size(GTK_WINDOW(p.dialog), std::clamp(width - 60, 480, 1000), std::clamp(height - 80, 400, 800));
    auto *box = gtk_dialog_get_content_area(GTK_DIALOG(p.dialog));
    gtk_container_set_border_width(GTK_CONTAINER(box), 12);
    gtk_box_set_spacing(GTK_BOX(box), 8);
    const auto label = [&](const std::string &text) {
        auto *l = gtk_label_new(text.c_str());
        gtk_label_set_xalign(GTK_LABEL(l), 0);
        gtk_label_set_line_wrap(GTK_LABEL(l), true);
        gtk_label_set_max_width_chars(GTK_LABEL(l), 60);
        gtk_box_pack_start(GTK_BOX(box), l, false, false, 0);
        return l;
    };
    p.heading = label("");
    label(notes + "Each file opens with the changes unsaved, so you can review them and save (File: Save All). Matches whose text changed since the search are skipped.");
    p.all = gtk_check_button_new_with_mnemonic("_All files");
    gtk_widget_set_halign(p.all, GTK_ALIGN_START);
    gtk_box_pack_start(GTK_BOX(box), p.all, false, false, 0);

    // The files.
    p.store = gtk_list_store_new(kColumns, G_TYPE_BOOLEAN, G_TYPE_STRING, G_TYPE_STRING);
    for (size_t i = 0; i < search_found.size(); ++i) {
        const SearchFile &file = search_found[i];
        // With several folders each path begins with the name of its own.
        std::string shown = file.path.starts_with("/") ? display_path(file.path)
                                                      : more_folders.empty() ? file.path : (project_root.filename() / file.path).string();
        shown = visible(shown, true);
        const size_t name = shown.rfind('/') + 1;  // 0 without any.
        char *markup = g_markup_printf_escaped("<span foreground=\"%s\">%s</span>%s%s", theme::Hex(theme::now.grey).text, shown.substr(0, name).c_str(),
                                               shown.substr(name).c_str(), file.buffer ? " (unsaved)" : "");
        gtk_list_store_insert_with_values(p.store, nullptr, -1, kChosen, gboolean(p.chosen[i]), kPath, markup, kCount, grouped(file.matches).c_str(), -1);
        g_free(markup);
    }
    p.tree = gtk_tree_view_new_with_model(GTK_TREE_MODEL(p.store));
    g_object_unref(p.store);
    gtk_widget_set_name(p.tree, "replace-files");
    auto *tree = GTK_TREE_VIEW(p.tree);
    gtk_tree_view_set_headers_visible(tree, false);
    gtk_tree_view_set_enable_search(tree, false);  // Space is for the marks.
    gtk_tree_selection_set_mode(gtk_tree_view_get_selection(tree), GTK_SELECTION_MULTIPLE);
    auto *check = gtk_cell_renderer_toggle_new();
    g_signal_connect(check, "toggled", callback([](GtkCellRendererToggle *, const char *path, Choice *v) {
        const int row = std::atoi(path);
        v->set(row, !v->chosen[static_cast<size_t>(row)]);
        v->count();
    }), &p);
    const auto column = [&](GtkCellRenderer *cell, const char *property, int from, int size) {
        auto *c = gtk_tree_view_column_new_with_attributes("", cell, property, from, nullptr);
        gtk_tree_view_column_set_sizing(c, GTK_TREE_VIEW_COLUMN_FIXED);
        if (size) gtk_tree_view_column_set_fixed_width(c, size);
        else gtk_tree_view_column_set_expand(c, true);
        gtk_tree_view_append_column(tree, c);
    };
    column(check, "active", kChosen, 34);
    auto *path = gtk_cell_renderer_text_new();
    g_object_set(path, "ellipsize", PANGO_ELLIPSIZE_START, nullptr);
    column(path, "markup", kPath, 0);
    auto *many = gtk_cell_renderer_text_new();
    g_object_set(many, "xalign", 1.0, "xpad", 10, "foreground", theme::Hex(theme::now.grey).text, nullptr);
    column(many, "text", kCount, 80);
    gtk_tree_view_set_fixed_height_mode(tree, true);
    g_signal_connect(p.tree, "cursor-changed", callback([](GtkTreeView *view, Choice *v) {
        GtkTreePath *at = nullptr;
        gtk_tree_view_get_cursor(view, &at, nullptr);
        if (at) v->show(gtk_tree_path_get_indices(at)[0]);
        gtk_tree_path_free(at);
    }), &p);
    g_signal_connect(p.tree, "key-press-event", callback([](GtkWidget *, GdkEventKey *ev, Choice *v) -> gboolean {
        if (ev->keyval != GDK_KEY_space || ev->state & gtk_accelerator_get_default_mod_mask()) return false;
        v->toggle_selected();
        return true;
    }), &p);
    g_signal_connect(p.all, "toggled", callback([](GtkToggleButton *, Choice *v) {
        if (v->busy) return;
        // From some of them, it takes all.
        const bool on = std::find(v->chosen.begin(), v->chosen.end(), false) != v->chosen.end();
        for (int row = 0; row < static_cast<int>(v->chosen.size()); ++row)
            if (v->chosen[static_cast<size_t>(row)] != on) v->set(row, on);
        v->count();
    }), &p);

    // What becomes of the one with the focus.
    p.text = gtk_text_view_new();
    gtk_widget_set_name(p.text, "replace-text");
    auto *view = GTK_TEXT_VIEW(p.text);
    gtk_text_view_set_editable(view, false);
    gtk_text_view_set_cursor_visible(view, false);
    gtk_text_view_set_accepts_tab(view, false);
    gtk_text_view_set_left_margin(view, 6);
    gtk_text_view_set_top_margin(view, 4);
    GtkTextBuffer *buffer = gtk_text_view_get_buffer(view);
    const Look &look = settings.get(Language::Plain).look;
    const theme::Page &page = theme::now.page;
    const auto tag = [&](const char *name, unsigned ink, std::optional<unsigned> back = {}) {
        GtkTextTag *t = gtk_text_buffer_create_tag(buffer, name, "family", look.font.c_str(), "size-points", double(look.size), "foreground", theme::Hex(ink).text, nullptr);
        if (back) g_object_set(t, "background", theme::Hex(*back).text, nullptr);
    };
    // A long line goes on below its own text, after the number and the sign.
    PangoLayout *ten = gtk_widget_create_pango_layout(p.text, "0000000000");
    PangoFontDescription *font = pango_font_description_from_string((look.font + " " + std::to_string(look.size)).c_str());
    pango_layout_set_font_description(ten, font);
    int indent = 0;
    pango_layout_get_pixel_size(ten, &indent, nullptr);
    pango_font_description_free(font);
    g_object_unref(ten);
    gtk_text_view_set_indent(view, -indent);
    gtk_text_view_set_wrap_mode(view, GTK_WRAP_WORD_CHAR);
    tag("plain", page.text);
    tag("dim", page.numbers);
    tag("old", theme::mixed(page.text, theme::now.red, 0.45));
    tag("new", theme::mixed(page.text, theme::now.green, 0.45));
    tag("cut", page.text, theme::mixed(page.back, theme::now.red, 0.45));
    tag("put", page.text, theme::mixed(page.back, theme::now.green, 0.4));

    auto *parts = gtk_paned_new(GTK_ORIENTATION_VERTICAL);
    gtk_paned_pack1(GTK_PANED(parts), scrolled(p.tree), true, false);
    gtk_paned_pack2(GTK_PANED(parts), scrolled(p.text), true, false);
    gtk_box_pack_start(GTK_BOX(box), parts, true, true, 0);
    p.count();
    gtk_widget_show_all(box);
    GtkTreePath *first = gtk_tree_path_new_first();
    gtk_tree_view_set_cursor(tree, first, nullptr, false);
    gtk_tree_path_free(first);
    gtk_widget_grab_focus(p.tree);
    const int answer = gtk_dialog_run(GTK_DIALOG(p.dialog));
    gtk_widget_destroy(p.dialog);
    dialog_open = false;
    if (trace) std::fprintf(stderr, "answer %d\n", std::max(0, answer));
    if (closed) return false;
    gtk_widget_grab_focus(current().view->edit.widget);
    // Kept for the next time, as the question may be cancelled to look at something.
    replace_left_out.clear();
    for (size_t i = 0; i < p.chosen.size(); ++i)
        if (!p.chosen[i]) replace_left_out.insert(search_found[i].path);
    return answer == 1;
}

}  // namespace stc
