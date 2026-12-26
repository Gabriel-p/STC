// The Messages panel: what STC said at the bottom, where it goes away after some
// seconds, and what the language servers and LaTeX builds did.
#include "app/window.hpp"

#include <gdk/gdkkeysyms.h>

#include <algorithm>
#include <cstdio>

namespace stc {
namespace {
constexpr size_t kMost = 1000;
enum { kPlain, kTime, kFrom, kWrong };

std::string clock_of(gint64 when) {
    GDateTime *at = g_date_time_new_from_unix_local(when);
    char *text = at ? g_date_time_format(at, "%H:%M:%S") : nullptr;
    const std::string out = text ? text : "--:--:--";
    g_free(text);
    if (at) g_date_time_unref(at);
    return out;
}
}  // namespace

// Most messages do not say what they are, so their words tell.
bool sounds_wrong(const std::string &message) {
    if (message.starts_with("error: ") || message.starts_with("Build failed")) return true;
    for (const char *part : {"ould not ", " failed", " is not valid", "Unknown command", "was not saved", "were not saved", "not UTF-8", "did not answer", " times in three minutes"})
        if (message.find(part) != std::string::npos) return true;
    return false;
}

void Window::note(const std::string &from, const std::string &text, bool wrong) {
    if (text.empty()) return;
    const gint64 now = g_get_real_time() / G_USEC_PER_SEC;
    if (!notes.empty() && notes.back().from == from && notes.back().text == text) {
        ++notes.back().times;
        notes.back().when = now;
    } else {
        notes.push_back({now, from, text, wrong, 1});
        if (notes.size() > kMost) notes.pop_front();
    }
    if (trace) std::fprintf(stderr, "note%s [%s] %s\n", wrong ? " wrong" : "", from.c_str(), text.c_str());
    // Several often come together, and none while one types is in a hurry.
    if (!panel_showing(notes_box) || notes_timer) return;
    notes_timer = g_timeout_add_full(G_PRIORITY_LOW, 80, [](gpointer data) -> gboolean {
        auto *w = static_cast<Window *>(data);
        w->notes_timer = 0;
        w->fill_messages();
        return G_SOURCE_REMOVE;
    }, this, nullptr);
}

void Window::ensure_messages_panel() {
    if (notes_box) return;
    ensure_panel();
    notes_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    auto *header = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_set_name(header, "terminal-bar");
    auto *title = gtk_label_new("Messages");
    gtk_widget_set_margin_start(title, 4);
    gtk_box_pack_start(GTK_BOX(header), title, false, false, 0);
    auto button = [&](const char *text, const char *tip, void (*run)(GtkButton *, Window *)) {
        auto *b = gtk_button_new_with_label(text);
        gtk_widget_set_name(b, "terminal-button");
        gtk_widget_set_tooltip_text(b, tip);
        gtk_widget_set_focus_on_click(b, false);
        gtk_widget_set_valign(b, GTK_ALIGN_CENTER);
        g_signal_connect(b, "clicked", G_CALLBACK(run), this);
        gtk_box_pack_end(GTK_BOX(header), b, false, false, 0);
    };
    button("×", "Hide the messages", [](GtkButton *, Window *w) { w->show_messages(false); });
    button("Clear", "Empty the list", [](GtkButton *, Window *w) {
        w->notes.clear();
        w->fill_messages();
    });
    button("Copy All", "Copy the list, for a report of a problem", [](GtkButton *, Window *w) {
        const std::string all = w->notes_view->text();
        gtk_clipboard_set_text(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD), all.data(), static_cast<int>(all.size()));
    });
    gtk_box_pack_start(GTK_BOX(notes_box), header, false, false, 0);
    notes_view = std::make_unique<Editor>();
    Editor &e = *notes_view;
    e.send(SCI_SETUNDOCOLLECTION, 0);
    e.send(SCI_SETREADONLY, 1);
    g_signal_connect(e.widget, "key-press-event", callback([](GtkWidget *, GdkEventKey *ev, Window *w) -> gboolean {
        if (ev->keyval != GDK_KEY_Escape) return false;
        w->show_messages(false);
        return true;
    }), this);
    gtk_box_pack_start(GTK_BOX(notes_box), e.widget, true, true, 0);
    gtk_paned_pack2(GTK_PANED(panel_split), notes_box, true, true);
    if (trace) g_signal_connect(notes_box, "size-allocate", callback([](GtkWidget *box, GdkRectangle *a, Window *w) {
        int x = 0;
        gtk_widget_translate_coordinates(box, w->panel_split, 0, 0, &x, nullptr);
        std::fprintf(stderr, "messages at x=%d width=%d of %d\n", x, a->width, gtk_widget_get_allocated_width(w->panel_split));
    }), this);
}

void Window::fill_messages() {
    Editor &e = *notes_view;
    const sptr_t length = e.send(SCI_GETLENGTH), caret = e.send(SCI_GETCURRENTPOS), anchor = e.send(SCI_GETANCHOR), top = e.send(SCI_GETFIRSTVISIBLELINE);
    const bool follow = caret == length;
    std::string text, styles;
    auto add = [&](const std::string &part, int style) {
        text += part;
        styles.append(part.size(), static_cast<char>(style));
    };
    for (const Note &n : notes) {
        add(clock_of(n.when) + "  ", kTime);
        if (!n.from.empty()) add(n.from + "  ", kFrom);
        std::string said = n.text;
        std::replace(said.begin(), said.end(), '\n', ' ');
        add(said, n.wrong ? kWrong : kPlain);
        if (n.times > 1) add("  ×" + std::to_string(n.times), kTime);
        add("\n", kPlain);
    }
    if (!text.empty()) text.pop_back(), styles.pop_back();
    style_output(e);
    const theme::Palette &t = theme::now;
    for (const auto &[style, colour] : {std::pair(int(kTime), t.faint), {int(kFrom), t.link}, {int(kWrong), t.problem}})
        e.send(SCI_STYLESETFORE, style, static_cast<sptr_t>((colour & 255) << 16 | (colour & 0xff00) | colour >> 16));
    e.send(SCI_SETWRAPMODE, SC_WRAP_WORD);
    e.send(SCI_SETWRAPINDENTMODE, SC_WRAPINDENT_FIXED);
    e.send(SCI_SETWRAPSTARTINDENT, 10);
    e.send(SCI_SETREADONLY, 0);
    e.send(SCI_SETTEXT, 0, text);
    e.send(SCI_STARTSTYLING, 0);
    e.send(SCI_SETSTYLINGEX, styles.size(), reinterpret_cast<sptr_t>(styles.data()));
    e.send(SCI_SETREADONLY, 1);
    if (follow) {
        e.send(SCI_GOTOPOS, e.send(SCI_GETLENGTH));
    } else {
        e.send(SCI_SETSEL, anchor, caret);
        e.send(SCI_SETFIRSTVISIBLELINE, top);
    }
    if (trace) std::fprintf(stderr, "messages lines=%zu\n", notes.size());
}

void Window::show_messages(bool visible) {
    if (!visible) return show_panel(notes_box, false);
    ensure_messages_panel();
    // Showing them keeps the keyboard where it was.
    GtkWidget *had = gtk_window_get_focus(GTK_WINDOW(window));
    fill_messages();
    show_panel(notes_box, true);
    notes_view->send(SCI_GOTOPOS, notes_view->send(SCI_GETLENGTH));
    gtk_widget_grab_focus(had && gtk_widget_get_mapped(had) ? had : current().view->edit.widget);
}

}  // namespace stc
