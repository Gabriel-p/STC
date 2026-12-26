// Help while typing Python: the arguments of the call at the caret, what the
// selected completion is, and completions from the words at hand when no
// language server can answer.
#include "app/window.hpp"
#include "editor/highlight.hpp"
#include "theme.hpp"
#include "tools/pydef.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <map>

namespace stc {
namespace {
constexpr sptr_t kCallReach = 8000;         // Bytes searched for the call's bracket.
constexpr sptr_t kNearText = 256 << 10;     // Around the caret, read for words.
constexpr sptr_t kOtherText = 1 << 20;      // The largest other file read for words.
constexpr size_t kLongSignature = 360, kDocs = 700;
constexpr int kDetailWidth = 380, kDetailRoom = 180;

bool word_char(int c) { return g_ascii_isalnum(c) || c == '_' || c >= 0x80; }

// The bracket of the call around a position, or -1.
sptr_t call_open(const Editor &e, sptr_t pos, Language language) {
    int depth = 0;
    for (sptr_t p = pos - 1; p >= 0 && pos - p < kCallReach; --p) {
        const int c = static_cast<int>(e.send(SCI_GETCHARAT, p));
        if (c != '(' && c != '[' && c != '{' && c != ')' && c != ']' && c != '}') continue;
        if (kind_of(language, static_cast<int>(e.send(SCI_GETSTYLEINDEXAT, p))) != TextKind::code) continue;
        if (c == ')' || c == ']' || c == '}') {
            ++depth;
        } else if (depth) {
            --depth;
        } else if (c == '(' && p) {
            // A tuple or an expression in brackets has no arguments: look further out.
            const int before = static_cast<int>(e.send(SCI_GETCHARAT, p - 1)) & 0xff;
            if (word_char(before) || before == ')' || before == ']') return p;
        }
    }
    return -1;
}

std::string first_paragraph(std::string text, size_t most) {
    if (const size_t end = text.find("\n\n"); end != std::string::npos) text.erase(end);
    if (text.size() > most) {
        text.erase(static_cast<size_t>(g_utf8_find_prev_char(text.c_str(), text.c_str() + most) - text.c_str()));
        text += "…";
    }
    return text;
}

struct Kind {
    const char *name, *letter;
    unsigned colour;
};
Kind kind_named(int64_t lsp) {
    switch (lsp) {
    case 2: return {"method", "m", theme::now.blue};
    case 3: case 4: return {"function", "f", theme::now.blue};
    case 5: case 10: return {"attribute", "a", theme::now.ink};
    case 6: return {"variable", "v", theme::now.ink};
    case 7: case 8: case 13: case 22: case 25: return {"class", "C", theme::now.orange};
    case 9: return {"module", "M", theme::now.accent_bright};
    case 14: return {"keyword", "k", theme::now.grey};
    case 12: case 20: case 21: return {"constant", "c", theme::now.orange};
    case 1: return {"word in the open files", "w", theme::now.grey};
    default: return {"", "", 0};
    }
}

GtkWidget *card(GtkWidget *overlay, const char *name) {
    auto *frame = gtk_event_box_new();
    gtk_widget_set_name(frame, name);
    gtk_style_context_add_class(gtk_widget_get_style_context(frame), "assist");
    gtk_widget_set_halign(frame, GTK_ALIGN_START);
    gtk_widget_set_valign(frame, GTK_ALIGN_START);
    gtk_widget_set_no_show_all(frame, true);
    auto *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_widget_set_name(box, "assist-text");
    gtk_container_add(GTK_CONTAINER(frame), box);
    gtk_widget_show(box);
    gtk_overlay_add_overlay(GTK_OVERLAY(overlay), frame);
    gtk_overlay_set_overlay_pass_through(GTK_OVERLAY(overlay), frame, true);
    return frame;
}

// Shows a card and tells its size, which GTK counts with the margins that place it.
GtkRequisition card_size(GtkWidget *frame) {
    gtk_widget_set_margin_start(frame, 0);
    gtk_widget_set_margin_top(frame, 0);
    gtk_widget_show(frame);
    GtkRequisition size;
    gtk_widget_get_preferred_size(frame, nullptr, &size);
    return size;
}

void put(GtkWidget *box, GtkWidget *label) {
    gtk_box_pack_start(GTK_BOX(box), label, false, false, 0);
    gtk_widget_show(label);
}

void clear(GtkWidget *box) {
    gtk_container_foreach(GTK_CONTAINER(box), [](GtkWidget *w, gpointer) { gtk_widget_destroy(w); }, nullptr);
}
}  // namespace

std::string escape_markup(std::string_view text) {
    gchar *e = g_markup_escape_text(text.data(), static_cast<gssize>(text.size()));
    std::string out = e;
    g_free(e);
    return out;
}

GtkWidget *card_label(const std::string &markup, const char *name, int columns) {
    auto *l = gtk_label_new(nullptr);
    gtk_label_set_markup(GTK_LABEL(l), markup.c_str());
    gtk_label_set_xalign(GTK_LABEL(l), 0);
    gtk_label_set_line_wrap(GTK_LABEL(l), true);
    gtk_label_set_line_wrap_mode(GTK_LABEL(l), PANGO_WRAP_WORD_CHAR);
    gtk_label_set_max_width_chars(GTK_LABEL(l), columns);
    gtk_widget_set_name(l, name);
    return l;
}

// The editor's font at its size on the screen.
void Window::code_font(GtkWidget *label, const Editor &e) {
    PangoAttrList *attrs = pango_attr_list_new();
    pango_attr_list_insert(attrs, pango_attr_family_new(settings.get(Language::Python).look.font.c_str()));
    pango_attr_list_insert(attrs, pango_attr_size_new(static_cast<int>(e.send(SCI_STYLEGETSIZE, STYLE_DEFAULT) + e.send(SCI_GETZOOM)) * PANGO_SCALE));
    gtk_label_set_attributes(GTK_LABEL(label), attrs);
    pango_attr_list_unref(attrs);
}

// ── Signatures ──────────────────────────────────────────────────────────

void Window::hide_signature() {
    if (signature_timer) g_source_remove(std::exchange(signature_timer, 0));
    if (signature_id && signature_server) signature_server->cancel(signature_id);
    signature_id = 0;
    if (signature_open < 0) return;
    signature_open = -1;
    gtk_widget_hide(signature_card);
    if (trace) std::fprintf(stderr, "signature closed\n");
}

// Asks shortly after the caret stops, so that no key waits for it.
void Window::signature_soon(guint delay_ms) {
    if (signature_timer) g_source_remove(signature_timer);
    signature_timer = g_timeout_add(delay_ms, [](gpointer data) -> gboolean {
        auto *w = static_cast<Window *>(data);
        w->signature_timer = 0;
        w->ask_signature(false);
        return G_SOURCE_REMOVE;
    }, this);
}

void Window::ask_signature(bool asked) {
    Group &g = current();
    Editor &e = g.view->edit;
    LspClient *s = nullptr;
    Buffer *b = asked ? python_buffer(&s, true, "signatureHelpProvider") : g.shown;
    if (!asked) s = server_for(b, "signatureHelpProvider");
    if (!b || !s || !s->ready() || !s->supports("signatureHelpProvider") || e.send(SCI_GETSELECTIONS) > 1) return hide_signature();
    const sptr_t pos = e.send(SCI_GETCURRENTPOS), open = call_open(e, pos, b->lang);
    if (open < 0 || (b->lang == Language::Python && names_itself(e, open - 1))) {
        hide_signature();
        if (asked) message("The caret is not between the brackets of a call.");
        return;
    }
    if (!asked && open == signature_refused) return hide_signature();
    signature_refused = -1;
    lsp_flush(b);
    if (signature_id && signature_server) signature_server->cancel(signature_id);
    signature_server = s;
    const uint64_t serial = b->serial;
    auto id = std::make_shared<int64_t>(0);
    *id = s->request("textDocument/signatureHelp", json::Value::object({
        {"textDocument", json::Value::object({{"uri", file_uri(b->path.string())}})},
        {"position", lsp_position(e, pos, s->utf8())},
    }), [this, id, serial, open, asked](const json::Value &result, const json::Value *error) {
        if (*id != signature_id) return;
        signature_id = 0;
        Group &g = current();
        if (error || !g.shown || g.shown->serial != serial || result["signatures"].a.empty()) {
            hide_signature();
            if (asked) message("Nothing is known about this call.");
            return;
        }
        show_signature(g, open, result);
    }, 10000);
    signature_id = *id;
}

void Window::show_signature(Group &g, sptr_t open, const json::Value &help) {
    Editor &e = g.view->edit;
    const auto &all = help["signatures"].a;
    auto place_in = [&](const json::Value &s) { return s.has("activeParameter") ? s["activeParameter"].integer(-1) : help["activeParameter"].integer(-1); };
    // The first form from the server's choice on that has this argument.
    size_t at = std::min(static_cast<size_t>(std::max<int64_t>(0, help["activeSignature"].integer())), all.size() - 1);
    for (size_t i = at; i < all.size(); ++i)
        if (place_in(all[i]) < static_cast<int64_t>(all[i]["parameters"].size())) {
            at = i;
            break;
        }
    const json::Value &s = all[at];
    const std::string &label = s["label"].str();
    const int64_t active = place_in(s);
    // Where each argument is in the label, given by its text.
    std::vector<std::pair<size_t, size_t>> spans;
    size_t from = label.find('(') == std::string::npos ? 0 : label.find('(');
    for (const auto &p : s["parameters"].a) {
        const std::string &text = p["label"].str();
        const size_t start = text.empty() ? std::string::npos : label.find(text, from);
        if (start == std::string::npos) {
            spans.clear();
            break;
        }
        spans.emplace_back(start, start + text.size());
        from = start + text.size();
    }
    const bool marked = active >= 0 && static_cast<size_t>(active) < spans.size();
    // A long one is cut to the arguments around this one.
    size_t first = 0, last = label.size();
    if (label.size() > kLongSignature) {
        size_t i = marked ? static_cast<size_t>(active) : 0, j = i;
        while (!spans.empty()) {
            const bool more = j + 1 < spans.size() && spans[j + 1].second - spans[i].first < kLongSignature;
            const bool less = i > 0 && spans[j].second - spans[i - 1].first < kLongSignature && (j - static_cast<size_t>(std::max<int64_t>(active, 0)) > static_cast<size_t>(std::max<int64_t>(active, 0)) - i || !more);
            if (less) --i;
            else if (more) ++j;
            else break;
        }
        if (!spans.empty()) {
            first = i ? spans[i].first : 0;
            last = j + 1 < spans.size() ? spans[j].second : last;
        }
        if (last - first > 2 * kLongSignature) last = static_cast<size_t>(g_utf8_find_prev_char(label.c_str(), label.c_str() + first + 2 * kLongSignature) - label.c_str());
    }
    sptr_t start = open;
    while (start > 0 && word_char(static_cast<int>(e.send(SCI_GETCHARAT, start - 1)) & 0xff)) --start;
    const std::string name = label.starts_with("(") ? e.range(start, open) : "";  // Most have it in the label.
    std::string markup = "<b>" + escape_markup(name) + "</b>" + (first ? "(… " : "");
    const std::string_view view = label;
    if (marked && spans[static_cast<size_t>(active)].first >= first && spans[static_cast<size_t>(active)].second <= last) {
        const auto [a, z] = spans[static_cast<size_t>(active)];
        markup += escape_markup(view.substr(first, a - first)) + "<b><span foreground=\"" + theme::Hex(theme::now.orange).text + "\">" +
                  escape_markup(view.substr(a, z - a)) + "</span></b>" + escape_markup(view.substr(z, last - z));
    } else {
        markup += escape_markup(view.substr(first, last - first));
    }
    if (last < label.size()) markup += " …)";
    std::string docs = marked ? doc_text(s["parameters"][static_cast<size_t>(active)]["documentation"]) : "";
    if (docs.empty()) docs = doc_text(s["documentation"]);
    docs = first_paragraph(docs, 240);
    if (all.size() > 1) docs += (docs.empty() ? "" : "\n") + std::string("Form ") + std::to_string(at + 1) + " of " + std::to_string(all.size());

    if (!signature_card) signature_card = card(overlay, "signature");
    if (const std::string now = markup + '\n' + docs; now != signature_text || signature_open < 0) {
        GtkWidget *box = gtk_bin_get_child(GTK_BIN(signature_card));
        clear(box);
        auto *code = card_label(markup, "assist-code", 90);
        code_font(code, e);
        put(box, code);
        if (!docs.empty()) put(box, card_label(escape_markup(docs), "assist-docs", 90));
        signature_text = now;
        if (trace)
            std::fprintf(stderr, "signature %s%s active=%s\n", name.c_str(), label.c_str(),
                         marked ? s["parameters"][static_cast<size_t>(active)]["label"].str().c_str() : "none");
    }
    signature_open = open;
    place_signature(g);
}

// Above the line of the call, or of the caret when that one is out of sight.
// The list of completions opens below.
void Window::place_signature(Group &g) {
    Editor &e = g.view->edit;
    int ox = 0, oy = 0;
    gtk_widget_translate_coordinates(e.widget, overlay, 0, 0, &ox, &oy);
    const int height = static_cast<int>(e.send(SCI_TEXTHEIGHT, 0)), bottom = gtk_widget_get_allocated_height(e.widget);
    sptr_t at = signature_open;
    int y = static_cast<int>(e.send(SCI_POINTYFROMPOSITION, 0, at));
    if (y < 0 || y >= bottom) {
        at = e.send(SCI_GETCURRENTPOS);
        y = static_cast<int>(e.send(SCI_POINTYFROMPOSITION, 0, at));
        if (y < 0 || y >= bottom) return hide_signature();
    }
    const GtkRequisition size = card_size(signature_card);
    const int x = std::clamp(ox + static_cast<int>(e.send(SCI_POINTXFROMPOSITION, 0, at)) - 10, 4,
                             std::max(4, gtk_widget_get_allocated_width(overlay) - size.width - 4));
    const bool above = oy + y >= size.height + 2;
    const int top = above ? oy + y - size.height - 2 : oy + y + height + 2;
    gtk_widget_set_margin_start(signature_card, x);
    gtk_widget_set_margin_top(signature_card, top);
}

// ── Details of a completion ─────────────────────────────────────────────

void Window::hide_detail() {
    if (detail_timer) g_source_remove(std::exchange(detail_timer, 0));
    if (detail_card) gtk_widget_hide(detail_card);
}

// Once the selection rests, so that typing through the list costs nothing.
void Window::detail_soon() {
    if (detail_timer) g_source_remove(detail_timer);
    detail_timer = g_timeout_add(60, [](gpointer data) -> gboolean {
        auto *w = static_cast<Window *>(data);
        w->detail_timer = 0;
        w->show_detail();
        return G_SOURCE_REMOVE;
    }, this);
}

void Window::show_detail() {
    Group &g = current();
    Editor &e = g.view->edit;
    const sptr_t index = e.send(SCI_AUTOCACTIVE) ? e.send(SCI_AUTOCGETCURRENT) : -1;
    if (completion_native || index < 0 || static_cast<size_t>(index) >= completion_shown.size() || g.shown != completion_buffer)
        return hide_detail();
    const json::Value &item = completion_items[completion_shown[static_cast<size_t>(index)]];
    const std::string &label = item["label"].str();
    const Kind kind = kind_named(item["kind"].integer());
    std::string code = item["detail"].str(), docs = doc_text(item["documentation"]), note = kind.name;
    if (code == label) code.clear();
    if (completion_server && item["kind"].integer() == 1) note.clear();  // Just text, wherever the server has it from.
    if (!completion_server && item["kind"].integer() == 1) {
        // A word: the open files may define it.
        find_by_name(label, g.shown, false, [&](std::vector<Found> found) {
            if (found.empty()) return;
            code = found[0].at.signature;
            docs = found[0].at.doc;
            note = found[0].path.empty() ? "defined in this file" : "defined in " + found[0].path.filename().string();
        });
    }
    for (const auto &extra : item["additionalTextEdits"].a)
        if (const std::string line = first_paragraph(extra["newText"].str(), 120); line.find("import") != std::string::npos)
            note += (note.empty() ? "" : " · ") + std::string("adds ") + line.substr(0, line.find('\n'));
    if (code.empty() && docs.empty() && note.empty()) return hide_detail();
    if (code.size() > kDocs) code = first_paragraph(code, kDocs);
    if (docs.size() > kDocs) {
        docs.erase(static_cast<size_t>(g_utf8_find_prev_char(docs.c_str(), docs.c_str() + kDocs) - docs.c_str()));
        docs += "…";
    }

    // Beside the list, on the side with more room for it.
    GtkWidget *list = completion_list();
    if (!list) return hide_detail();
    int lx = 0, ly = 0, wx = 0, wy = 0, ox = 0, oy = 0;
    gdk_window_get_origin(gtk_widget_get_window(list), &lx, &ly);
    gdk_window_get_origin(gtk_widget_get_window(window), &wx, &wy);
    gtk_widget_translate_coordinates(overlay, window, 0, 0, &ox, &oy);
    lx -= wx + ox;
    ly -= wy + oy;
    const int width = gdk_window_get_width(gtk_widget_get_window(list));
    const int room_w = gtk_widget_get_allocated_width(overlay), room_h = gtk_widget_get_allocated_height(overlay);
    const int right = room_w - (lx + width) - 8, left = lx - 8;
    if (std::max(right, left) < kDetailRoom) return hide_detail();
    const bool on_right = right >= kDetailWidth || right >= left;
    const int room = std::min(kDetailWidth, on_right ? right : left);

    if (!detail_card) detail_card = card(overlay, "detail");
    GtkWidget *box = gtk_bin_get_child(GTK_BIN(detail_card));
    clear(box);
    const int columns = std::max(16, (room - 24) / 8);
    if (!code.empty()) {
        auto *l = card_label(completion_server ? escape_markup(code) : python_markup(code), "assist-code", columns);
        code_font(l, e);
        put(box, l);
    }
    if (!docs.empty()) put(box, card_label(escape_markup(docs), "assist-docs", columns));
    if (!note.empty()) put(box, card_label(escape_markup(note), "assist-note", columns));
    const GtkRequisition size = card_size(detail_card);
    gtk_widget_set_margin_start(detail_card, std::max(0, on_right ? lx + width + 4 : lx - 4 - std::min(size.width, room)));
    gtk_widget_set_margin_top(detail_card, std::max(0, std::min(ly, room_h - size.height - 4)));
    if (trace)
        std::fprintf(stderr, "detail %s: %s | %s\ndetail place list=%d,%d width=%d card=%d,%d\n", label.c_str(),
                     code.substr(0, code.find('\n')).c_str(), note.c_str(), lx, ly, width,
                     gtk_widget_get_margin_start(detail_card), gtk_widget_get_margin_top(detail_card));
}

// The window Scintilla shows its list in, named so that the style sheet finds it.
GtkWidget *Window::completion_list() {
    GtkWidget *found = nullptr;
    GList *tops = gtk_window_list_toplevels();
    for (GList *l = tops; l && !found; l = l->next) {
        auto *top = GTK_WIDGET(l->data);
        if (gtk_window_get_window_type(GTK_WINDOW(top)) != GTK_WINDOW_POPUP || !gtk_widget_get_visible(top) ||
            !GTK_IS_FRAME(gtk_bin_get_child(GTK_BIN(top))))
            continue;
        if (std::string_view(gtk_widget_get_name(top)) != "completion") gtk_widget_set_name(top, "completion");
        found = top;
    }
    g_list_free(tops);
    return found;
}

// The kind of each completion is a letter before it.
void Window::kind_letters(View &v) {
    if (std::exchange(v.kinds, look_version) == look_version) return;
    constexpr int side = 16;
    Editor &e = v.edit;
    e.send(SCI_RGBAIMAGESETWIDTH, side);
    e.send(SCI_RGBAIMAGESETHEIGHT, side);
    PangoFontDescription *font = pango_font_description_from_string(settings.base.look.font.c_str());
    pango_font_description_set_absolute_size(font, 12 * PANGO_SCALE);
    for (int kind = 0; kind <= 25; ++kind) {
        const Kind k = kind_named(kind);
        cairo_surface_t *surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, side, side);
        cairo_t *cr = cairo_create(surface);
        PangoLayout *layout = pango_cairo_create_layout(cr);
        pango_layout_set_font_description(layout, font);
        pango_layout_set_text(layout, k.letter, -1);
        int w = 0, h = 0;
        pango_layout_get_pixel_size(layout, &w, &h);
        cairo_set_source_rgb(cr, 1, 1, 1);
        cairo_move_to(cr, (side - w) / 2, (side - h) / 2);
        pango_cairo_show_layout(cr, layout);
        g_object_unref(layout);
        cairo_destroy(cr);
        cairo_surface_flush(surface);
        // Only how much of each point the letter covers matters.
        const unsigned char *from = cairo_image_surface_get_data(surface);
        const int stride = cairo_image_surface_get_stride(surface);
        std::vector<unsigned char> image(side * side * 4);
        for (int y = 0; y < side; ++y)
            for (int x = 0; x < side; ++x) {
                uint32_t point;
                std::memcpy(&point, from + y * stride + x * 4, 4);
                unsigned char *to = &image[static_cast<size_t>((y * side + x) * 4)];
                to[0] = static_cast<unsigned char>(k.colour >> 16);
                to[1] = static_cast<unsigned char>(k.colour >> 8);
                to[2] = static_cast<unsigned char>(k.colour);
                to[3] = static_cast<unsigned char>(point >> 24);
            }
        cairo_surface_destroy(surface);
        e.send(SCI_REGISTERRGBAIMAGE, static_cast<uptr_t>(kind), reinterpret_cast<sptr_t>(image.data()));
    }
    pango_font_description_free(font);
}

