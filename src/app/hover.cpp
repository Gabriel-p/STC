// The window that appears over a name in Python code: its definition and
// arguments, its documentation, and links to where it is defined and used.
#include "app/window.hpp"
#include "io/encoding.hpp"
#include "editor/highlight.hpp"
#include "tools/pydef.hpp"
#include "theme.hpp"

#include <SciLexer.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>

namespace stc {
namespace {
constexpr int kWidth = 640, kHeight = 300;  // The scrolled part, at most.
constexpr size_t kSourceFiles = 30000;      // Python files read to find a definition by name.

bool python_name(char c) { return g_ascii_isalnum(c) || c == '_' || (c & 0x80); }
}  // namespace

// Pango markup with the colours the editor gives this code.
std::string Window::python_markup(const std::string &code) {
    const sptr_t doc = util.send(SCI_CREATEDOCUMENT, 0, SC_DOCUMENTOPTION_DEFAULT);
    Buffer *outer = std::exchange(util_buffer, nullptr);
    util.send(SCI_SETDOCPOINTER, 0, doc);
    util.setup_document(Language::Python, true, SC_EOL_LF, 4, true);
    util.send(SCI_SETTEXT, 0, code);
    util.send(SCI_COLOURISE, 0, -1);
    std::string out;
    Editor &shown = current().view->edit;  // Carries the colours.
    for (size_t i = 0; i < code.size();) {
        const auto style = util.send(SCI_GETSTYLEINDEXAT, i);
        size_t j = i + 1;
        while (j < code.size() && util.send(SCI_GETSTYLEINDEXAT, j) == style) ++j;
        const auto bgr = static_cast<unsigned>(shown.send(SCI_STYLEGETFORE, style));
        const theme::Hex shade((bgr & 0xff) << 16 | (bgr & 0xff00) | ((bgr >> 16) & 0xff));
        out += std::string("<span foreground=\"") + shade.text + "\"";
        if (shown.send(SCI_STYLEGETITALIC, style)) out += " style=\"italic\"";
        out += ">" + escape_markup(std::string_view(code).substr(i, j - i)) + "</span>";
        i = j;
    }
    util.send(SCI_SETDOCPOINTER, 0, outer ? outer->doc : blank);
    util_buffer = outer;
    util.send(SCI_RELEASEDOCUMENT, 0, doc);
    return out;
}

void Window::hide_hover() {
    if (hover_watch) g_source_remove(std::exchange(hover_watch, 0));
    if (!hover_card) return;
    // Scintilla reports changes while it paints, and GTK is then going through
    // the overlay's children: the card is hidden now and destroyed later.
    GtkWidget *card = std::exchange(hover_card, nullptr);
    gtk_widget_hide(card);
    g_idle_add_full(G_PRIORITY_HIGH, [](gpointer data) -> gboolean {
        gtk_widget_destroy(GTK_WIDGET(data));
        return G_SOURCE_REMOVE;
    }, g_object_ref(card), g_object_unref);
    preview_shown.clear();
    shadow_moved(hover_shadow, {});
    if (trace) std::fprintf(stderr, "hover closed\n");
}

// Whether the pointer is on the card or on the name it is about.
bool Window::pointer_on_hover() {
    GdkWindow *gdk = gtk_widget_get_window(window);
    GdkDevice *pointer = gdk_seat_get_pointer(gdk_display_get_default_seat(gtk_widget_get_display(window)));
    int px = 0, py = 0, x = 0, y = 0;
    gdk_window_get_device_position(gdk, pointer, &px, &py, nullptr);
    if (!gtk_widget_translate_coordinates(window, overlay, px, py, &x, &y)) return false;
    auto in = [&](const GdkRectangle &r, int room) {
        return x >= r.x - room && x < r.x + r.width + room && y >= r.y - room && y < r.y + r.height + room;
    };
    if (in(hover_name, 4)) return true;
    return hover_card && in(hover_place, 10);
}

void Window::show_hover_card(Group &g, sptr_t pos, const HoverCard &card, bool from_mouse) {
    hide_hover();
    Editor &e = g.view->edit;
    Buffer *b = g.shown;
    const bool wide = card.span.first >= 0;  // About more than a word.
    const sptr_t start = wide ? card.span.first : e.send(SCI_WORDSTARTPOSITION, pos, 1), end = wide ? card.span.second : e.send(SCI_WORDENDPOSITION, pos, 1);
    int ox = 0, oy = 0;
    gtk_widget_translate_coordinates(e.widget, overlay, 0, 0, &ox, &oy);
    int left = static_cast<int>(e.send(SCI_POINTXFROMPOSITION, 0, start));
    int right = static_cast<int>(e.send(SCI_POINTXFROMPOSITION, 0, end));
    int top = static_cast<int>(e.send(SCI_POINTYFROMPOSITION, 0, start));
    int height = static_cast<int>(e.send(SCI_TEXTHEIGHT, e.line_of(start)));
    if (const int last = static_cast<int>(e.send(SCI_POINTYFROMPOSITION, 0, end)); wide && last > top) {
        // Several lines: all of them, as far as they are in sight.
        left = static_cast<int>(e.send(SCI_POINTXFROMPOSITION, 0, e.send(SCI_POSITIONFROMLINE, e.line_of(pos))));
        right = gtk_widget_get_allocated_width(e.widget);
        const int bottom = std::min(last + height, gtk_widget_get_allocated_height(e.widget));
        top = std::max(top, 0);
        height = std::max(height, bottom - top);
    }
    hover_name = {ox + left, oy + top, std::max(8, right - left), height};
    // The answer took a while: the pointer may be elsewhere by now.
    if (from_mouse && !pointer_on_hover()) return;

    hover_card = gtk_event_box_new();
    gtk_widget_set_name(hover_card, "hover");
    gtk_widget_set_halign(hover_card, GTK_ALIGN_START);
    gtk_widget_set_valign(hover_card, GTK_ALIGN_START);
    auto *all = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_container_add(GTK_CONTAINER(hover_card), all);
    auto *scroller = gtk_scrolled_window_new(nullptr, nullptr);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroller), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_propagate_natural_width(GTK_SCROLLED_WINDOW(scroller), true);
    gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(scroller), true);
    gtk_box_pack_start(GTK_BOX(all), scroller, true, true, 0);
    auto *text = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_set_name(text, "hover-text");
    gtk_container_add(GTK_CONTAINER(scroller), text);
    if (!card.problems.text.empty())
        gtk_box_pack_start(GTK_BOX(text), card_label(escape_markup(card.problems.text), "hover-problem"), false, false, 0);

    const uint64_t serial = b->serial;
    const int group = g.index;
    // Every link acts on the name the card is about, wherever the caret is.
    auto link = [this, serial, group, pos](GtkWidget *w, const char *signal, std::function<void()> run) {
        auto *action = new std::function<void()>([this, serial, group, pos, run = std::move(run)] {
            const auto go = run;  // The card, and this function with it, goes first.
            const sptr_t at = pos;
            Window *win = this;
            const uint64_t wanted = serial;
            const int in = group;
            win->hide_hover();
            if (in >= win->columns || !win->groups[static_cast<size_t>(in)]->shown ||
                win->groups[static_cast<size_t>(in)]->shown->serial != wanted)
                return;
            gtk_widget_grab_focus(win->groups[static_cast<size_t>(in)]->view->edit.widget);
            win->focus = in;
            win->hover_target = at;
            go();
            win->hover_target = -1;
        });
        if (!std::strcmp(signal, "clicked"))
            g_signal_connect_data(w, signal, callback([](GtkButton *, std::function<void()> *f) { (*f)(); }), action,
                                  [](gpointer d, GClosure *) { delete static_cast<std::function<void()> *>(d); }, GConnectFlags(0));
        else
            g_signal_connect_data(w, signal, callback([](GtkWidget *, GdkEventButton *ev, std::function<void()> *f) -> gboolean {
                if (ev->button != 1) return false;
                (*f)();
                return true;
            }), action, [](gpointer d, GClosure *) { delete static_cast<std::function<void()> *>(d); }, GConnectFlags(0));
    };
    auto button = [&](GtkWidget *row, const std::string &title, const std::string &tip, std::function<void()> run) {
        auto *w = gtk_button_new_with_label(title.c_str());
        gtk_widget_set_name(w, "hover-link");
        gtk_widget_set_tooltip_text(w, tip.c_str());
        gtk_widget_set_can_focus(w, false);
        gtk_button_set_relief(GTK_BUTTON(w), GTK_RELIEF_NONE);
        gtk_widget_set_halign(w, GTK_ALIGN_START);
        gtk_box_pack_start(GTK_BOX(row), w, false, false, 0);
        link(w, "clicked", std::move(run));
    };
    if (!card.problems.fixes.empty()) {
        auto *fixes = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
        gtk_widget_set_name(fixes, "hover-fixes");
        gtk_box_pack_start(GTK_BOX(text), fixes, false, false, 0);
        for (const auto &[title, run] : card.problems.fixes) button(fixes, title, "Change the text", run);
        if (!card.code.empty() || !card.docs.empty())
            gtk_box_pack_start(GTK_BOX(text), gtk_separator_new(GTK_ORIENTATION_HORIZONTAL), false, false, 0);
    }
    if (!card.code.empty()) {
        // The definition itself is a link too.
        auto *press = gtk_event_box_new();
        gtk_event_box_set_visible_window(GTK_EVENT_BOX(press), false);
        gtk_widget_set_tooltip_text(press, "Go to Definition");
        auto *label = card_label(card.python ? python_markup(card.code) : escape_markup(card.code), "hover-code");
        code_font(label, e);
        gtk_container_add(GTK_CONTAINER(press), label);
        gtk_box_pack_start(GTK_BOX(text), press, false, false, 0);
        if (card.definition) link(press, "button-release-event", card.definition);
    }
    if (card.image) {
        cairo_surface_t *surface = gdk_cairo_surface_create_from_pixbuf(card.image.get(), card.image_scale, nullptr);
        auto *image = gtk_image_new_from_surface(surface);
        cairo_surface_destroy(surface);
        auto *under = gtk_event_box_new();
        gtk_widget_set_name(under, card.on_white ? "hover-paper" : "hover-image");
        gtk_widget_set_halign(under, GTK_ALIGN_START);
        gtk_container_add(GTK_CONTAINER(under), image);
        gtk_box_pack_start(GTK_BOX(text), under, false, false, 0);
    }
    if (!card.docs.empty()) {
        if (!card.code.empty())
            gtk_box_pack_start(GTK_BOX(text), gtk_separator_new(GTK_ORIENTATION_HORIZONTAL), false, false, 0);
        gtk_box_pack_start(GTK_BOX(text), card_label(escape_markup(card.docs), "hover-docs"), false, false, 0);
    }
    if (card.definition || !card.places.empty() || !card.note.empty()) {
        auto *links = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
        gtk_widget_set_name(links, "hover-links");
        gtk_box_pack_start(GTK_BOX(all), links, false, false, 0);
        auto *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 2);
        gtk_box_pack_start(GTK_BOX(links), row, false, false, 0);
        if (card.definition) button(row, "Go to Definition", keymap.label("goto_definition"), card.definition);
        if (card.references) button(row, "Find References", keymap.label("find_references"), card.references);
        if (!card.note.empty())
            gtk_box_pack_start(GTK_BOX(row), card_label(escape_markup(card.note), "hover-note"), false, false, 0);
        // Several definitions share the name: one link each.
        if (card.places.size() > 1)
            for (const auto &[title, run] : card.places) button(links, title, "Go to this definition", run);
    }
    gtk_overlay_add_overlay(GTK_OVERLAY(overlay), hover_card);
    gtk_widget_show_all(hover_card);

    const int room_w = gtk_widget_get_allocated_width(overlay), room_h = gtk_widget_get_allocated_height(overlay);
    gtk_scrolled_window_set_max_content_width(GTK_SCROLLED_WINDOW(scroller), std::min(kWidth, std::max(120, room_w - 30)));
    const int below = room_h - (hover_name.y + height), above = hover_name.y;
    gtk_scrolled_window_set_max_content_height(GTK_SCROLLED_WINDOW(scroller),
                                               card.image ? std::max(60, room_h - 80) : std::min(kHeight, std::max(60, std::max(below, above) - 60)));
    GtkRequisition size;
    gtk_widget_get_preferred_size(hover_card, nullptr, &size);
    const int x = std::clamp(hover_name.x - 10, 4, std::max(4, room_w - size.width - 4));
    int y = size.height + 4 <= below ? hover_name.y + height + 2 : std::max(0, hover_name.y - size.height - 2);
    if (wide && size.height + 4 > below && size.height + 2 > above) {
        // It fits on neither side of a long one: under the line it was asked from.
        const int line = oy + static_cast<int>(e.send(SCI_POINTYFROMPOSITION, 0, pos) + e.send(SCI_TEXTHEIGHT, e.line_of(pos)));
        y = std::clamp(line + 2, 0, std::max(0, room_h - size.height));
    }
    gtk_widget_set_margin_start(hover_card, x);
    gtk_widget_set_margin_top(hover_card, y);
    // Kept, as the overlay gives its children windows of their own and their
    // allocation says nothing about where they are.
    hover_place = {x, y, size.width, size.height};
    shadow_moved(hover_shadow, hover_place);
    if (trace)
        std::fprintf(stderr, "hover shown group=%d x=%d y=%d w=%d h=%d places=%zu fixes=%zu\n", g.index, x, y, size.width, size.height,
                     card.places.size(), card.problems.fixes.size());
    if (!from_mouse) return;
    // It stays while the pointer is on it or on the name, with a moment to
    // cross from one to the other.
    hover_misses = 0;
    hover_watch = g_timeout_add(100, [](gpointer data) -> gboolean {
        auto *w = static_cast<Window *>(data);
        if (w->pointer_on_hover()) w->hover_misses = 0;
        else if (++w->hover_misses >= 3) {
            w->hover_watch = 0;
            w->hide_hover();
            return G_SOURCE_REMOVE;
        }
        return G_SOURCE_CONTINUE;
    }, this);
}

