// What was looked for lately, in the fields of the find bar and of Find in
// Files, as in Sublime Text: Up and Down go through it, and the arrow in a field
// lists it. Both bars share it, and so do all windows.
#include "app/window.hpp"

#include <gdk/gdkkeysyms.h>
#include <glib/gstdio.h>

#include <algorithm>
#include <cstdio>

namespace stc {
namespace {
constexpr size_t kMost = 20, kLongest = 4096;
constexpr guint kRestMs = 800;  // Without typing, and the find bar's text is a search.
constexpr const char *kNames[] = {"find", "replace", "where"};

// The newest is first.
struct Lists {
    std::vector<std::string> of[3];
    bool read = false;
};

Lists &lists() {
    static Lists all;
    return all;
}

void read_lists(const fs::path &file) {
    if (std::exchange(lists().read, true)) return;
    GKeyFile *key = g_key_file_new();
    if (g_key_file_load_from_file(key, file.c_str(), G_KEY_FILE_NONE, nullptr))
        for (size_t i = 0; i < std::size(kNames); ++i) {
            gsize n = 0;
            char **texts = g_key_file_get_string_list(key, "searches", kNames[i], &n, nullptr);
            for (gsize k = 0; k < n && k < kMost; ++k)
                if (*texts[k]) lists().of[i].emplace_back(texts[k]);
            g_strfreev(texts);
        }
    g_key_file_free(key);
}

// Only the user can read it. A list that cannot be written is still there until STC quits.
void write_lists(const fs::path &file) {
    GKeyFile *key = g_key_file_new();
    for (size_t i = 0; i < std::size(kNames); ++i) {
        std::vector<const char *> texts;
        for (const auto &t : lists().of[i]) texts.push_back(t.c_str());
        if (!texts.empty()) g_key_file_set_string_list(key, "searches", kNames[i], texts.data(), texts.size());
    }
    gsize size = 0;
    char *data = g_key_file_to_data(key, &size, nullptr);
    std::error_code ec;
    fs::create_directories(file.parent_path(), ec);
    // Without waiting for the disk, as this goes along with a search.
    g_file_set_contents_full(file.c_str(), data, static_cast<gssize>(size), G_FILE_SET_CONTENTS_NONE, 0600, nullptr);
    g_free(data);
    g_key_file_free(key);
}
}  // namespace

void Window::add_searched(GtkWidget *entry, Searched kind) {
    read_lists(state_dir / "searches.ini");
    searched_fields[entry].kind = kind;
    gtk_entry_set_icon_from_icon_name(GTK_ENTRY(entry), GTK_ENTRY_ICON_SECONDARY, "pan-down-symbolic");
    gtk_entry_set_icon_tooltip_text(GTK_ENTRY(entry), GTK_ENTRY_ICON_SECONDARY, "The last ones  ·  Up and Down");
    g_signal_connect(entry, "icon-press", callback([](GtkWidget *entry, int, GdkEvent *event, Window *w) { w->searched_menu(entry, event); }), this);
    // What is typed is not one of the list any more.
    g_signal_connect(entry, "changed", callback([](GtkWidget *entry, Window *w) {
        if (!w->searched_moves) w->searched_fields[entry].at = -1;
        if (entry == w->find_entry) w->rest_searched();
    }), this);
}

// The find bar searches while its text is typed, so there may be no Enter.
void Window::rest_searched() {
    if (searched_timer) g_source_remove(std::exchange(searched_timer, 0));
    if (searched_moves) return;
    searched_timer = g_timeout_add(kRestMs, [](gpointer data) -> gboolean {
        auto *w = static_cast<Window *>(data);
        w->searched_timer = 0;
        if (w->find_showing() && g_utf8_strlen(gtk_entry_get_text(GTK_ENTRY(w->find_entry)), -1) > 1) w->keep_searched(w->find_entry, true);
        return G_SOURCE_REMOVE;
    }, this);
}

void Window::set_searched(GtkWidget *entry, const std::string &text) {
    searched_moves = true;
    gtk_entry_set_text(GTK_ENTRY(entry), text.c_str());
    searched_moves = false;
    gtk_editable_set_position(GTK_EDITABLE(entry), -1);
    if (trace) std::fprintf(stderr, "searched [%s]\n", text.c_str());
}

// Up and Down without other keys. They never leave the field.
bool Window::searched_key(GtkWidget *entry, const GdkEventKey *event) {
    const bool up = event->keyval == GDK_KEY_Up || event->keyval == GDK_KEY_KP_Up;
    if ((!up && event->keyval != GDK_KEY_Down && event->keyval != GDK_KEY_KP_Down) || (event->state & gtk_accelerator_get_default_mod_mask())) return false;
    SearchedField &field = searched_fields[entry];
    const auto &list = lists().of[static_cast<size_t>(field.kind)];
    const std::string now = gtk_entry_get_text(GTK_ENTRY(entry));
    const int size = static_cast<int>(list.size());
    int at = std::min(field.at, size - 1);
    if (up) {
        if (at < 0) field.typed = now;
        do ++at;
        while (at < size && list[static_cast<size_t>(at)] == now);  // The one that is there already.
        if (at >= size) return true;
    } else {
        if (at < 0) return true;
        --at;
    }
    field.at = at;
    set_searched(entry, at < 0 ? field.typed : list[static_cast<size_t>(at)]);
    return true;
}

// Once it was looked for, not with each letter. If it goes on from a text that
// was only kept as the typing rested, it takes its place.
void Window::keep_searched(GtkWidget *entry, bool rests) {
    if (!entry) return;
    if (entry == find_entry && searched_timer) g_source_remove(std::exchange(searched_timer, 0));
    SearchedField &field = searched_fields[entry];
    field.at = -1;
    const std::string text = gtk_entry_get_text(GTK_ENTRY(entry));
    auto &list = lists().of[static_cast<size_t>(field.kind)];
    if (text.empty() || text.size() > kLongest) return;
    const std::string before = std::exchange(field.rested, rests ? text : "");
    if (!list.empty() && list.front() == text) return;
    if (!before.empty() && !list.empty() && list.front() == before && (text.starts_with(before) || before.starts_with(text))) list.erase(list.begin());
    std::erase(list, text);
    list.insert(list.begin(), text);
    if (list.size() > kMost) list.resize(kMost);
    write_lists(state_dir / "searches.ini");
}

void Window::searched_menu(GtkWidget *entry, const GdkEvent *event) {
    gtk_widget_grab_focus(entry);
    if (entry == find_entry) keep_searched(entry);
    auto &list = lists().of[static_cast<size_t>(searched_fields[entry].kind)];
    auto *menu = gtk_menu_new();
    gtk_menu_attach_to_widget(GTK_MENU(menu), entry, nullptr);
    const auto item = [&](const std::string &title, bool usable, std::function<void()> run) {
        auto *i = gtk_menu_item_new_with_label(title.c_str());
        auto *label = GTK_LABEL(gtk_bin_get_child(GTK_BIN(i)));
        gtk_label_set_ellipsize(label, PANGO_ELLIPSIZE_END);
        gtk_label_set_max_width_chars(label, 60);
        gtk_widget_set_sensitive(i, usable);
        g_signal_connect_data(i, "activate", callback([](GtkMenuItem *, std::function<void()> *f) { (*f)(); }),
                              new std::function<void()>(std::move(run)),
                              [](gpointer d, GClosure *) { delete static_cast<std::function<void()> *>(d); }, GConnectFlags(0));
        gtk_menu_shell_append(GTK_MENU_SHELL(menu), i);
    };
    for (const auto &text : list) item(text, true, [this, entry, text] { set_searched(entry, text); });
    if (list.empty()) item("Nothing yet", false, [] {});
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), gtk_separator_menu_item_new());
    item("Clear This List", !list.empty(), [this, entry, &list] {
        list.clear();
        searched_fields[entry].at = -1;
        write_lists(state_dir / "searches.ini");
    });
    gtk_widget_show_all(menu);
    destroy_once_closed(menu);
    if (trace) std::fprintf(stderr, "searched menu items=%zu\n", list.size());
    gtk_menu_popup_at_widget(GTK_MENU(menu), entry, GDK_GRAVITY_NORTH_EAST, GDK_GRAVITY_SOUTH_EAST, event);
}

}  // namespace stc
