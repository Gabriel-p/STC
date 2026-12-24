// The lines, words and characters of the file shown, at the bottom.
#include "app/window.hpp"

#include <algorithm>
#include <cstdio>

namespace stc {
namespace {
// Counted at once up to here, about 0.1 ms, and else in parts while nobody types.
constexpr sptr_t kAtOnce = 256 << 10, kPart = 4 << 20;

std::string many(size_t n, const char *what) { return std::to_string(n) + " " + what + (n == 1 ? "" : "s"); }

// Adds [from, to) without moving the gap that Scintilla keeps where one types.
void add_range(const Editor &e, sptr_t from, sptr_t to, TextCount &into) {
    const sptr_t gap = std::clamp<sptr_t>(e.send(SCI_GETGAPPOSITION), from, to);
    for (const auto &[start, end] : {std::pair(from, gap), std::pair(gap, to)})
        if (end > start)
            into.add({reinterpret_cast<const char *>(e.send(SCI_GETRANGEPOINTER, static_cast<uptr_t>(start), end - start)), static_cast<size_t>(end - start)});
}
}  // namespace

// Also shows the bar before the caret's place. A message takes the place of the
// counts, for as long as it is there.
void Window::show_counts() {
    if (closed) return;
    Buffer *b = current().shown;
    if (!message_shown) {
        std::string text;
        if (b) {
            if (b->counted != b->revision || b->counted_doc != b->doc) count_text(b);
            // Until a large file is counted: its lines, and the rest as it was before the last change.
            text = many(static_cast<size_t>(current().view->edit.send(SCI_GETLINECOUNT)), "Line");
            if (b->counted != SIZE_MAX) text += ", " + many(b->words, "Word") + ", " + many(b->chars, "Char");
        }
        // In a narrow window what the language tools say is shortened before this is.
        set_shrinking(status, text, 16);
    }
    gtk_widget_set_visible(place_rule, *gtk_label_get_text(GTK_LABEL(status)) && *gtk_label_get_text(GTK_LABEL(position)));
    if (trace) {
        static std::string last;
        const std::string now = std::string(gtk_label_get_text(GTK_LABEL(status))) + " | " + gtk_label_get_text(GTK_LABEL(position));
        if (now != last) std::fprintf(stderr, "bottom %s\n", now.c_str());
        last = now;
    }
}

void Window::count_text(Buffer *b) {
    const Editor &e = current().view->edit;
    const sptr_t length = e.send(SCI_GETLENGTH);
    if (length <= kAtOnce) {
        TextCount all;
        add_range(e, 0, length, all);
        b->words = all.words;
        b->chars = all.chars;
        b->counted = b->revision;
        b->counted_doc = b->doc;
        return;
    }
    if (count_timer) return;
    count_timer = g_timeout_add_full(G_PRIORITY_LOW, 60, [](gpointer data) -> gboolean {
        auto *w = static_cast<Window *>(data);
        if (w->typing_recently() || w->count_part()) return G_SOURCE_CONTINUE;
        w->count_timer = 0;
        return G_SOURCE_REMOVE;
    }, this, nullptr);
}

// The next part of a large file. False when there is nothing left to count.
bool Window::count_part() {
    Buffer *b = current().shown;
    if (!b || (b->counted == b->revision && b->counted_doc == b->doc)) return false;
    Counting &c = counting;
    if (c.serial != b->serial || c.revision != b->revision || c.doc != b->doc) c = {b->serial, b->revision, b->doc, 0, {}};
    const Editor &e = current().view->edit;
    const sptr_t length = e.send(SCI_GETLENGTH);
    // Several parts each time, while they take little.
    for (const gint64 began = g_get_monotonic_time(); c.at < length && g_get_monotonic_time() - began < 4000;) {
        const sptr_t end = std::min(length, c.at + kPart);
        add_range(e, c.at, end, c.so_far);
        c.at = end;
    }
    if (c.at < length) return true;
    b->words = c.so_far.words;
    b->chars = c.so_far.chars;
    b->counted = c.revision;
    b->counted_doc = c.doc;
    c = {};
    if (trace) std::fprintf(stderr, "counted words=%zu chars=%zu\n", b->words, b->chars);
    show_counts();
    return false;
}

}  // namespace stc