// ── Definitions by name ─────────────────────────────────────────────────

struct Window::NameSearch {
    std::string name;
    std::vector<Found> found;
    std::unique_ptr<TextSearch> files;
    std::set<std::string> seen;
    std::function<void(std::vector<Found>)> done;
    gint64 started = 0;
};

void Window::stop_name_search() {
    if (name_timer) g_source_remove(std::exchange(name_timer, 0));
    if (name_search && name_search->files)  // Its threads may take a while to stop.
        std::thread([old = std::shared_ptr<TextSearch>(std::move(name_search->files))] { old->cancel(); }).detach();
    name_search.reset();
}

// Finds def, class and module-level assignments of `name`: in the file, then
// in the other open files, then in the project's Python files.
void Window::find_by_name(const std::string &name, Buffer *from, bool project, std::function<void(std::vector<Found>)> done) {
    stop_name_search();
    auto s = std::make_shared<NameSearch>();
    s->name = name;
    s->done = std::move(done);
    s->started = g_get_monotonic_time();
    auto look = [&](Buffer *b) {
        if (!b->ready || !b->doc || b->repl || b->lang != Language::Python) return;
        std::string text;
        with_doc(b, [&](Editor &e) {
            if (e.send(SCI_GETLENGTH) < 16 << 20) text = e.text();
        });
        if (!b->path.empty()) s->seen.insert(b->path.string());
        for (auto &d : pydef::find(text, name)) s->found.push_back({b->path, b->serial, std::move(d)});
    };
    look(from);
    if (s->found.empty())
        for (auto &b : buffers)
            if (b.get() != from) look(b.get());
    if (!s->found.empty() || !project || project_root.empty() || !files || !files->complete)
        return s->done(std::move(s->found));
    std::vector<TextSearch::Source> sources;
    for (auto &chunk : files->chunks)
        for (size_t i = 0; i < chunk->size() && sources.size() < kSourceFiles; ++i) {
            const std::string_view rel = chunk->path(i);
            if (!rel.ends_with(".py") && !rel.ends_with(".pyi")) continue;
            const std::string path = chunk_file(project_root, *chunk, rel).string();
            if (!s->seen.count(path)) sources.push_back({path, nullptr});
        }
    if (sources.empty()) return s->done({});
    SearchOptions options;
    options.pattern = "^[ \\t]*(?:async[ \\t]+)?(?:def|class)[ \\t]+" + name + "\\b";
    options.regex = options.case_sensitive = true;
    options.max_matches = 200;
    s->files = std::make_unique<TextSearch>(project_root, std::move(sources), options);
    name_search = s;
    name_timer = g_timeout_add(20, [](gpointer data) -> gboolean {
        auto *w = static_cast<Window *>(data);
        const auto s = w->name_search;
        std::vector<SearchFile> hits;
        const bool done = s->files->take(hits);
        for (const auto &hit : hits) {
            if (s->found.size() >= 8) break;
            const fs::path path = w->project_root / hit.path;
            std::ifstream in(path, std::ios::binary);
            std::string text((std::istreambuf_iterator<char>(in)), {});
            to_utf8(text);
            for (auto &d : pydef::find(text, s->name)) s->found.push_back({path, 0, std::move(d)});
        }
        if (!done && s->found.size() < 8 && g_get_monotonic_time() - s->started < 4000000) return G_SOURCE_CONTINUE;
        w->name_timer = 0;
        w->name_search.reset();
        if (w->trace)
            std::fprintf(stderr, "found by name %s: %zu in %ld ms\n", s->name.c_str(), s->found.size(),
                         long((g_get_monotonic_time() - s->started) / 1000));
        std::thread([old = std::shared_ptr<TextSearch>(std::move(s->files))] { old->cancel(); }).detach();
        s->done(std::move(s->found));
        return G_SOURCE_REMOVE;
    }, this);
}