// ── Completions without a server ────────────────────────────────────────

// Words of this file, those near the caret first, then of the other open
// Python files, keywords and built-in names.
void Window::complete_from_words(Group &g, bool asked) {
    Buffer *b = g.shown;
    Editor &e = g.view->edit;
    if (e.send(SCI_GETSELECTIONS) > 1 || e.send(SCI_GETREADONLY)) return;
    const gint64 began = g_get_monotonic_time();
    const sptr_t pos = e.send(SCI_GETCURRENTPOS);
    sptr_t start = pos;
    while (start > 0 && word_char(static_cast<int>(e.send(SCI_GETCHARAT, start - 1)) & 0xff)) --start;
    const int first = static_cast<int>(e.send(SCI_GETCHARAT, start)) & 0xff;
    const bool dot = start > 0 && e.send(SCI_GETCHARAT, start - 1) == '.';
    if (!asked && (pos - start < 2 || g_ascii_isdigit(first))) return;
    if (!asked && kind_of(Language::Python, static_cast<int>(e.send(SCI_GETSTYLEINDEXAT, std::max<sptr_t>(0, start - 1)))) != TextKind::code) return;

    struct Seen {
        std::string sort;
        int kind;
    };
    std::map<std::string, Seen> all;
    const sptr_t from = std::max<sptr_t>(0, start - kNearText), to = std::min(e.send(SCI_GETLENGTH), start + kNearText);
    std::string text(static_cast<size_t>(to - from) + 1, '\0');
    Sci_TextRangeFull range{{from, to}, text.data()};
    e.send(SCI_GETTEXTRANGEFULL, 0, reinterpret_cast<sptr_t>(&range));
    text.pop_back();
    const size_t caret = static_cast<size_t>(start - from);
    const char letter = pos > start ? g_ascii_tolower(static_cast<char>(first)) : '\0';
    auto fits = [&](const std::string &w) {
        return !letter || (letter & 0x80) || std::any_of(w.begin(), w.end(), [&](char c) { return g_ascii_tolower(c) == letter; });
    };
    for (const auto &w : pydef::words(text, caret)) {
        if ((dot && !w.attribute) || !fits(w.text)) continue;
        char order[16];
        std::snprintf(order, sizeof order, "0%09zu", w.distance);
        all.insert({w.text, {order, 1}});
    }
    std::erase_if(word_cache, [&](const auto &c) {
        return std::none_of(buffers.begin(), buffers.end(), [&](const BufferPtr &o) { return o->serial == c.first; });
    });
    for (auto &other : buffers) {
        if (other.get() == b || !other->ready || !other->doc || other->repl || other->lang != Language::Python) continue;
        auto &cached = word_cache[other->serial];
        if (cached.words.empty() || cached.revision != other->revision) {
            cached = {other->revision, {}};
            with_doc(other.get(), [&](Editor &o) {
                if (o.send(SCI_GETLENGTH) <= kOtherText) cached.words = pydef::words(o.text(), std::string::npos);
            });
        }
        for (const auto &w : cached.words)
            if ((!dot || w.attribute) && fits(w.text)) all.insert({w.text, {"1" + w.text, 1}});
    }
    if (!dot)
        for (const auto &[words, kind] : {std::pair{python_keywords(), 14}, {python_builtin_functions(), 3}, {python_builtin_types(), 7}})
            for (size_t i = 1; i < words.size();) {
                const size_t end = std::min(words.find(' ', i), words.size());
                if (std::string w(words.substr(i, end - i)); fits(w)) all[w] = {"2" + w, kind};
                i = end + 1;
            }
    if (completion_server && completion_id) completion_server->cancel(completion_id);
    completion_id = 0;
    completion_server = nullptr;
    completion_buffer = b;
    completion_native = false;
    completion_start = start;
    completion_items.clear();
    completion_items.reserve(all.size());
    for (auto &[word, seen] : all)
        completion_items.push_back(json::Value::object({{"label", word}, {"kind", seen.kind}, {"sortText", seen.sort}}));
    if (trace) std::fprintf(stderr, "completion words=%zu us=%ld\n", completion_items.size(), long(g_get_monotonic_time() - began));
    completion_typed(g);
    if (asked && completion_shown.empty()) message("No completions.");
}

}  // namespace stc