void Window::open_found(const Found &f) {
    BufferPtr b;
    for (auto &other : buffers)
        if (f.path.empty() ? other->serial == f.serial : other->path == f.path) b = other;
    if (b) {
        // Shown already, or in a tab: select it.
        for (auto *g : shown_groups(&current()))
            for (size_t i = 0; i < g->tabs.size(); ++i)
                if (g->tabs[i].buf == b) {
                    select(*g, static_cast<int>(i));
                    Editor &e = g->view->edit;
                    e.send(SCI_GOTOPOS, e.send(SCI_POSITIONFROMLINE, f.at.line) + static_cast<sptr_t>(f.at.column));
                    e.send(SCI_VERTICALCENTRECARET);
                    gtk_widget_grab_focus(e.widget);
                    return;
                }
    }
    if (!f.path.empty()) open_path(f.path, static_cast<sptr_t>(f.at.line) + 1, static_cast<sptr_t>(f.at.column) + 1);
}

// The Python name around pos, or nothing inside strings and comments.
std::string Window::name_at(Editor &e, sptr_t pos) {
    const sptr_t a = e.send(SCI_WORDSTARTPOSITION, pos, 1), z = e.send(SCI_WORDENDPOSITION, pos, 1);
    if (z <= a || z - a > 200) return {};
    const auto style = static_cast<int>(e.send(SCI_GETSTYLEINDEXAT, a));
    if (style == SCE_P_WORD || style == SCE_P_COMMENTLINE || style == SCE_P_COMMENTBLOCK || style == ink_docstring ||
        style == ink_docstring_single || style == ink_storage || style == ink_word_operator || style == ink_constant ||
        style == SCE_P_NUMBER || style == ink_escape || (style >= SCE_P_STRING && style <= SCE_P_CHARACTER) ||
        style == SCE_P_TRIPLE || style == SCE_P_TRIPLEDOUBLE || (style >= SCE_P_FSTRING && style <= SCE_P_FTRIPLEDOUBLE))
        return {};
    const std::string out = e.range(a, z);
    return !out.empty() && std::all_of(out.begin(), out.end(), python_name) && !g_ascii_isdigit(out[0]) ? out : "";
}

// Whether pos is on the name that a def or class statement gives.
bool Window::names_itself(Editor &e, sptr_t pos) {
    const sptr_t start = e.send(SCI_WORDSTARTPOSITION, pos, 1);
    sptr_t at = start;
    auto before = [&] { return static_cast<char>(e.send(SCI_GETCHARAT, at - 1)); };
    while (at > 0 && (before() == ' ' || before() == '\t')) --at;
    if (at == start) return false;
    const sptr_t word = e.send(SCI_WORDSTARTPOSITION, at, 1);
    const std::string text = e.range(word, std::min(at, word + 8));
    return (text == "def" || text == "class") && e.send(SCI_GETSTYLEINDEXAT, word) == ink_storage;
}

// What to show when no type checker runs: definitions found by name.
void Window::hover_by_name(Group &g, sptr_t pos, const HoverProblems &problems, bool from_mouse) {
    Buffer *b = g.shown;
    Editor &e = g.view->edit;
    const std::string name = name_at(e, pos);
    if (name.empty()) {
        if (!problems.text.empty()) show_hover_card(g, pos, problem_card(problems), from_mouse);
        else if (!from_mouse) message("No information here.");
        return;
    }
    // Reading the project's files is for names used as functions or classes, or imported.
    const sptr_t end = e.send(SCI_WORDENDPOSITION, pos, 1), line = e.line_of(pos);
    std::string text(static_cast<size_t>(e.send(SCI_LINELENGTH, line)) + 1, '\0');
    e.send(SCI_GETLINE, line, reinterpret_cast<sptr_t>(text.data()));
    const size_t first = text.find_first_not_of(" \t");
    const bool imports = first != std::string::npos && (text.compare(first, 5, "from ") == 0 || text.compare(first, 7, "import ") == 0);
    const bool project = e.send(SCI_GETCHARAT, end) == '(' || imports || g_ascii_isupper(name[0]);
    const uint64_t serial = b->serial;
    const size_t revision = b->revision;
    const PythonWorkspace *ws = b->workspace;
    const std::string note = !ws || ws->missing[PythonWorkspace::types].empty() ? "Found by name."
                             : ws->blocked[PythonWorkspace::types]              ? "Found by name. Allow ty for exact types."
                                                                                : "Found by name. Install ty for exact types.";
    find_by_name(name, b, project, [this, serial, revision, pos, problems, from_mouse, note, index = g.index](std::vector<Found> found) {
        if (closed || index >= columns) return;
        Group &g = *groups[static_cast<size_t>(index)];
        if (!g.shown || g.shown->serial != serial || g.shown->revision != revision) return;
        // Nor does a variable need a card where it is defined.
        if (from_mouse && !found.empty() && found[0].serial == serial &&
            found[0].at.line == static_cast<size_t>(g.view->edit.line_of(pos)))
            found.clear();
        if (found.empty() && problems.text.empty()) {
            if (!from_mouse) message("No definition found by name.");
            return;
        }
        HoverCard card;
        card.problems = problems;
        if (!found.empty()) {
            card.code = found[0].at.signature;
            card.docs = found[0].at.doc;
            card.note = note;
            card.definition = [this, f = found[0]] { open_found(f); };
            for (const auto &f : found)
                card.places.emplace_back((f.path.empty() ? std::string("this file") : display_path(f.path)) + ":" +
                                             std::to_string(f.at.line + 1),
                                         [this, f] { open_found(f); });
            if (trace) std::fprintf(stderr, "hover by name %s\n", card.code.substr(0, card.code.find('\n')).c_str());
        }
        show_hover_card(g, pos, card, from_mouse);
    });
}

}  // namespace stc
