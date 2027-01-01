#include "app/process.hpp"
#include "app/window.hpp"
#include "io/encoding.hpp"
#include "theme.hpp"

#include <algorithm>
#include <cmath>
#include <climits>
#include <cstdio>
#include <utility>
#include <ILoader.h>

namespace stc {

extern const gint64 process_started;

namespace {
// Colours are named in theme.hpp.
const char *css = R"(
  #buffer, #buffer scrollbar, #buffer trough, #buffer contents {background:@canvas; border:none;}
  #buffer slider {background:@bar; border: 2px solid @canvas; border-radius:5px;}
  #buffer slider:hover {background:@bar_hover;}
  #buffer.light, #buffer.light scrollbar, #buffer.light trough, #buffer.light contents, #vbar.light, #vbar.light trough {background:@page_light;}
  #buffer.light slider, #vbar.light slider {background:@page_bar; border-color:@page_light;}
  #buffer.light slider:hover, #vbar.light slider:hover, #vbar.light slider:active {background:@page_bar_hover;}
  #vbar.light, #minimap.light {border-left-color:@page_edge;}
  #tabbar {background:@strip;}
  #tabs {background:@strip; min-height:34px; padding-top:3px;}
  #newtab {color:@soft; background:none; border:none; box-shadow:none; text-shadow:none; -gtk-icon-shadow:none;
      padding:0 6px; margin:0 4px; min-height:28px; min-width:30px; border-radius:4px;}
  #newtab:hover {background:@strip_hover; color:@white;}
  #vbar, #vbar trough {background:@canvas; border:none; box-shadow:none;}
  #vbar {border-left:1px solid @line_soft;}
  #vbar slider {background:@bar; border:2px solid @canvas; border-radius:5px; min-width:6px; min-height:24px;}
  #vbar slider:hover, #vbar slider:active {background:@bar_hover;}
  #tabs scrollbar {opacity:0; min-height:0;}
  #tab, #tab-active, #tab-current {color:@soft; border-right:1px solid @strip_line; min-height:34px;
      border-radius:5px 5px 0 0;}
  #tab:hover {background:@strip_hover; color:@white;}
  #tab-active {background:@accent; color:@on_accent; border-right-color:transparent;}
  #tab-current {background:@strip_current; color:@white; box-shadow: inset 0 -3px @blue;}
  /* A pane that is not the selected one. */
  #tabbar.aside, #tabbar.aside #tabs {background:@aside;}
  #tabbar.aside #tab {border-right-color:@aside_line;}
  #tabbar.aside #tab:hover, #tabbar.aside #newtab:hover {background:@aside_hover;}
  #tabbar.aside #tab-current {background:@aside_current; border-right-color:@aside_line;}
  #tab.dirty {box-shadow: inset 0 -3px @orange;}
  #tab-active.dirty {box-shadow: inset 0 -3px @orange;}
  #tab-current.dirty {box-shadow: inset 0 -3px @orange;}
  #tab.gone, #tab-active.gone, #tab-current.gone {box-shadow: inset 0 -3px @red;}
  #tab.gone #close, #tab-active.gone #close, #tab-current.gone #close {color:@red;}
  #tab-slot {background:alpha(@accent_bright,0.28); border-radius:5px 5px 0 0; box-shadow: inset 0 0 0 1px alpha(@accent_bright,0.75);}
  #close {color:@soft; background:none; border:none; box-shadow:none; text-shadow:none;
      -gtk-icon-shadow:none; padding:0 6px; min-height:22px; min-width:14px; border-radius:4px;}
  #close:hover {background:alpha(@white,0.18); color:@white;}
  #tab-active #close {color:@on_accent_soft;}
  #tab-active #close:hover {background:alpha(@on_accent,0.18); color:@on_accent;}
  #bottom {background:@chrome; color:@soft; padding:0; border-top:1px solid @line;}
  #position, #counts, #status {padding:5px 8px;}
  #bottom #place-rule {color:@dim; padding:5px 0;}
  #bar-rule {min-width:1px; background:@dim; margin:7px 6px;}
  #bottom > .item > label {padding:5px 8px; color:@soft;}
  #bottom > .item.clickable > label {color:@ink;}
  #bottom > #syntax.clickable > label {color:@accent_bright;}
  #bottom > #unkept.clickable > label {color:@orange;}
  #bottom > .item.clickable:hover > label, #said.clickable:hover > #status {color:@white; background:@hover;}
  #findbar {background:@chrome; color:@ink; padding:6px 10px; border-top:1px solid @line;}
  #findbar entry {background:@field; color:@white; border:1px solid @strip; box-shadow:none;
      min-height:26px; caret-color:@orange;}
  #findbar entry:focus {background:@field_focus; border-color:@accent;}
  #findbar button {color:@ink; background:@raised; border:none; box-shadow:none; text-shadow:none;
      -gtk-icon-shadow:none; border-radius:5px; min-height:26px; padding:0 9px;}
  #findbar button:hover {background:@strip;}
  #findbar button:checked {background:@accent_low; color:@on_accent;}
  /* Desktop themes draw a light shadow behind selected text, which here
     looks like the text twice. */
  #findbar entry, #palette entry {text-shadow:none; -gtk-icon-shadow:none;}
  #findbar entry selection, #findbar entry:focus selection, #palette entry selection, #palette entry:focus selection {
      background-color:@accent_low; background-image:none; color:@on_accent; text-shadow:none;}
  #findbar #bar-close {background:none; color:@grey; padding:0 5px; min-width:0;}
  #findbar #bar-close:hover {background:@strip; color:@white;}
  #findbar entry image {color:@grey;}
  #findbar entry image:hover {color:@white;}
  #findcount {color:@grey; padding:0 6px;}
  #palette {background:@chrome; border:1px solid @strip; border-radius:6px; padding:6px;
      box-shadow:0 8px 24px alpha(@shadow,0.45);}
  #palette entry {background:@field; color:@white; border:1px solid @strip; box-shadow:none;
      min-height:30px; caret-color:@orange;}
  paned > separator {background:@line; min-width:1px;}
  #sheets {background:@line;}
  #sidebar, #sidebar .view {background:@sidebar; color:@soft;}
  #sidebar .view:selected {background:@row; color:@white;}
  #sidebar .view.expander {color:@faint;}
  #sidebar scrollbar, #sidebar trough {background:@sidebar; border:none;}
  #sidebar slider {background:@strip; border:2px solid @sidebar; border-radius:5px;}
  label.transient {font-style:italic;}
  #panel-bar {background:@chrome; color:@soft; padding:3px 12px; border-top:1px solid @line;}
  #panel-hint {color:@faint;}
  #terminal-panel {background:@canvas;}
  #terminal-bar {background:@chrome; color:@soft; min-height:26px; padding:3px 8px; border-top:1px solid @line;}
  #terminal-tab {border-radius:4px; transition:background-color 140ms ease-out, box-shadow 140ms ease-out;}
  #terminal-tab.on {background:@row;}
  #terminal-tab.held {background:@accent_low; box-shadow:inset 0 0 0 1px @accent, 0 2px 6px alpha(@shadow,0.5);}
  #terminal-name {color:@soft; background:none; border:none; box-shadow:none; text-shadow:none; padding:1px 2px 1px 9px; min-height:22px;}
  #terminal-tab.on #terminal-name, #terminal-name:hover {color:@white;}
  #terminal-tab.held #terminal-name, #terminal-tab.held #terminal-button {color:@on_accent;}
  #terminal-button {color:@faint; background:none; border:none; box-shadow:none; text-shadow:none; -gtk-icon-shadow:none;
      padding:0 5px; margin:0 1px; min-height:20px; min-width:12px; border-radius:4px;}
  #terminal-button:hover {background:alpha(@white,0.14); color:@white;}
  #terminal-page {background:@canvas;}
  #terminal-side {background:@chrome; color:@soft; padding:4px 6px; border-top:1px solid @line; border-right:1px solid @line;}
  #completion frame {border:1px solid @strip;}
  #completion treeview {background:@chrome; color:@ink;}
  #replace-files, #replace-text, #replace-text text {background:@canvas; color:@ink;}
  #replace-files:selected {background:@row; color:@white;}
  #completion treeview:selected {background:@strip; color:@white;}
  menu, .menu, .context-menu {background:@chrome; color:@ink; border:1px solid @strip; padding:4px 0;}
  menu menuitem {padding:4px 12px; min-height:20px; color:@ink; background:none; text-shadow:none;}
  menu menuitem label, menu menuitem accellabel {color:@ink; text-shadow:none;}
  menu menuitem:hover {background:@strip; color:@white;}
  menu menuitem:hover > label, menu menuitem:hover > box > label {color:@white;}
  menu menuitem:disabled, menu menuitem:disabled > label, menu menuitem:disabled > box > label {color:@dim;}
  menu separator, menu menuitem.separator {background:@hover; background-image:none; border:none; box-shadow:none;
      margin:4px 0; min-height:1px; padding:0;}
  menu check, menu radio {color:@accent_bright; background-color:@field; border:1px solid @dim; box-shadow:none;
      -gtk-icon-shadow:none; min-width:14px; min-height:14px;}
  menu check {border-radius:3px; -gtk-icon-source:none;}
  menu check:checked {-gtk-icon-source:-gtk-icontheme("object-select-symbolic");}
  menu radio {border-radius:7px; -gtk-icon-source:none;}
  menu radio:checked {-gtk-icon-source:-gtk-icontheme("media-record-symbolic");}
  menu arrow {color:@faint;}
  menu .accel, menu label.accel, menu menuitem label.accel {color:@faint;}
  menu menuitem:hover > box > label.accel {color:@soft;}
  #gear, #side-button, #terminal-toggle {color:@ink; background:none; border:none; box-shadow:none; padding:0 5px; margin:0; border-radius:0;
      min-height:20px; min-width:20px; -gtk-icon-shadow:none;}
  #gear.first, #side-button.first {padding-left:8px;}
  #side-button.right {padding:0 8px 0 4px;}
  #terminal-toggle {padding-right:4px;}
  #gear:hover, #side-button:hover, #terminal-toggle:hover {color:@white; background:@hover;}
  #branch > box {padding:0 8px; color:@soft;}
  #branch > box > label {padding:5px 0;}
  #branch.clickable > box {color:@ink;}
  #branch.clickable:hover > box {color:@white; background:@hover;}
  #branch > box > #branch-count {border:1px solid @dim; border-radius:4px; padding:0 5px; margin:2px 0; font-size:90%;}
  #minimap {border-left:1px solid @line_soft;}
  #hover {background:@chrome; border:1px solid @strip; border-radius:4px; box-shadow:0 4px 14px alpha(@shadow,0.4);}
  #hover-text {padding:9px 12px;}
  #hover-problem {color:@problem;}
  #hover-docs {color:@soft;}
  #hover-paper {background:#ffffff;}
  #hover-image {background:none;}
  #hover-fixes {margin:-3px -7px 0;}
  #hover separator {background:@strip; min-height:1px;}
  #hover-links {padding:3px 6px; border-top:1px solid @strip;}
  #hover-link {color:@link; background:none; border:none; box-shadow:none; text-shadow:none; padding:3px 7px; min-height:0;}
  #hover-link:hover {color:@white; background:@strip;}
  #hover-note {color:@faint; margin-left:8px;}
  .assist {background:@chrome; border:1px solid @strip; border-radius:4px;}
  #assist-text {padding:6px 10px;}
  #assist-code {color:@ink;}
  #assist-docs {color:@soft;}
  #assist-note {color:@faint;}
  #sidebar-empty {padding:10px 12px;}
  #open-files .stc-heading {color:@soft; padding:7px 4px 4px 12px;}
  #sidebar.settled .stc-heading {font-weight:bold;}
  #open-file, #open-file-shown {color:@soft;}
  #open-file:hover {background:alpha(@white,0.07);}
  #open-file-shown {background:@row; color:@white;}
  #open-mark {color:@orange;}
  #tree-head {padding:6px 4px 4px 12px;}
  #tree-head .stc-heading {color:@soft;}
  #tree-button {color:@faint; background:none; border:none; box-shadow:none; -gtk-icon-shadow:none;
      padding:2px 4px; min-height:0; min-width:0; border-radius:4px;}
  #tree-button:hover {background:@field; color:@white;}
  #tree-button:disabled {color:@hover;}
  #sidebar-empty .stc-heading {color:@soft; margin-top:6px;}
  #sidebar-empty .stc-note {color:@grey;}
  #open-folder {color:@on_accent; background:@accent_low; border:none; box-shadow:none; text-shadow:none; border-radius:5px;
      padding:4px 10px;}
  #open-folder:hover {background:@accent;}
  #sidebar-empty button.recent {color:@soft; padding:2px 4px; border:none; box-shadow:none; background:none;}
  #sidebar-empty button.recent:hover {background:@field; color:@white;}
)";

std::string style_sheet() {
    const theme::Palette &t = theme::now;
    const std::pair<const char *, unsigned> names[] = {
        {"ink", t.ink}, {"canvas", t.page.back}, {"white", t.white}, {"blue", t.blue}, {"grey", t.grey}, {"orange", t.orange}, {"red", t.red},
        {"link", t.link}, {"chrome", t.chrome}, {"sidebar", t.sidebar}, {"strip", t.strip}, {"strip_hover", t.strip_hover},
        {"strip_line", t.strip_line}, {"strip_current", t.strip_current}, {"raised", t.raised}, {"field", t.field},
        {"field_focus", t.field_focus}, {"row", t.row}, {"hover", t.hover}, {"line", t.line}, {"line_soft", t.line_soft},
        {"bar", t.bar}, {"bar_hover", t.bar_hover}, {"accent", t.accent}, {"accent_low", t.accent_low}, {"accent_bright", t.accent_bright},
        {"on_accent", t.on_accent}, {"on_accent_soft", t.on_accent_soft}, {"soft", t.soft}, {"faint", t.faint}, {"dim", t.dim},
        {"problem", t.problem}, {"shadow", t.shadow},
        {"page_light", t.paper.back}, {"page_bar", t.paper_bar}, {"page_bar_hover", t.paper_bar_hover}, {"page_edge", t.paper_edge}};
    std::string out;
    for (const auto &[name, value] : names) {
        char line[64];
        std::snprintf(line, sizeof line, "@define-color %s #%06x;\n", name, value);
        out += line;
    }
    // Tab bars of the panes that are not selected are darker; on light ones less is seen as much.
    const char *shade = t.light() ? "0.93" : "0.86";
    for (const auto &[name, of] : {std::pair("aside", "strip"), {"aside_line", "strip_line"}, {"aside_hover", "strip_hover"}, {"aside_current", "strip_current"}})
        out += std::string("@define-color ") + name + " shade(@" + of + "," + shade + ");\n";
    return out + "@define-color placeholder_text_color @faint;\n" + css;
}

GtkWidget *label(GtkWidget *box, const char *name, const char *value, bool expand = false) {
    auto *w = gtk_label_new(value);
    gtk_widget_set_name(w, name);
    gtk_label_set_xalign(GTK_LABEL(w), 0);
    if (expand) gtk_label_set_ellipsize(GTK_LABEL(w), PANGO_ELLIPSIZE_END);
    gtk_box_pack_start(GTK_BOX(box), w, expand, expand, 0);
    return w;
}

void set_name(GtkWidget *w, const char *name) {
    if (std::string_view(gtk_widget_get_name(w)) != name) gtk_widget_set_name(w, name);
}

void set_text(GtkWidget *w, const std::string &text) {
    if (text != gtk_label_get_text(GTK_LABEL(w))) gtk_label_set_text(GTK_LABEL(w), text.c_str());
}

fs::path env_dir(const char *variable, const char *fallback) {
    if (const char *value = g_getenv(variable); value && *value) return value;
    return fs::path(fallback) / "stc";
}
}  // namespace

Buffer::~Buffer() {
    if (doc) reinterpret_cast<Scintilla::IDocumentEditable *>(doc)->Release();
}

std::string Buffer::name() const {
    if (!label.empty()) return label;
    if (!path.empty()) return path.filename().string();
    return untitled > 1 ? "untitled " + std::to_string(untitled) : "untitled";
}

Window::Window(GtkApplication *application, bool with_files, WindowKind what, const fs::path &project, const std::string &place)
    : app(application), kind(what) {
    trace = g_getenv("STC_TRACE");
    force_plain = g_getenv("STC_PLAIN");
    force_wrap = g_getenv("STC_WRAP");
    if (trace) std::fprintf(stderr, "gtk_us=%ld\n", long(g_get_monotonic_time() - process_started));
    config_dir = env_dir("STC_CONFIG_DIR", g_get_user_config_dir());
    state_dir = env_dir("STC_STATE_DIR", g_get_user_state_dir());
    if (const std::string note = rename_settings(); !note.empty()) startup_notes.push_back(note);
    if (const std::string note = Keymap::move_into_settings(config_dir); !note.empty()) startup_notes.push_back(note);
    if (const std::string note = split_settings(); !note.empty()) startup_notes.push_back(note);
    if (const std::string note = rename_theme(); !note.empty()) startup_notes.push_back(note);
    session_enabled = kind == WindowKind::Session;
    own_state = state_dir;
    if (!project.empty()) load_project(project);
    register_commands();
    load_settings();

    fonts_ready();
    window = gtk_application_window_new(app);
    gtk_window_set_default_size(GTK_WINDOW(window), 800, 600);
    if (kind == WindowKind::Settings) {
        // Two panes where the lines of the defaults fit, if the screen has the room.
        GdkDisplay *display = gtk_widget_get_display(window);
        GdkMonitor *screen = gdk_display_get_primary_monitor(display);
        if (!screen) screen = gdk_display_get_monitor(display, 0);
        GdkRectangle room{0, 0, 1000, 700};
        if (screen) gdk_monitor_get_workarea(screen, &room);
        gtk_window_set_default_size(GTK_WINDOW(window), std::min(1600, room.width * 9 / 10), std::min(900, room.height * 17 / 20));
        sidebar_hidden = true;
    }
    gtk_window_set_title(GTK_WINDOW(window), "STC");
    apply_theme();

    auto *outer = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_container_add(GTK_CONTAINER(window), outer);
    overlay = gtk_overlay_new();
    gtk_box_pack_start(GTK_BOX(outer), overlay, true, true, 0);
    file_drop_target(overlay);
    auto *body = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_container_add(GTK_CONTAINER(overlay), body);
    // The side bar sits left or right of the editor groups.
    side_paned = gtk_paned_new(GTK_ORIENTATION_HORIZONTAL);
    gtk_box_pack_start(GTK_BOX(body), side_paned, true, true, 0);
    // The panel for builds, terminals and messages, made on demand, goes below
    // the editors and beside the side bar.
    body_paned = gtk_paned_new(GTK_ORIENTATION_VERTICAL);
    groups_area = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_paned_pack1(GTK_PANED(body_paned), groups_area, true, false);
    build_sidebar_frame();
    g_object_ref_sink(util.widget);
    blank = util.send(SCI_CREATEDOCUMENT, 0, SC_DOCUMENTOPTION_DEFAULT);
    util.send(SCI_SETDOCPOINTER, 0, blank);
    util.send(SCI_SETREADONLY, 1);
    util.send(SCI_SETUNDOCOLLECTION, 0);
    // Edits made through the utility view still reach the language servers.
    g_signal_connect(util.widget, SCINTILLA_NOTIFY, callback([](GtkWidget *, gint, SCNotification *n, Window *w) {
        if (w->util_buffer && n->nmhdr.code == SCN_MODIFIED && (n->modificationType & SC_MOD_BEFOREDELETE)) w->cut_bookmarks(w->util_buffer, w->util, n);
        if (w->util_buffer && n->nmhdr.code == SCN_MODIFIED &&
            (n->modificationType & (SC_MOD_INSERTTEXT | SC_MOD_DELETETEXT))) {
            w->keep_opened(w->util_buffer, w->util, n);
            ++w->util_buffer->revision;
            w->note_step(w->util_buffer, w->util, n->modificationType);
            w->schedule_spell(400);
            w->shift_places(w->util_buffer, n);
            w->shift_bookmarks(w->util_buffer, w->util, n);
            w->shift_scope(w->util_buffer, n);
            if (w->util_buffer->workspace) w->lsp_record(w->util_buffer, w->util, n);
            else w->shift_positions(w->util_buffer, n);
        }
    }), this);
    panes = std::make_unique<Pane>();
    panes->group = &ensure_group(0);
    build_layout();

    body_box = body;
    auto *bottom = bottom_bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    // Its height comes from its labels, not from a padding around them, where a
    // click would do nothing. Their rule names the levels: GTK counts the menus
    // opened from the bar as inside it.
    gtk_widget_set_name(bottom, "bottom");
    gtk_box_pack_start(GTK_BOX(body), bottom, false, false, 0);
    // At the bottom left, the button for the side bar, as in Sublime, and then
    // the menu's. With the side bar on the right, its button is there too.
    // Drawn, not an icon or a glyph: the icon theme and its SVG cost the first
    // frame about 30 ms, and a symbol font about 5 ms.
    gear = gtk_button_new();
    auto *cog = gtk_drawing_area_new();
    gtk_widget_set_size_request(cog, 16, 16);
    gtk_container_add(GTK_CONTAINER(gear), cog);
    g_signal_connect(cog, "draw", callback([](GtkWidget *w, cairo_t *cr, gpointer) -> gboolean {
        GdkRGBA color;
        gtk_style_context_get_color(gtk_widget_get_style_context(w), gtk_widget_get_state_flags(w), &color);
        gdk_cairo_set_source_rgba(cr, &color);
        const double cx = gtk_widget_get_allocated_width(w) / 2.0, cy = gtk_widget_get_allocated_height(w) / 2.0;
        // Eight teeth around a ring.
        for (int i = 0; i < 8; ++i) {
            const double a = i * G_PI / 4;
            cairo_save(cr);
            cairo_translate(cr, cx, cy);
            cairo_rotate(cr, a);
            cairo_rectangle(cr, -1.6, -7.5, 3.2, 4);
            cairo_restore(cr);
        }
        cairo_fill(cr);
        cairo_set_line_width(cr, 2.6);
        cairo_arc(cr, cx, cy, 4.2, 0, 2 * G_PI);
        cairo_stroke(cr);
        return false;
    }), nullptr);
    gtk_widget_set_name(gear, "gear");
    gtk_widget_set_tooltip_text(gear, "Menu (F10)");
    gtk_widget_set_focus_on_click(gear, false);
    gtk_button_set_relief(GTK_BUTTON(gear), GTK_RELIEF_NONE);
    g_signal_connect(gear, "clicked", callback([](GtkButton *, Window *w) { w->popup_gear(); }), this);
    if (trace) g_signal_connect(gear, "state-flags-changed", callback([](GtkWidget *w, GtkStateFlags before, gpointer) {
        const bool lit = gtk_widget_get_state_flags(w) & GTK_STATE_FLAG_PRELIGHT;
        if (lit != bool(before & GTK_STATE_FLAG_PRELIGHT)) std::fprintf(stderr, "gear lit=%d\n", lit);
    }), nullptr);
    sidebar_button = gtk_button_new();
    auto *halves = gtk_drawing_area_new();
    gtk_widget_set_size_request(halves, 16, 16);
    gtk_container_add(GTK_CONTAINER(sidebar_button), halves);
    g_signal_connect(halves, "draw", callback([](GtkWidget *w, cairo_t *cr, Window *win) -> gboolean {
        GdkRGBA color;
        gtk_style_context_get_color(gtk_widget_get_style_context(w), gtk_widget_get_state_flags(w), &color);
        gdk_cairo_set_source_rgba(cr, &color);
        const double x = std::floor(gtk_widget_get_allocated_width(w) / 2.0) - 7, y = std::floor(gtk_widget_get_allocated_height(w) / 2.0) - 6;
        // A window with its side bar, filled while it is shown.
        cairo_set_line_width(cr, 1.4);
        cairo_rectangle(cr, x + 0.7, y + 0.7, 12.6, 10.6);
        cairo_stroke(cr);
        const double side = x + (win->sidebar_right ? 9 : 1.4);
        if (gtk_widget_get_visible(win->sidebar)) cairo_rectangle(cr, side, y + 1.4, 3.6, 9.2);
        else cairo_rectangle(cr, x + (win->sidebar_right ? 9 : 4), y + 1.4, 1, 9.2);
        cairo_fill(cr);
        return false;
    }), this);
    gtk_widget_set_name(sidebar_button, "side-button");
    gtk_widget_set_focus_on_click(sidebar_button, false);
    gtk_button_set_relief(GTK_BUTTON(sidebar_button), GTK_RELIEF_NONE);
    g_signal_connect(sidebar_button, "clicked", callback([](GtkButton *, Window *w) { w->run_command("toggle_sidebar"); }), this);
    if (kind == WindowKind::Settings) gtk_widget_set_no_show_all(sidebar_button, true);
    // They fill the bar up to the window's edge, so a click there counts too.
    auto *buttons = gear_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_box_pack_start(GTK_BOX(buttons), sidebar_button, false, false, 0);
    gtk_box_pack_start(GTK_BOX(buttons), gear, false, false, 0);
    terminal_button = gtk_button_new();
    auto *prompt = gtk_drawing_area_new();
    gtk_widget_set_size_request(prompt, 16, 16);
    gtk_container_add(GTK_CONTAINER(terminal_button), prompt);
    g_signal_connect(prompt, "draw", callback([](GtkWidget *w, cairo_t *cr, Window *win) -> gboolean {
        GdkRGBA color;
        gtk_style_context_get_color(gtk_widget_get_style_context(w), gtk_widget_get_state_flags(w), &color);
        gdk_cairo_set_source_rgba(cr, &color);
        const double x = std::floor(gtk_widget_get_allocated_width(w) / 2.0) - 7, y = std::floor(gtk_widget_get_allocated_height(w) / 2.0) - 6;
        // A window with a prompt in it, filled while the terminal is shown.
        cairo_set_line_width(cr, 1.4);
        cairo_rectangle(cr, x + 0.7, y + 0.7, 12.6, 10.6);
        if (win->panel_showing(win->terminal_box)) {
            cairo_fill_preserve(cr);
            cairo_stroke(cr);
            const unsigned back = theme::now.chrome;
            cairo_set_source_rgb(cr, (back >> 16 & 255) / 255.0, (back >> 8 & 255) / 255.0, (back & 255) / 255.0);
        } else {
            cairo_stroke(cr);
        }
        cairo_move_to(cr, x + 3.2, y + 3.4);
        cairo_line_to(cr, x + 5.8, y + 6);
        cairo_line_to(cr, x + 3.2, y + 8.6);
        cairo_move_to(cr, x + 7, y + 8.6);
        cairo_line_to(cr, x + 10.8, y + 8.6);
        cairo_stroke(cr);
        return false;
    }), this);
    gtk_widget_set_name(terminal_button, "terminal-toggle");
    gtk_widget_set_focus_on_click(terminal_button, false);
    gtk_button_set_relief(GTK_BUTTON(terminal_button), GTK_RELIEF_NONE);
    g_signal_connect(terminal_button, "clicked", callback([](GtkButton *, Window *w) {
        w->show_terminal();
    }), this);
    gtk_widget_set_tooltip_text(terminal_button, "Show or hide the terminal");
    if (kind == WindowKind::Settings) gtk_widget_set_no_show_all(terminal_button, true);
    if (trace) g_signal_connect(terminal_button, "size-allocate", callback([](GtkWidget *, GdkRectangle *a, gpointer) {
        std::fprintf(stderr, "terminal button at x=%d y=%d\n", a->x + a->width / 2, a->y + a->height / 2);
    }), nullptr);
    gtk_box_pack_start(GTK_BOX(buttons), terminal_button, false, false, 0);
    gtk_box_pack_start(GTK_BOX(bottom), buttons, false, false, 0);
    // What only informs is at the left, and what a click does something with at
    // the right: first what goes on, and then how this file is set up.
    const auto rule = [bottom] {
        auto *line = gtk_separator_new(GTK_ORIENTATION_VERTICAL);
        gtk_widget_set_name(line, "bar-rule");
        gtk_box_pack_start(GTK_BOX(bottom), line, false, false, 0);
    };
    rule();
    auto *where = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_box_pack_start(GTK_BOX(bottom), where, true, true, 0);
    position = label(where, "position", "");
    counts = label(where, "counts", "");
    gtk_label_set_ellipsize(GTK_LABEL(counts), PANGO_ELLIPSIZE_END);
    place_rule = label(where, "place-rule", "|");
    gtk_widget_set_no_show_all(place_rule, true);
    // A click on a message lists those before it.
    said = gtk_event_box_new();
    gtk_widget_set_name(said, "said");
    gtk_event_box_set_visible_window(GTK_EVENT_BOX(said), false);
    gtk_box_pack_start(GTK_BOX(where), said, false, false, 0);
    status = gtk_label_new("");
    gtk_widget_set_name(status, "status");
    gtk_label_set_xalign(GTK_LABEL(status), 0);
    gtk_label_set_ellipsize(GTK_LABEL(status), PANGO_ELLIPSIZE_END);
    gtk_container_add(GTK_CONTAINER(said), status);
    gtk_widget_show(status);
    gtk_widget_set_no_show_all(said, true);
    light_up(said);
    g_signal_connect(said, "button-press-event", callback([](GtkWidget *, GdkEventButton *ev, Window *w) -> gboolean {
        if (ev->type == GDK_BUTTON_PRESS && ev->button == 1 && w->message_shown) w->show_messages(true);
        return true;
    }), this);
    if (trace) g_signal_connect(said, "size-allocate", callback([](GtkWidget *, GdkRectangle *a, gpointer) {
        std::fprintf(stderr, "said at x=%d\n", a->x);
    }), nullptr);

    // Stays while unsaved text cannot be kept, unlike the message about it.
    unkept_label = bar_item("unkept", [](Window *w) { w->message(w->unkept_said); });
    set_shrinking(gtk_bin_get_child(GTK_BIN(unkept_label)), "Unsaved text not kept", 12);
    python_label = bar_item("python", [](Window *w) {
        if (w->lints(w->current().shown)) w->show_diagnostic_list();
        else if (general(w->current().shown)) w->server_menu();
        else w->choose_interpreter();
    });
    latex_label = bar_item("latex", [](Window *w) { w->toggle_build_panel(); });
    copilot_label = bar_item("copilot", [](Window *w) { w->copilot_menu(); });
    if (settings.copilot.enabled) copilot_settings();
    spell_label = bar_item("spell", [](Window *w) { w->next_misspelled(1); });
    gtk_widget_set_tooltip_text(spell_label, "Go to the next misspelled word");
    build_branch(bottom);
    rule();
    // While Hard Wrap is on for the tab.
    wrap_label = bar_item("wrap", [](Window *w) { w->toggle_hard_wrap(); });
    indent_button = bar_item("indent", [](Window *w) { w->indent_menu(); });
    gtk_widget_set_tooltip_text(indent_button, "Change the indentation of this file");
    indent_label = gtk_bin_get_child(GTK_BIN(indent_button));
    encoding_button = bar_item("encoding", [](Window *w) { w->encoding_menu(); });
    gtk_widget_set_tooltip_text(encoding_button, "Save this file with another encoding");
    encoding = gtk_bin_get_child(GTK_BIN(encoding_button));
    mode_button = bar_item("syntax", [](Window *w) { w->syntax_menu(); });
    gtk_widget_set_tooltip_text(mode_button, "Change the syntax of this file");
    mode = gtk_bin_get_child(GTK_BIN(mode_button));

    g_signal_connect(window, "delete-event", callback([](GtkWidget *, GdkEvent *, Window *w) -> gboolean {
        w->request_quit(false);
        return true;
    }), this);
    g_signal_connect(window, "key-press-event", callback([](GtkWidget *, GdkEventKey *ev, Window *w) -> gboolean {
        return w->key(ev);
    }), this);
    g_signal_connect(window, "focus-in-event", callback([](GtkWidget *, GdkEvent *, Window *w) -> gboolean {
        w->time_message();
        w->note_used();
        w->watch_settings(0);
        w->check_disk();
        w->maybe_rescan();
        w->recents_soon();
        w->schedule_changes(true);  // Another program may have committed.
        return false;
    }), this);
    g_signal_connect(window, "focus-out-event", callback([](GtkWidget *, GdkEvent *, Window *w) -> gboolean {
        w->last_active_us = g_get_monotonic_time();
        return false;
    }), this);

    journal = std::make_unique<Journal>(own_state / "recovery");
    if (const auto &from = process::info().restarted_from; !from.empty())
        startup_notes.push_back(from == process::info().version ? "STC restarted."
                                                                : "STC restarted: " + from + " → " + process::info().version + ".");
    if (session_enabled) start_guard(startup_notes);
    std::vector<Journal::Orphan> orphans;
    if (session_enabled && start_attempts < 2) {
        // The plain window also takes in unsaved text of projects whose file is gone.
        std::vector<fs::path> more;
        if (project_file.empty())
            for (const auto &[recovery, file] : project_file::abandoned(state_dir)) {
                more.push_back(recovery);
                abandoned_projects += (abandoned_projects.empty() ? "" : ", ") + project_file::title(file);
            }
        orphans = journal->adopt(more);
        if (orphans.empty()) abandoned_projects.clear();
    }
    if (journal->kept_buffers)
        startup_notes.push_back(std::to_string(journal->kept_buffers) +
                                " unsaved buffer(s) from a different STC version are kept in " +
                                display_path(journal->kept_folders.front().parent_path()) + ".");
    if (journal->stuck_buffers)
        startup_notes.push_back(std::to_string(journal->stuck_buffers) + " unsaved buffer(s) could not be opened (" + journal->stuck_reason +
                                ") and are kept in " + display_path(journal->stuck_folder) + " for the next start.");
    if (!journal->ok() && kind != WindowKind::Settings)
        startup_notes.push_back("Unsaved text is not protected, so save often: the folder " + display_path(own_state / "recovery") +
                                " cannot be used (" + journal->problem() + ").");
    show_unkept();
    crash_reports(startup_notes);
    restore_session(std::move(orphans), with_files);
    bring_terminals_soon();
    mark_project();
    if (!project_file.empty()) remember_last();
    if (kind == WindowKind::Settings) {
        show_settings(place);
        follow_editors();
    }
    else if (!with_files && current().tabs.empty() && columns == 1 && !left_empty) new_file();
    build_monitor();
    apply_sidebar_font();
    place_sidebar();
    show_sidebar(!sidebar_hidden);
    show_minimaps();

    if (trace) std::fprintf(stderr, "widgets_us=%ld\n", long(g_get_monotonic_time() - process_started));
    gtk_widget_show_all(window);
    hold_panel();
    if (trace) std::fprintf(stderr, "show_us=%ld\n", long(g_get_monotonic_time() - process_started));
    gtk_widget_grab_focus(current().view->edit.widget);
    g_signal_connect(gtk_widget_get_frame_clock(window), "after-paint",
        callback([](GdkFrameClock *, Window *w) { w->minimap_after_paint(); }), this);
    if (trace) {
        // The family Pango picks for the editor font, after the start is measured.
        g_timeout_add(800, [](gpointer data) -> gboolean {
            auto *w = static_cast<Window *>(data);
            PangoFontMap *map = pango_cairo_font_map_get_default();
            PangoContext *context = pango_font_map_create_context(map);
            PangoFontDescription *want = pango_font_description_from_string(w->settings.base.look.font.c_str());
            pango_font_description_set_size(want, w->settings.base.look.size * PANGO_SCALE);
            if (PangoFont *font = pango_font_map_load_font(map, context, want)) {
                PangoFontDescription *got = pango_font_describe(font);
                std::fprintf(stderr, "editor font %s\n", pango_font_description_get_family(got));
                pango_font_description_free(got);
                g_object_unref(font);
            }
            pango_font_description_free(want);
            g_object_unref(context);
            return G_SOURCE_REMOVE;
        }, this);
        g_signal_connect(gtk_widget_get_frame_clock(window), "after-paint",
            callback([](GdkFrameClock *, Window *w) { w->after_paint(); }), this);
        // frame= in the latency lines is the time from the start of the frame
        // that drew the change, separating drawing from waiting for a frame.
        g_signal_connect(gtk_widget_get_frame_clock(window), "before-paint",
            callback([](GdkFrameClock *, Window *w) { w->frame_start = g_get_monotonic_time(); }), this);
    }
    if (kind != WindowKind::Settings) alert_soon();  // There they are underlined.
    if (!startup_notes.empty()) {
        for (const auto &note : startup_notes) startup_text += (startup_text.empty() ? "" : " ") + note;
        message(startup_text);
    }
    title();
    refresh();
    note_used();
}

// Every source that runs later, for quitting: none may run once the widgets go.
void Window::stop_timers() {
    for (guint *source : {&lsp_flush_timer, &status_idle, &completion_timer, &track_idle, &diagnostics_timer, &signature_timer,
                          &detail_timer, &name_timer, &hover_watch, &ruff_timer, &config_timer, &latex_idle, &inverse_timer,
                          &latex_settle_timer, &search_timer, &search_idle, &replace_idle, &highlight_timer, &find_idle, &word_idle, &occurrence_timer,
                          &spell_timer, &slot_leave, &slant_timer, &line_scan_timer, &preview_timer, &changes_timer,
                          &branch_timer, &git_timer, &monitor_timer, &tree_timer, &rescan_timer, &follow_timer, &marks_timer,
                          &open_files_timer, &settings_timer, &settings_watch_timer, &lint_timer, &repl_timer, &editors_timer, &alert_timer,
                          &message_timer, &count_timer, &notes_timer, &kept_timer, &panel_again, &menu_fill_idle, &theme_timer, &settle_timer, &menu_wait, &start_guard_timer, &wish_timer, &recents_timer})
        if (*source) g_source_remove(std::exchange(*source, 0));
    for (Group *g : every_group())
        if (g->map)
            for (guint *source : {&g->map->idle, &g->map->narrow_idle})
                if (*source) g_source_remove(std::exchange(*source, 0));
}

Window::~Window() {
    stop_timers();
    copilot.reset();
    latex_roots.clear();  // Stops running builds.
    for (const auto &read : inverse_reads) {
        std::error_code ec;
        fs::remove(read.file, ec);
    }
    if (inverse_monitor) {
        g_file_monitor_cancel(inverse_monitor);
        g_object_unref(std::exchange(inverse_monitor, nullptr));
    }
    if (settings_monitor) {
        g_file_monitor_cancel(settings_monitor);
        g_object_unref(std::exchange(settings_monitor, nullptr));
    }
    if (theme_monitor) {
        g_file_monitor_cancel(theme_monitor);
        g_object_unref(std::exchange(theme_monitor, nullptr));
    }
    if (git_monitor) {
        g_file_monitor_cancel(git_monitor);
        g_object_unref(std::exchange(git_monitor, nullptr));
    }
    unwatch_configs();
    if (editors_watch) g_dbus_connection_signal_unsubscribe(editors_bus, std::exchange(editors_watch, 0));
    if (editors_bus) g_object_unref(std::exchange(editors_bus, nullptr));
    for (auto &b : buffers) b->workspace = nullptr;
    workspaces.clear();  // Stops the language servers.
    LspClient::kill_stopping();
    if (file_search) file_search->cancel();
    file_search.reset();
    index.reset();
    more_folders.clear();
    for (auto &[rel, monitor] : monitors) {
        g_file_monitor_cancel(monitor);
        g_object_unref(monitor);
    }
    monitors.clear();
    for (Group *g : every_group())
        for (auto &v : g->views)
            if (v->tick) gtk_widget_remove_tick_callback(v->edit.widget, v->tick);
    buffers.clear();
    for (Group *g : every_group()) g->tabs.clear();
    // Groups outside the layout have no parent to destroy them.
    for (Group *g : every_group()) {
        for (GtkWidget *widget : {g->row, g->box}) {
            if (!widget) continue;  // Only panes have a box of their own.
            if (!gtk_widget_get_parent(widget)) gtk_widget_destroy(widget);
            g_object_unref(widget);
        }
    }
    util.send(SCI_SETDOCPOINTER, 0, 0);
    if (blank) util.send(SCI_RELEASEDOCUMENT, 0, blank);
    g_object_unref(util.widget);
}

// Drawn, like the settings button: a larger "+" in the UI font made Pango load
// another size, about 20 ms of the first frame.
GtkWidget *plus_icon() {
    auto *cross = gtk_drawing_area_new();
    gtk_widget_set_size_request(cross, 16, 16);
    g_signal_connect(cross, "draw", callback([](GtkWidget *w, cairo_t *cr, gpointer) -> gboolean {
        GdkRGBA color;
        gtk_style_context_get_color(gtk_widget_get_style_context(w), gtk_widget_get_state_flags(w), &color);
        gdk_cairo_set_source_rgba(cr, &color);
        const double cx = gtk_widget_get_allocated_width(w) / 2.0, cy = gtk_widget_get_allocated_height(w) / 2.0;
        cairo_rectangle(cr, cx - 7, cy - 1, 14, 2);
        cairo_rectangle(cr, cx - 1, cy - 7, 2, 14);
        cairo_fill(cr);
        return false;
    }), nullptr);
    return cross;
}

Group &Window::ensure_group(int index) {
    while (static_cast<int>(groups.size()) <= index) {
        auto g = std::make_unique<Group>();
        g->win = this;
        g->index = static_cast<int>(groups.size());
        g->box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
        g_object_ref_sink(g->box);  // Kept while outside the layout.
        g->scroller = gtk_scrolled_window_new(nullptr, nullptr);
        gtk_widget_set_name(g->scroller, "tabs");
        gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(g->scroller), GTK_POLICY_EXTERNAL, GTK_POLICY_NEVER);
        g->strip = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
        gtk_container_add(GTK_CONTAINER(g->scroller), g->strip);
        // The tab bar: tabs, then a button for a new tab (like Sublime's +).
        g->bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
        gtk_widget_set_name(g->bar, "tabbar");
        gtk_box_pack_start(GTK_BOX(g->bar), g->scroller, true, true, 0);
        auto *plus = gtk_button_new();
        gtk_container_add(GTK_CONTAINER(plus), plus_icon());
        gtk_widget_set_name(plus, "newtab");
        gtk_widget_set_tooltip_text(plus, "New Tab");
        gtk_widget_set_focus_on_click(plus, false);
        gtk_widget_set_valign(plus, GTK_ALIGN_CENTER);
        g_signal_connect(plus, "clicked", callback([](GtkButton *, Group *grp) {
            grp->win->new_file(grp);
        }), g.get());
        gtk_box_pack_start(GTK_BOX(g->bar), plus, false, false, 0);
        // Double-clicking the bar outside the tabs opens a new tab as well, and
        // a right click has the menu for panes.
        gtk_widget_add_events(g->scroller, GDK_BUTTON_PRESS_MASK);
        g_signal_connect(g->scroller, "button-press-event", callback([](GtkWidget *, GdkEventButton *ev, Group *grp) -> gboolean {
            if (ev->type == GDK_BUTTON_PRESS && ev->button == 3) {
                grp->win->pane_menu(*grp, ev);
                return true;
            }
            if (ev->type != GDK_2BUTTON_PRESS || ev->button != 1) return false;
            grp->win->new_file(grp);
            return true;
        }), g.get());
        gtk_box_pack_start(GTK_BOX(g->box), g->bar, false, false, 0);
        tab_drop_target(g->bar, *g, false);
        // One sheet, or several of the same width.
        g->area = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 1);
        gtk_widget_set_name(g->area, "sheets");
        gtk_box_set_homogeneous(GTK_BOX(g->area), true);
        gtk_box_pack_start(GTK_BOX(g->box), g->area, true, true, 0);
        build_sheet(*g);
        gtk_box_pack_start(GTK_BOX(g->area), g->row, true, true, 0);
        g_signal_connect(g->scroller, "scroll-event", callback([](GtkWidget *, GdkEventScroll *ev, Group *grp) -> gboolean {
            double dx = 0, dy = 0;
            int step = ev->direction == GDK_SCROLL_UP || ev->direction == GDK_SCROLL_LEFT ? -1
                     : ev->direction == GDK_SCROLL_DOWN || ev->direction == GDK_SCROLL_RIGHT ? 1 : 0;
            if (!step && gdk_event_get_scroll_deltas(reinterpret_cast<GdkEvent *>(ev), &dx, &dy))
                step = (dy + dx) < 0 ? -1 : (dy + dx) > 0 ? 1 : 0;
            if (step && !grp->tabs.empty()) {
                grp->win->focus_group(grp->index);
                grp->win->cycle_tab(step);
            }
            return true;
        }), g.get());
        groups.push_back(std::move(g));
    }
    return *groups[index];
}

// The editors, the minimap and the scroll bar of a group.
void Window::build_sheet(Group &g) {
    g.sheet = std::make_unique<Sheet>();
    g.sheet->group = &g;
    Sheet *sheet = g.sheet.get();
    GtkWidget *row = g.row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    g_object_ref_sink(row);  // Kept while no pane shows it.
    // Over the text, the minimap and the scroll bars of a pane that is not
    // the selected one. Both ways of mixing give the page its other colour
    // and leave text, which is far from the page's, nearly as it is. New
    // colours for the styles would wrap a long file again on every change.
    g_signal_connect_after(row, "draw", callback([](GtkWidget *w, cairo_t *cr, Sheet *sheet) -> gboolean {
        const Group *grp = sheet->group;
        if (!grp->aside) return false;
        const theme::Page &page = page_for(grp->view->paper);
        const unsigned to = theme::unselected(page.back, theme::now.page.back);
        const auto part = [&](int shift) {
            const double was = page.back >> shift & 255, is = to >> shift & 255;
            return page.light() ? is / std::max(was, 1.0) : (is - was) / std::max(255 - was, 1.0);
        };
        cairo_set_operator(cr, page.light() ? CAIRO_OPERATOR_MULTIPLY : CAIRO_OPERATOR_SCREEN);
        cairo_set_source_rgb(cr, part(16), part(8), part(0));
        cairo_rectangle(cr, 0, 0, gtk_widget_get_allocated_width(w), gtk_widget_get_allocated_height(w));
        cairo_fill(cr);
        cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
        return false;
    }), sheet);
    g.stack = gtk_stack_new();
    gtk_box_pack_start(GTK_BOX(row), g.stack, true, true, 0);
    g.view = &add_view(g);
    build_minimap(g);
    gtk_box_pack_start(GTK_BOX(row), g.map->frame, false, false, 0);
    // The editors' own scrollbars are hidden: this one sits right of the
    // minimap, at the window's edge, as in Sublime.
    g.vadj = gtk_adjustment_new(0, 0, 1, 1, 1, 1);
    g.vbar = gtk_scrollbar_new(GTK_ORIENTATION_VERTICAL, g.vadj);
    gtk_widget_set_name(g.vbar, "vbar");
    gtk_box_pack_start(GTK_BOX(row), g.vbar, false, false, 0);
    build_scroll_marks(g);
    g_signal_connect(g.vadj, "value-changed", callback([](GtkAdjustment *adj, Sheet *sheet) {
        Group *grp = sheet->group;
        if (grp->vbar_busy) return;
        const auto line = static_cast<sptr_t>(gtk_adjustment_get_value(adj) + 0.5);
        if (line == grp->view->edit.send(SCI_GETFIRSTVISIBLELINE)) return;
        grp->view->moved = true;
        grp->view->edit.send(SCI_SETFIRSTVISIBLELINE, line);
    }), sheet);
    g_signal_connect(g.stack, "size-allocate", callback([](GtkWidget *, GdkRectangle *, Sheet *sheet) {
        // The number of lines on screen changed: follow it once laid out.
        g_idle_add_full(G_PRIORITY_HIGH_IDLE + 30, [](gpointer data) -> gboolean {
            Group *gr = static_cast<Sheet *>(data)->group;
            if (!gr->win->closed) gr->win->sync_vbar(*gr);
            return G_SOURCE_REMOVE;
        }, sheet, nullptr);
    }), sheet);
    apply_look(g, true);
}

void Window::focus_group(int index) {
    if (Group *side = group_at_index(index); side && side->home) {
        bring_forward(*side);
        index = side->home->index;
    }
    if (index >= columns || index < 0) return;
    if (index != focus) copilot_hide();
    focus = index;
    mark_pane();
    gtk_widget_grab_focus(groups[index]->view->edit.widget);
    title();
    refresh();
}

void Window::apply_look(Group &g, bool force) {
    const Language lang = g.shown && !g.shown->reduced && !force_plain ? g.shown->lang : Language::Plain;
    // A new tab is a text file that has no name yet.
    const bool fresh = g.shown && g.shown->untitled && g.shown->path.empty() && g.shown->lang == Language::Plain;
    const bool paper = g.shown && !g.shown->results && !g.shown->repl && (fresh || on_paper(g.shown->path, lang));
    View &v = *g.view;
    // The scroll bar and the frame of the minimap belong to the group, whose
    // tabs may have different pages, and go with the one shown.
    auto shade = [&](GtkWidget *w) {
        auto *context = gtk_widget_get_style_context(w);
        if (paper) gtk_style_context_add_class(context, "light");
        else gtk_style_context_remove_class(context, "light");
    };
    shade(g.vbar);
    if (g.map) shade(g.map->frame);
    if (!force && v.styled && v.style_lang == lang && v.paper == paper && v.look_version == look_version) return;
    v.edit.configure(settings.get(lang).look, paper);
    v.edit.colors(lang, paper, slanted);
    v.styled = true;
    v.style_lang = lang;
    v.paper = paper;
    v.look_version = look_version;
    shade(v.edit.widget);
}

// Find Results carry their own line numbers.
void Window::set_margins(Group &g) {
    const Buffer *b = g.shown;
    const bool plain = b && (b->results || b->repl);
    g.view->edit.show_numbers(!(b && b->results) && settings.get(g.view->style_lang).look.numbers, !plain && settings.mini_diff,
                              b && b->bookmarked);
    // Arrows only where a file of this kind can have blocks.
    const bool folds = b && !plain && !b->reduced && settings.fold_buttons && b->lang != Language::Plain && b->lang != Language::Csv;
    g.view->edit.show_folds(settings.fold_buttons, folds && g.view->fold_arrows);
    symbol_room(*g.view, b);
}

// Takes the theme of the settings, for the window and everything drawn in it.
bool Window::apply_theme() {
    const std::string &name = theme_tried.empty() ? settings.theme : theme_tried;
    std::vector<IniProblem> problems;
    const gint64 began = g_get_monotonic_time();
    const theme::Palette wanted = read_theme(name, problems);
    const long read_us = long(g_get_monotonic_time() - began);
    if (style && wanted == theme::now) return false;
    theme::now = wanted;
    const bool fresh = !style;
    if (fresh) style = gtk_css_provider_new();
    gtk_css_provider_load_from_data(style, style_sheet().c_str(), -1, nullptr);
    if (trace) std::fprintf(stderr, "theme %s read_us=%ld\n", name.c_str(), read_us);
    if (fresh) {
        // Filled first: loading into one already in use styles every widget twice.
        gtk_style_context_add_provider_for_screen(gtk_widget_get_screen(window), GTK_STYLE_PROVIDER(style),
                                                  GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
        return true;
    }
    hide_hover();
    hide_signature();
    hide_detail();
    icons.clear();  // Folders are drawn in its colours.
    gtk_widget_queue_draw(window);
    return true;
}

void Window::restyle() {
    ++look_version;
    for (Group *g : every_group()) {
        apply_look(*g, true);
        set_margins(*g);
        g->view->edit.removal_shape = 0;  // The font may be another.
        if (g->shown && g->shown->base) g->view->edit.shape_removals();
        minimap_follow(*g);
    }
    style_terminals();
    if (build_view) style_output(*build_view);
    if (notes_view) fill_messages();
}

void Window::apply_settings() {
    apply_theme();
    restyle();
    csv_settings();
    apply_sidebar_font();
    place_terminal_tabs();
    followed.clear();
    follow_file();
    schedule_changes(false);
    schedule_branch(true);
    ++spell_generation;
    schedule_spell(60);
    refresh();
}

// GTK Scintilla always shows a horizontal scrollbar when not wrapping, and
// only tracks the widths of lines it has painted while it is shown. Like
// Sublime, show it only when a line does not fit, and end it where the widest
// line of the file does.
void Window::update_hscroll(Group &g) {
    Buffer *b = g.shown;
    View &v = *g.view;
    Editor &e = v.edit;
    bool need = false;
    if (b && !e.send(SCI_GETWRAPMODE)) {
        GtkAllocation a;
        gtk_widget_get_allocation(e.widget, &a);
        if (a.width < 100) return;  // Not laid out yet, or too narrow to tell.
        // A layout change paints at passing widths for a moment: decide once
        // it settles (see layout_changed).
        if (g_get_monotonic_time() < layout_settle_us) return;
        const int offset = static_cast<int>(e.send(SCI_GETXOFFSET));
        const int left = static_cast<int>(e.send(SCI_POINTXFROMPOSITION, 0, 0)) + offset;
        const int page = a.width - left - static_cast<int>(e.send(SCI_GETMARGINRIGHT));
        const int spare = static_cast<int>(e.send(SCI_TEXTWIDTH, STYLE_DEFAULT, std::string("0")));  // For the caret.
        const bool known = b->measured == b->revision;
        if (!known) measure_lines(b);
        const std::array<size_t, 4> wanted{b->serial, b->measured, size_t(zoom + 100), v.look_version};
        if (known && v.content_for != wanted) {
            // Laying out a very long line takes long, and its columns say enough.
            if (b->widest_columns > 20000) {
                v.content = static_cast<int>(std::min<sptr_t>(INT_MAX / 2, b->widest_columns * spare));
            } else {
                const sptr_t from = e.send(SCI_POSITIONFROMLINE, b->widest_line), to = e.send(SCI_GETLINEENDPOSITION, b->widest_line);
                v.content = static_cast<int>(e.send(SCI_POINTXFROMPOSITION, 0, to) - e.send(SCI_POINTXFROMPOSITION, 0, from));
            }
            v.content_for = wanted;
        }
        // Lines on the screen can be wider than their columns say, and the
        // text may have changed since the file was measured.
        const sptr_t top = e.send(SCI_GETFIRSTVISIBLELINE), rows = e.send(SCI_LINESONSCREEN) + 1, lines = e.send(SCI_GETLINECOUNT);
        int seen = 0;
        for (sptr_t row = top; row < top + rows; ++row) {
            const sptr_t line = e.send(SCI_DOCLINEFROMVISIBLE, row);
            if (line >= lines) break;
            const sptr_t end = e.send(SCI_GETLINEENDPOSITION, line);
            seen = std::max(seen, static_cast<int>(e.send(SCI_POINTXFROMPOSITION, 0, end)) + offset - left);
        }
        if (known) v.content = std::max(v.content, seen);
        else v.content = std::max({v.content, seen, b->wide ? b->widest_px - spare : 0});
        const int width = v.content + spare;
        need = width > page;
        b->widest_px = width;
        // Until the file is measured, only grow: the bar must not jump.
        if (const auto now = e.send(SCI_GETSCROLLWIDTH); width != now && (known || width > now)) {
            e.send(SCI_SETSCROLLWIDTH, static_cast<uptr_t>(std::max(1, width)));
            if (trace) std::fprintf(stderr, "scroll width group=%d %d page=%d\n", g.index, width, page);
        }
        if (const int most = std::max(0, width - page); known && offset > most)
            e.send(SCI_SETXOFFSET, static_cast<uptr_t>(most));  // The wide lines went.
        b->wide = need;
    }
    if (need != v.hscroll) {
        v.hscroll = need;
        e.send(SCI_SETHSCROLLBAR, need);
        if (trace) std::fprintf(stderr, "hscroll group=%d %s\n", g.index, need ? "shown" : "hidden");
    }
}

// Looks for the widest line once typing pauses, by columns, which costs about
// a millisecond per MiB. The result reaches the views at their next paint.
void Window::measure_lines(Buffer *b) {
    if (line_scan_timer) return;
    line_scan = {};
    line_scan.serial = b->serial;
    line_scan.revision = b->revision;
    // Not right after a file appears: its first key would wait for a slice.
    // The lines on the screen are measured in the meantime.
    line_scan_after = g_get_monotonic_time() + 400000;
    line_scan_timer = g_timeout_add_full(G_PRIORITY_LOW, 60, [](gpointer data) -> gboolean {
        auto *w = static_cast<Window *>(data);
        if (g_get_monotonic_time() < w->line_scan_after || w->typing_recently()) return G_SOURCE_CONTINUE;
        if (w->measure_part()) return G_SOURCE_CONTINUE;
        w->line_scan_timer = 0;
        return G_SOURCE_REMOVE;
    }, this, nullptr);
}

// Reads for a few milliseconds. False when there is nothing left to do.
bool Window::measure_part() {
    LineScan &s = line_scan;
    Buffer *b = nullptr;
    for (auto &other : buffers)
        if (other->serial == s.serial) b = other.get();
    if (!b || !b->ready || !b->doc) return false;
    if (s.revision != b->revision) {
        const uint64_t serial = s.serial;
        s = {};
        s.serial = serial;
        s.revision = b->revision;
    }
    bool done = false;
    with_doc(b, [&](Editor &e) {
        const sptr_t length = e.send(SCI_GETLENGTH), tab = std::max<sptr_t>(1, e.send(SCI_GETTABWIDTH));
        const gint64 until = g_get_monotonic_time() + 3000;
        while (s.at < length && g_get_monotonic_time() < until) {
            // One side of the gap at a time, so that the gap stays.
            const sptr_t gap = e.send(SCI_GETGAPPOSITION);
            const sptr_t end = std::min({length, s.at + (256 << 10), s.at < gap ? gap : length});
            const auto *text = reinterpret_cast<const unsigned char *>(e.send(SCI_GETRANGEPOINTER, s.at, end - s.at));
            for (sptr_t i = 0; i < end - s.at; ++i) {
                const unsigned char c = text[i];
                if (c == '\n') {
                    if (s.columns > s.best) {
                        s.best = s.columns;
                        s.best_line = s.line;
                    }
                    s.columns = 0;
                    ++s.line;
                } else if (c == '\t') {
                    s.columns += tab - s.columns % tab;
                } else {
                    s.columns += (c & 0xc0) != 0x80;
                }
            }
            s.at = end;
        }
        done = s.at >= length;
    });
    if (!done) return true;
    if (s.columns > s.best) {
        s.best = s.columns;
        s.best_line = s.line;
    }
    b->measured = s.revision;
    // Lone CR line ends count differently here: the painted lines decide then.
    b->widest_line = b->eol == SC_EOL_CR ? 0 : s.best_line;
    b->widest_columns = b->eol == SC_EOL_CR ? 0 : s.best;
    if (trace) std::fprintf(stderr, "widest line %ld columns=%ld in %s\n", long(b->widest_line + 1), long(b->widest_columns), b->name().c_str());
    for (Group *g : every_group())
        if (g->shown == b) update_hscroll(*g);
    s = {};
    // A buffer shown elsewhere may have waited for this one.
    for (Group *g : every_group())
        if (Buffer *other = g->shown; g->index < columns && other && other->measured != other->revision && !other->wrap) {
            s.serial = other->serial;
            s.revision = other->revision;
            return true;
        }
    return false;
}

void Window::sync_vbar(Group &g) {
    if (!g.vadj) return;
    Editor &e = g.view->edit;
    const double page = std::max<sptr_t>(1, e.send(SCI_LINESONSCREEN));
    const double total = e.send(SCI_VISIBLEFROMDOCLINE, e.send(SCI_GETLINECOUNT));
    const double most = std::max(0.0, e.send(SCI_GETENDATLASTLINE) ? total - page : total - 1);
    const double top = e.send(SCI_GETFIRSTVISIBLELINE);
    GtkAdjustment *a = g.vadj;
    if (gtk_adjustment_get_value(a) == top && gtk_adjustment_get_upper(a) == most + page &&
        gtk_adjustment_get_page_size(a) == page)
        return;
    g.vbar_busy = true;
    gtk_adjustment_configure(a, top, 0, most + page, 1, std::max(1.0, page - 1), page);
    g.vbar_busy = false;
}

View &Window::add_view(Group &g) {
    auto owned = std::make_unique<View>();
    View &v = *owned;
    v.group = &g;
    gtk_widget_set_name(v.edit.widget, "buffer");
    v.edit.send(SCI_SETDOCPOINTER, 0, blank);
    v.edit.send(SCI_SETHSCROLLBAR, 0);
    v.edit.send(SCI_SETVSCROLLBAR, 0);  // The group's own scrollbar replaces it.
    v.edit.send(SCI_SETZOOM, zoom);
    g_signal_connect(v.edit.widget, "focus-out-event", callback([](GtkWidget *, GdkEvent *, View *view) -> gboolean {
        return view->group->win->palette_grabbing;  // See show_palette.
    }), &v);
    g_signal_connect(v.edit.widget, SCINTILLA_NOTIFY,
        callback([](GtkWidget *, gint, SCNotification *n, View *view) {
            view->group->win->notify(*view->group, *view, n);
        }),
        &v);
    g_signal_connect(v.edit.widget, "button-press-event", callback([](GtkWidget *, GdkEventButton *ev, View *view) -> gboolean {
        Window *w = view->group->win;
        view->moved = true;
        if (ev->button == 1 && ev->type == GDK_BUTTON_PRESS && !(ev->state & (GDK_SHIFT_MASK | GDK_CONTROL_MASK))) {
            // The sign after a folded line opens it, in whichever pane it is.
            return w->fold_click(*view->group, ev->x, ev->y);
        }
        if (ev->button != 3) return false;
        if (w->focus != view->group->index) w->focus_group(view->group->index);
        if (view->buf && view->buf->repl) w->repl_menu(*view, ev);
        else w->editor_menu(*view, ev);
        return true;
    }), &v);
    g_signal_connect(v.edit.widget, "motion-notify-event", callback([](GtkWidget *, GdkEventMotion *ev, View *view) -> gboolean {
        view->group->win->fold_pointer(*view, ev->x);
        if (ev->state & GDK_BUTTON1_MASK) view->moved = true;  // Selecting past the edge scrolls.
        return false;
    }), &v);
    g_signal_connect(v.edit.widget, "scroll-event", callback([](GtkWidget *, GdkEventScroll *, View *view) -> gboolean {
        view->moved = true;
        return false;
    }), &v);
    g_signal_connect(v.edit.widget, "leave-notify-event", callback([](GtkWidget *, GdkEventCrossing *, View *view) -> gboolean {
        view->group->win->fold_pointer(*view, -1);
        return false;
    }), &v);
    g_signal_connect_after(v.edit.widget, "draw", callback([](GtkWidget *, cairo_t *cr, View *view) -> gboolean {
        view->group->win->copilot_draw(*view, cr);
        return false;
    }), &v);
    tab_drop_target(v.edit.widget, g, true);
    gtk_container_add(GTK_CONTAINER(g.stack), v.edit.widget);
    gtk_widget_show(v.edit.widget);
    g.views.push_back(std::move(owned));
    return v;
}

void Window::release_views(Group &g, Buffer *b) {
    for (auto &v : g.views) {
        if (v.get() == g.view || !v->buf || (b && v->buf != b)) continue;
        v->edit.send(SCI_SETDOCPOINTER, 0, blank);
        v->buf = nullptr;
        v->doc = 0;
    }
}

bool Window::attach(Group &g, Buffer *b) {
    constexpr size_t most_views = 8;
    Buffer *target = b && b->ready ? b : nullptr;
    // Prefer the view already showing this buffer, then a free one, then a new
    // one, and finally the least recently shown hidden view.
    View *chosen = nullptr;
    for (auto &v : g.views)
        if (target ? v->buf == target : !v->buf) {
            if (!chosen || v.get() == g.view) chosen = v.get();
        }
    if (!chosen && target)
        for (auto &v : g.views)
            if (!v->buf) chosen = v.get();
    if (!chosen && g.views.size() < most_views) chosen = &add_view(g);
    if (!chosen)
        for (auto &v : g.views)
            if (v.get() != g.view && (!chosen || v->used < chosen->used)) chosen = v.get();
    const sptr_t doc = target ? target->doc : 0;
    const bool fresh = chosen->buf != target || chosen->doc != doc;
    if (fresh) {
        chosen->edit.send(SCI_SETDOCPOINTER, 0, target ? doc : blank);
        chosen->edit.word_spans.clear();
        // As last measured, or from its first lines on.
        chosen->edit.send(SCI_SETSCROLLWIDTH, static_cast<uptr_t>(target ? std::max(1, target->widest_px) : 1));
        chosen->content = -1;
        chosen->content_for = {};
        chosen->buf = target;
        chosen->doc = doc;
        chosen->follow = true;
        chosen->seen = {};
        chosen->moved = false;
        const bool wide = target && target->wide;
        if (wide != chosen->hscroll) {
            chosen->hscroll = wide;
            chosen->edit.send(SCI_SETHSCROLLBAR, wide);
        }
    }
    if (chosen != g.view) {
        // GtkStack sizes only its visible child. Give the incoming view the
        // current size now, so restoring a scroll position or centering a
        // jump target uses the right number of lines.
        GtkAllocation now, old;
        gtk_widget_get_allocation(g.view->edit.widget, &now);
        gtk_widget_get_allocation(chosen->edit.widget, &old);
        if (now.width > 1 && (now.width != old.width || now.height != old.height || now.x != old.x || now.y != old.y))
            gtk_widget_size_allocate(chosen->edit.widget, &now);
        const bool focused = gtk_widget_has_focus(g.view->edit.widget);
        gtk_stack_set_visible_child(GTK_STACK(g.stack), chosen->edit.widget);
        g.view = chosen;
        if (focused) gtk_widget_grab_focus(chosen->edit.widget);
    }
    chosen->used = ++view_clock;
    g.shown = target;
    room_for_old(target);
    if (target && !target->setup_done) setup(chosen->edit, target);
    apply_look(g, false);
    set_margins(g);
    if (target && target->base) chosen->edit.shape_removals();
    if (target && (target->base_stale || target->diffed != target->revision)) {
        target->changes_after = g_get_monotonic_time() + 500000;
        schedule_changes(false);
    }
    chosen->edit.send(SCI_SETWRAPMODE, target && target->wrap && !target->reduced ? SC_WRAP_WORD : SC_WRAP_NONE);
    sync_vbar(g);
    minimap_follow(g);
    if (g.index == focus) mark_words(g);
    return fresh;
}

void Window::save_state(Group &g) {
    Tab *of = tab_of(g);
    if (!of || !g.shown || g.shown != of->buf.get()) return;
    Tab &t = *of;
    t.state.anchor = g.view->edit.send(SCI_GETANCHOR);
    t.state.caret = g.view->edit.send(SCI_GETCURRENTPOS);
    t.state.line = g.view->edit.send(SCI_GETFIRSTVISIBLELINE);
    t.state.x = g.view->edit.send(SCI_GETXOFFSET);
    t.state.folds = folds_of(g.view->edit);
    t.placed = true;
}

void Window::restore_state(Group &g, Tab &t) {
    Buffer *b = t.buf.get();
    if (b->repl) {
        // Output may have come since, so an old place means nothing.
        t.placed = true;
        g.view->edit.send(SCI_SETXOFFSET, 0);
        g.view->edit.send(SCI_GOTOPOS, g.view->edit.send(SCI_GETLENGTH));
        repl_guard(b);
        return;
    }
    if (b->jump) {
        const auto [line, column] = *b->jump;
        b->jump.reset();
        const sptr_t pos = g.view->edit.send(SCI_FINDCOLUMN, std::max<sptr_t>(0, line - 1), std::max<sptr_t>(0, column - 1));
        g.view->edit.send(SCI_GOTOPOS, pos);
        if (b->jump_select) g.view->edit.send(SCI_SETSEL, pos, pos + b->jump_select);
        b->jump_select = 0;
        g.view->edit.send(SCI_VERTICALCENTRECARET);
        g.view->edit.send(SCI_CHOOSECARETX);
        t.placed = true;
        return;
    }
    if (!t.placed) {
        g.view->edit.send(SCI_GOTOPOS, 0);
        g.view->edit.send(SCI_SETXOFFSET, 0);
        t.placed = true;
        return;
    }
    restore_folds(g.view->edit, t.state.folds);
    g.view->edit.select(t.state.caret, t.state.anchor);
    g.view->edit.send(SCI_SETFIRSTVISIBLELINE, t.state.line);
    g.view->edit.send(SCI_SETXOFFSET, t.state.x);
}

bool Window::show_tab_in(Group &g) {
    Tab &t = *tab_of(g);
    const BufferPtr b = t.buf;
    if (!b->ready) {
        attach(g, nullptr);
        if (!b->loading && !b->failed) load(b);
        return false;
    }
    const bool fresh = attach(g, b.get());
    if (b->repl && !b->repl->kept.empty()) fill_repl(b);
    // A cached view kept its caret, selections and scroll position.
    if (fresh || b->jump || !t.placed) restore_state(g, t);
    return fresh;
}

void Window::show(Group &g, int index) {
    if (hover_card) hide_hover();
    hide_signature();
    hide_detail();
    copilot_hide();
    save_state(g);
    if (index < 0 || index >= static_cast<int>(g.tabs.size())) {
        show_alone(g);
        g.active = -1;
        attach(g, nullptr);
    } else if (Group *side = side_showing(g, g.tabs[index].buf.get())) {
        return bring_forward(*side);  // It is on the screen already.
    } else {
        g.active = index;
        show_tab_in(g);
        Buffer *b = g.tabs[index].buf.get();
        std::erase(g.recent, b);
        g.recent.insert(g.recent.begin(), b);
        arrange_sheets(g);
    }
    for (size_t i = 0; i < g.tabs.size(); ++i) update_tab(g, static_cast<int>(i));
    scroll_to_tab(g);
    if (g.index == focus) {
        title();
        refresh();
    }
    schedule_session();
}

void Window::select(Group &g, int index) {
    if (g.index != focus) {
        copilot_hide();
        focus = g.index;
        mark_pane();
    }
    if (index != g.active || !g.shown) show(g, index);
    settle_beside(g);
    gtk_widget_grab_focus(g.view->edit.widget);
    title();
    refresh();
}

int Window::add_tab(Group &g, BufferPtr b, int at) {
    if (!tab_slots.empty()) clear_tab_slots();
    Tab t;
    t.buf = std::move(b);
    t.box = gtk_event_box_new();
    gtk_widget_set_name(t.box, "tab");
    auto *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    gtk_widget_set_margin_start(row, 14);
    gtk_widget_set_margin_end(row, 4);
    gtk_container_add(GTK_CONTAINER(t.box), row);
    t.label = gtk_label_new("");
    gtk_label_set_ellipsize(GTK_LABEL(t.label), PANGO_ELLIPSIZE_MIDDLE);
    gtk_label_set_max_width_chars(GTK_LABEL(t.label), 28);
    t.close = gtk_button_new_with_label("×");
    gtk_widget_set_name(t.close, "close");
    gtk_button_set_relief(GTK_BUTTON(t.close), GTK_RELIEF_NONE);
    gtk_widget_set_focus_on_click(t.close, false);
    gtk_widget_set_valign(t.close, GTK_ALIGN_CENTER);
    gtk_box_pack_start(GTK_BOX(row), t.label, true, true, 0);
    gtk_box_pack_start(GTK_BOX(row), t.close, false, false, 0);
    g_object_set_data(G_OBJECT(t.box), "group", &g);
    g_object_set_data(G_OBJECT(t.close), "group", &g);
    tab_drag_source(t.box);  // Before the press handler below, which takes the press.
    g_signal_connect(t.box, "button-press-event", callback([](GtkWidget *w, GdkEventButton *ev, gpointer) -> gboolean {
        auto *grp = static_cast<Group *>(g_object_get_data(G_OBJECT(w), "group"));
        for (size_t i = 0; i < grp->tabs.size(); ++i) {
            if (grp->tabs[i].box != w) continue;
            if (ev->button == 3) {
                grp->win->tab_menu(*grp, static_cast<int>(i), ev);
            } else if (ev->button == 2) {
                grp->win->close_tab(*grp, static_cast<int>(i));
            } else if (ev->button == 1 && ev->type == GDK_2BUTTON_PRESS) {
                grp->win->keep_tab(grp->tabs[i].buf.get());
            } else if (ev->button == 1 && ev->state & GDK_CONTROL_MASK) {
                if (ev->type == GDK_BUTTON_PRESS) grp->win->toggle_beside(*grp, static_cast<int>(i));
            } else if (ev->button == 1) {
                grp->win->select(*grp, static_cast<int>(i));
                grp->win->show_alone(*grp);
            }
            return true;
        }
        return false;
    }), nullptr);
    g_signal_connect(t.close, "clicked", callback([](GtkButton *button, gpointer) {
        auto *grp = static_cast<Group *>(g_object_get_data(G_OBJECT(button), "group"));
        for (size_t i = 0; i < grp->tabs.size(); ++i)
            if (grp->tabs[i].close == GTK_WIDGET(button)) {
                grp->win->close_tab(*grp, static_cast<int>(i));
                return;
            }
    }), nullptr);
    gtk_box_pack_start(GTK_BOX(g.strip), t.box, false, false, 0);
    if (at < 0 || at > static_cast<int>(g.tabs.size())) at = static_cast<int>(g.tabs.size());
    gtk_box_reorder_child(GTK_BOX(g.strip), t.box, at);
    gtk_widget_show_all(t.box);
    g.tabs.insert(g.tabs.begin() + at, std::move(t));
    if (g.active >= at) ++g.active;
    update_tab(g, at);
    schedule_session();
    return at;
}

void Window::update_tab(Group &g, int index) {
    Tab &t = g.tabs[index];
    const Buffer *b = t.buf.get();
    set_text(t.label, b->name());
    // Shrunk tabs keep enough of the name to tell them apart; then the bar scrolls.
    gtk_label_set_width_chars(GTK_LABEL(t.label), std::min<int>(7, static_cast<int>(g_utf8_strlen(b->name().c_str(), -1))));
    set_text(gtk_bin_get_child(GTK_BIN(t.close)), b->dirty || b->gone ? "●" : "×");
    const bool active = index == g.active;
    const bool beside = std::find(g.beside.begin(), g.beside.end(), b) != g.beside.end();
    set_name(t.box, !active ? beside ? "tab-current" : "tab" : g.index == focus ? "tab-active" : "tab-current");
    // Unsaved changes underline the tab in orange, selected or not, and a file that is gone in red.
    auto *box_style = gtk_widget_get_style_context(t.box);
    for (const auto &[name, on] : {std::pair("dirty", b->dirty), {"gone", b->gone}}) {
        if (on == bool(gtk_style_context_has_class(box_style, name))) continue;
        if (on) gtk_style_context_add_class(box_style, name);
        else gtk_style_context_remove_class(box_style, name);
    }
    auto *style = gtk_widget_get_style_context(t.label);
    if (t.transient != bool(gtk_style_context_has_class(style, "transient"))) {
        if (t.transient) gtk_style_context_add_class(style, "transient");
        else gtk_style_context_remove_class(style, "transient");
    }
    const std::string tip = b->repl ? b->repl->command : b->path.empty() ? b->name() : b->path.string() + (b->gone ? "\nNot on the disk any more. Save to write it again." : "");
    gchar *old = gtk_widget_get_tooltip_text(t.box);
    if (!old || tip != old) gtk_widget_set_tooltip_text(t.box, tip.c_str());
    g_free(old);
}

// The tabs of the selected pane have the full colours and those of the others
// are darker. Their pages have another shade too, as in Sublime Text.
void Window::mark_pane() {
    for (Group *g : every_group()) {
        const bool aside = g->home ? g->home->index < columns : g->index != focus && g->index < columns;
        if (aside != std::exchange(g->aside, aside)) {
            gtk_widget_queue_draw(g->row);
            if (GtkWidget *bar = g->bar) {
                gtk_widget_queue_draw(bar);
                auto *style = gtk_widget_get_style_context(bar);
                if (aside) gtk_style_context_add_class(style, "aside");
                else gtk_style_context_remove_class(style, "aside");
            }
        }
        for (size_t i = 0; i < g->tabs.size(); ++i) update_tab(*g, static_cast<int>(i));
    }
}

void Window::update_tabs(Buffer *b) {
    for (Group *g : every_group())
        for (size_t i = 0; i < g->tabs.size(); ++i)
            if (g->tabs[i].buf.get() == b) update_tab(*g, static_cast<int>(i));
    if (active_buffer() == b) title();
}

void Window::scroll_to_tab(Group &g) {
    if (g.active < 0) return;
    g_idle_add_full(GDK_PRIORITY_REDRAW + 10, [](gpointer data) -> gboolean {
        auto *grp = static_cast<Group *>(data);
        if (grp->win->closed || grp->active < 0 || grp->active >= static_cast<int>(grp->tabs.size()))
            return G_SOURCE_REMOVE;
        GtkAllocation a;
        gtk_widget_get_allocation(grp->tabs[grp->active].box, &a);
        GtkAdjustment *adj = gtk_scrolled_window_get_hadjustment(GTK_SCROLLED_WINDOW(grp->scroller));
        const double value = gtk_adjustment_get_value(adj), page = gtk_adjustment_get_page_size(adj);
        if (a.x < value) gtk_adjustment_set_value(adj, a.x);
        else if (a.x + a.width > value + page) gtk_adjustment_set_value(adj, a.x + a.width - page);
        return G_SOURCE_REMOVE;
    }, groups[g.index].get(), nullptr);
}

bool Window::close_tab(Group &g, int index) {
    if (index < 0 || index >= static_cast<int>(g.tabs.size())) return false;
    BufferPtr b = g.tabs[index].buf;
    // The two files of the settings close with their window, which asks.
    if (kind == WindowKind::Settings && (b->path == settings_path() || b->path == defaults_path())) {
        request_quit(false);
        return false;
    }
    int views = 0;
    for (Group *other : every_group())
        for (auto &t : other->tabs) views += t.buf == b;
    // First what was asked for before: the tab would take the text with it, and
    // whether the save works decides if there is anything to ask.
    const bool reads = b->reloading && b->dirty;  // Its text was discarded.
    if (views == 1 && (under_way(b.get()) || reads || wished(Wish::SaveAs, b.get()) || wished(Wish::Revert, b.get()))) {
        wish(Wish::Close, b);
        message(b->name() + (reads ? " closes once it is read from the disk." : " closes once it is saved."));
        return true;
    }
    if (views == 1 && b->unsaved()) {
        if (!b->ready) {
            select(g, index);
            message("Review the recovered text in " + b->name() + " before closing it.");
            return false;
        }
        if (!confirm_close(b)) return wished(Wish::Close, b.get());  // With what is being saved, or not at all.
    }
    if (views == 1 && !b->path.empty() && b->label.empty()) {
        std::erase(closed_files, b->path);
        closed_files.push_front(b->path);
        if (closed_files.size() > 30) closed_files.pop_back();
    }
    drop_tab(g, index);
    if (views == 1) forget(b.get());
    return true;
}

void Window::close_tabs(Group &g, int from, const std::function<bool(const Buffer &)> &which) {
    for (int i = static_cast<int>(g.tabs.size()) - 1; i >= from; --i) {
        if (!which(*g.tabs[i].buf)) continue;
        if (!close_tab(g, i)) return;  // Cancelled.
    }
}

void Window::drop_tab(Group &g, int index) {
    if (!tab_slots.empty()) clear_tab_slots();
    // The others that are side by side with it stay.
    if (!g.sides.empty()) {
        const Buffer *b = g.tabs[index].buf.get();
        if (index == g.active) bring_forward(*last_side(g));
        if (Group *side = side_showing(g, b)) {
            leave_beside(*side);
            beside_changed(g);
        }
    }
    const bool was_active = index == g.active;
    if (was_active) save_state(g);
    Buffer *b = g.tabs[index].buf.get();
    gtk_widget_destroy(g.tabs[index].box);
    g.tabs.erase(g.tabs.begin() + index);
    std::erase(g.recent, b);
    if (g.active > index) {
        --g.active;
    } else if (was_active) {
        int next = -1;
        for (Buffer *r : g.recent) {
            for (size_t i = 0; i < g.tabs.size() && next < 0; ++i)
                if (g.tabs[i].buf.get() == r) next = static_cast<int>(i);
            if (next >= 0) break;
        }
        if (next < 0 && !g.tabs.empty()) next = std::min(index, static_cast<int>(g.tabs.size()) - 1);
        g.active = -1;
        show(g, next);
    }
    release_views(g, b);
    if (g.index == focus) {
        title();
        refresh();
    }
    schedule_session();
}

void Window::reorder_tab(Group &g, int from, int to) {
    const int count = static_cast<int>(g.tabs.size());
    to = std::clamp(to, 0, count - 1);
    if (from == to || from < 0 || from >= count) return;
    Buffer *active = g.active >= 0 ? g.tabs[g.active].buf.get() : nullptr;
    Tab t = std::move(g.tabs[from]);
    g.tabs.erase(g.tabs.begin() + from);
    g.tabs.insert(g.tabs.begin() + to, std::move(t));
    gtk_box_reorder_child(GTK_BOX(g.strip), g.tabs[to].box, to);
    for (int i = 0; i < count; ++i)
        if (g.tabs[i].buf.get() == active) g.active = i;
    for (int i = 0; i < count; ++i) update_tab(g, i);
    arrange_sheets(g);
    schedule_session();
}

void Window::move_tab(int from, int index, int to) {
    if (from == to || index < 0) return;
    if (to >= columns) ensure_groups(to + 1);
    Group &source = *groups[from];
    Group &target = ensure_group(to);
    BufferPtr b = source.tabs[index].buf;
    save_state(source);
    for (Group *side : source.sides) save_state(*side);
    const Tab copy = source.tabs[index];
    int at = -1;
    for (size_t i = 0; i < target.tabs.size(); ++i)
        if (target.tabs[i].buf == b) at = static_cast<int>(i);
    if (at < 0) {
        at = add_tab(target, b);
        target.tabs[at].state = copy.state;
        target.tabs[at].placed = copy.placed;
    }
    drop_tab(source, index);
    select(target, at);
}

void Window::cycle_tab(int step) {
    Group &g = current();
    const int n = static_cast<int>(g.tabs.size());
    if (!n) return;
    show(g, ((g.active < 0 ? 0 : g.active) + step % n + n) % n);
    settle_beside(g);
}

Buffer *Window::active_buffer() {
    Group &g = current();
    if (g.active < 0 || g.active >= static_cast<int>(g.tabs.size())) return nullptr;
    return g.tabs[g.active].buf.get();
}

Group *Window::group_showing(Buffer *b) {
    for (Group *g : every_group())
        if (g->shown == b) return g;
    return nullptr;
}

void Window::title() {
    const Buffer *b = active_buffer();
    std::string text = !b ? "" : b->path.empty() ? b->name() : home_path(b->path);
    if (b && b->unsaved()) text = "* " + text;
    if (!project_root.empty() || !project_file.empty()) {
        const std::string folder = project_file.empty() ? project_root.filename().string() : project_file::title(project_file);
        text = text.empty() ? folder : text + " (" + folder + ")";
    }
    gtk_window_set_title(GTK_WINDOW(window), ((text.empty() ? "" : text + " - ") + "STC").c_str());
    follow_file();
    open_files_soon();
}

void Window::refresh() {
    Group &g = current();
    Buffer *b = g.shown;
    sync_scope();
    find_in_shown();
    show_hard_wrap();
    set_clickable(branch_box, !settings.git_click.empty());
    if (b != status_shown) {
        schedule_python_status();
        schedule_spell(60);
        read_branch();
        schedule_branch(false);
    }
    if (!b) {
        const Buffer *pending = active_buffer();
        set_text(mode, pending ? language_name(pending->lang) : "");
        set_text(indent_label, "");
        for (GtkWidget *w : {indent_button, encoding_button}) gtk_widget_hide(w);
        gtk_widget_set_visible(mode_button, pending != nullptr);
        set_clickable(mode_button, false);
        set_text(position, "");
        show_counts();
        return;
    }
    note_place();
    std::string m = language_name(b->reduced || force_plain ? Language::Plain : b->lang);
    if (b->results) m = "Find Results";
    else if (b->repl) m = b->repl->ended ? "Python · ended" : "Python";
    else if (b->preview) m += " · read-only";
    const bool table = b->lang == Language::Csv && !b->reduced && !force_plain;
    if (table) m += " · " + csv::separator_name(b->table.separator);
    if (trace && m != gtk_label_get_text(GTK_LABEL(mode))) std::fprintf(stderr, "mode %s\n", m.c_str());
    set_text(mode, m);
    const auto tab = g.view->edit.send(SCI_GETTABWIDTH);
    set_text(indent_label, g.view->edit.send(SCI_GETUSETABS) ? "Tab Size: " + std::to_string(tab)
                                                       : "Spaces: " + std::to_string(tab));
    const auto pos = g.view->edit.send(SCI_GETCURRENTPOS);
    const auto count = g.view->edit.send(SCI_GETSELECTIONS);
    const std::string field = table && count == 1 ? csv_field(g.view->edit, b, pos, false) : "";
    if (trace && !field.empty() && !std::string_view(gtk_label_get_text(GTK_LABEL(position))).starts_with(field + "   "))
        std::fprintf(stderr, "at %s\n", field.c_str());
    set_text(position, count > 1 ? std::to_string(count) + " selections"
        : (field.empty() ? "" : field + "   ") + "Ln " + std::to_string(1 + g.view->edit.send(SCI_LINEFROMPOSITION, pos))
            + ", Col " + std::to_string(1 + g.view->edit.send(SCI_GETCOLUMN, pos)));
    set_text(encoding, charset_label(b->charset, b->bom));
    const bool file = !b->repl && !b->results;
    for (GtkWidget *w : {indent_button, encoding_button}) gtk_widget_set_visible(w, file);
    gtk_widget_show(mode_button);
    set_clickable(mode_button, file);
    set_clickable(encoding_button, !b->preview);
    show_counts();
}

// An item of the bar at the bottom that a click does something with. Without a
// window of its own, or else GTK misplaces its menu.
GtkWidget *Window::bar_item(const char *name, void (*click)(Window *)) {
    auto *item = gtk_event_box_new();
    gtk_event_box_set_visible_window(GTK_EVENT_BOX(item), false);
    gtk_widget_set_name(item, name);
    gtk_style_context_add_class(gtk_widget_get_style_context(item), "item");
    set_clickable(item, true);
    auto *text = gtk_label_new("");
    gtk_label_set_ellipsize(GTK_LABEL(text), PANGO_ELLIPSIZE_END);
    gtk_widget_show(text);
    gtk_container_add(GTK_CONTAINER(item), text);
    gtk_widget_set_no_show_all(item, true);
    gtk_box_pack_start(GTK_BOX(bottom_bar), item, false, false, 0);
    g_object_set_data(G_OBJECT(item), "click", reinterpret_cast<gpointer>(click));
    g_signal_connect(item, "button-press-event", callback([](GtkWidget *w, GdkEventButton *ev, Window *win) -> gboolean {
        if (ev->type == GDK_BUTTON_PRESS && ev->button == 1 && gtk_style_context_has_class(gtk_widget_get_style_context(w), "clickable"))
            reinterpret_cast<void (*)(Window *)>(g_object_get_data(G_OBJECT(w), "click"))(win);
        return true;
    }), this);
    light_up(item);
    return item;
}

// GTK does this for buttons only.
void Window::light_up(GtkWidget *item) {
    gtk_widget_add_events(item, GDK_ENTER_NOTIFY_MASK | GDK_LEAVE_NOTIFY_MASK);
    for (const char *event : {"enter-notify-event", "leave-notify-event"})
        g_signal_connect(item, event, callback([](GtkWidget *w, GdkEventCrossing *ev, gpointer) -> gboolean {
            if (ev->type == GDK_ENTER_NOTIFY) gtk_widget_set_state_flags(w, GTK_STATE_FLAG_PRELIGHT, false);
            else gtk_widget_unset_state_flags(w, GTK_STATE_FLAG_PRELIGHT);
            return false;
        }), nullptr);
    if (!trace) return;
    g_signal_connect(item, "state-flags-changed", callback([](GtkWidget *w, GtkStateFlags before, gpointer) {
        const bool lit = gtk_widget_get_state_flags(w) & GTK_STATE_FLAG_PRELIGHT;
        if (lit != bool(before & GTK_STATE_FLAG_PRELIGHT)) std::fprintf(stderr, "bar item %s lit=%d\n", gtk_widget_get_name(w), lit);
    }), nullptr);
    g_signal_connect(item, "size-allocate", callback([](GtkWidget *w, GdkRectangle *a, gpointer) {
        std::fprintf(stderr, "bar item %s at x=%d\n", gtk_widget_get_name(w), a->x + a->width / 2);
    }), nullptr);
}

// Whether an item looks like one to click, and lights up under the pointer.
void Window::set_clickable(GtkWidget *item, bool on) {
    auto *style = gtk_widget_get_style_context(item);
    if (on) gtk_style_context_add_class(style, "clickable");
    else gtk_style_context_remove_class(style, "clickable");
}

void set_shrinking(GtkWidget *label, const std::string &text, int least) {
    if (text == gtk_label_get_text(GTK_LABEL(label))) return;
    gtk_label_set_text(GTK_LABEL(label), text.c_str());
    gtk_label_set_width_chars(GTK_LABEL(label), static_cast<int>(std::min<glong>(least, g_utf8_strlen(text.c_str(), -1))));
}

void Window::message(const std::string &text) {
    note("", text, sounds_wrong(text));
    brief_message(text);
}

// One that the list of messages does not keep.
void Window::brief_message(const std::string &text) {
    set_shrinking(status, text, 16);
    gtk_widget_set_tooltip_text(status, (text + "\nClick to list the messages before it.").c_str());
    message_shown = true;
    set_clickable(said, true);
    gtk_widget_show(said);
    show_counts();
    // Without room for both, the counts wait until the message is gone.
    gtk_widget_show(counts);
    int least = 0, wanted = 0, width = 0;
    gtk_widget_get_preferred_width(bottom_bar, &least, &wanted);
    gtk_window_get_size(GTK_WINDOW(window), &width, nullptr);
    gtk_widget_set_visible(counts, wanted <= width);
    if (trace && wanted > width) std::fputs("counts wait\n", stderr);
    if (trace) std::fprintf(stderr, "message %s\n", text.c_str());
    if (message_timer) g_source_remove(std::exchange(message_timer, 0));
    message_ms = 5000 + 60 * static_cast<int>(text.size());
    // One that comes while you are in another window waits until you are back.
    // A menu or a dialog has the focus for a moment only.
    if (gtk_window_is_active(GTK_WINDOW(window)) || g_get_monotonic_time() - last_active_us < 2 * G_USEC_PER_SEC) time_message();
}

void Window::clear_message() {
    if (message_timer) g_source_remove(std::exchange(message_timer, 0));
    message_ms = 0;
    if (!std::exchange(message_shown, false)) return;
    set_clickable(said, false);
    gtk_widget_hide(said);
    gtk_widget_set_tooltip_text(status, nullptr);
    set_shrinking(status, "", 16);
    gtk_widget_show(counts);
    show_counts();
}

// Takes the message away once there was time to read it.
void Window::time_message() {
    if (closed || message_timer || !message_ms) return;
    message_timer = g_timeout_add_full(G_PRIORITY_LOW, static_cast<guint>(message_ms), [](gpointer data) -> gboolean {
        auto *w = static_cast<Window *>(data);
        if (w->typing_recently()) {
            w->message_timer = 0;
            w->message_ms = 300;
            w->time_message();
            return G_SOURCE_REMOVE;
        }
        w->message_timer = w->message_ms = 0;
        w->clear_message();
        if (w->trace) std::fputs("message gone\n", stderr);
        return G_SOURCE_REMOVE;
    }, this, nullptr);
}

void Window::set_dirty(Buffer *b, bool dirty) {
    if (b->dirty == dirty || b->repl) return;
    if (dirty) keep_tab(b);  // An edited preview stays open.
    b->dirty = dirty;
    update_tabs(b);
    mark_tree_soon();
    if (!dirty) {
        if (!b->gone) journal_clean(b);
    } else if (!b->gen) {
        b->need_base = true;
        schedule_flush();
    }
}

// The text of a file that is not on the disk any more is kept like unsaved
// changes. It is not dirty: if the file comes back, that is what the tab shows.
void Window::set_gone(Buffer *b, bool gone) {
    if (b->gone == gone) return;
    b->gone = gone;
    if (trace) std::fprintf(stderr, "gone %s %d\n", b->name().c_str(), int(gone));
    if (gone) keep_tab(b);
    update_tabs(b);
    if (gone && !b->preview && !b->gen) {
        b->need_base = true;
        schedule_flush();
    } else if (!gone && !b->dirty) {
        journal_clean(b);
    }
}

void Window::set_line_ends(Buffer *b, const Editor &e, int eol) {
    e.send(SCI_SETEOLMODE, static_cast<uptr_t>(eol));
    if (b->eol == eol) return;
    b->eol = eol;
    b->need_base = true;  // The journal names it beside the text.
}

void Window::put_save_point(const Buffer *b, const Editor &e) {
    e.send(SCI_SETUNDOSAVEPOINT, static_cast<uptr_t>(b->queued ? b->queued->at : b->save_mark->at));
}

// The text of this moment is what a save writes. Undo and Redo may leave it
// and come back meanwhile, and later too, so Scintilla has to know the point.
void Window::mark_save(Buffer *b, Editor &e) {
    const int before = b->save_mark ? b->save_mark->before : static_cast<int>(e.send(SCI_GETUNDOSAVEPOINT));
    b->save_mark = {before, static_cast<int>(e.send(SCI_GETUNDOCURRENT))};
    put_save_point(b, e);
}

void Window::end_save_mark(Buffer *b, bool saved) {
    if (!b->save_mark) return;
    const auto mark = *std::exchange(b->save_mark, std::nullopt);
    bool differs = false;
    with_doc(b, [&](Editor &e) {
        e.send(SCI_SETUNDOSAVEPOINT, static_cast<uptr_t>(saved ? mark.at : mark.before));
        differs = e.send(SCI_GETMODIFY);
    });
    set_dirty(b, differs);
}

// An edit after Undo takes the place of the steps from there on.
void Window::note_step(Buffer *b, const Editor &e, int kind) {
    if ((!b->save_mark && !b->agreed) || kind & (SC_PERFORMED_UNDO | SC_PERFORMED_REDO)) return;
    const auto now = static_cast<int>(e.send(SCI_GETUNDOCURRENT));
    if (b->agreed && now <= b->agreed->at) b->agreed->at = -1;
    if (!b->save_mark) return;
    for (int *step : {&b->save_mark->before, &b->save_mark->at, b->queued ? &b->queued->at : nullptr})
        if (step && now <= *step) *step = -1;
}

void Window::notify(Group &g, View &view, SCNotification *n) {
    // Hidden views share documents with visible ones; only the visible view
    // of each group reports changes.
    constexpr int text = SC_MOD_INSERTTEXT | SC_MOD_DELETETEXT;
    if (n->nmhdr.code == SCN_MODIFIED && (n->modificationType & text)) view.edit.word_spans.clear();  // They held another text.
    if (&view != g.view) return;
    switch (n->nmhdr.code) {
    case SCN_SAVEPOINTLEFT:
        if (g.shown) set_dirty(g.shown, true);
        break;
    case SCN_SAVEPOINTREACHED:
        // The text a save is still writing is not on the disk yet.
        if (g.shown && !g.shown->save_mark) set_dirty(g.shown, false);
        break;
    case SCN_UPDATEUI:
        // Content also stands for diagnostics and marks, which leave the text as it was.
        if (hover_card && (n->updated & (SC_UPDATE_SELECTION | SC_UPDATE_V_SCROLL | SC_UPDATE_H_SCROLL))) hide_hover();
        if (g.index == focus && (n->updated & (SC_UPDATE_SELECTION | SC_UPDATE_CONTENT))) refresh();
        if (n->updated & (SC_UPDATE_V_SCROLL | SC_UPDATE_CONTENT)) {
            minimap_sync(g);
            sync_vbar(g);
            if ((n->updated & SC_UPDATE_CONTENT) && g.shown && g.shown->highlighted) gtk_widget_queue_draw(g.vbar);
        }
        if (n->updated & SC_UPDATE_SELECTION) {
            view.edit.check_words();
            show_folded_caret(g);
            minimap_selection(g);
            if (g.index == focus) mark_words(g);
            check_selected(g);
        }
        if (n->updated & (SC_UPDATE_SELECTION | SC_UPDATE_CONTENT)) match_brackets(view);
        if (signature_open >= 0 && g.index == focus) {
            if (n->updated & SC_UPDATE_V_SCROLL) place_signature(g);
            if (n->updated & (SC_UPDATE_SELECTION | SC_UPDATE_CONTENT)) signature_soon(50);
        }
        if ((n->updated & SC_UPDATE_SELECTION) && g.shown && g.shown->repl) repl_guard(g.shown);
        if ((n->updated & SC_UPDATE_V_SCROLL) && g.shown && g.shown->repl) repl_looked(view);
        if (copilot && g.index == focus && (n->updated & (SC_UPDATE_SELECTION | SC_UPDATE_CONTENT))) copilot_sync();
        break;
    case SCN_MODIFIED:
        minimap_changed(g, *n);
        if ((n->modificationType & SC_MOD_BEFOREDELETE) && g.shown && group_showing(g.shown) == &g) cut_bookmarks(g.shown, view.edit, n);
        if ((n->modificationType & SC_MOD_CONTAINER) && g.shown) {
            const auto step = LineEndStep::of(n->token);
            set_line_ends(g.shown, view.edit, n->modificationType & SC_PERFORMED_UNDO ? step.from : step.to);
        }
        if (n->modificationType & (SC_MOD_INSERTTEXT | SC_MOD_DELETETEXT)) {
            if (hover_card) hide_hover();
            Buffer *b = g.shown;
            if (b && view.pasting) {
                const bool in = n->modificationType & SC_MOD_INSERTTEXT;
                for (auto &piece : b->pasted)
                    if (piece.first >= n->position) piece.first = std::max(n->position, piece.first + (in ? n->length : -n->length));
                if (in) b->pasted.emplace_back(n->position, n->length);
            }
            if (!b || group_showing(b) != &g) break;  // Record each change once.
            keep_opened(b, view.edit, n);
            ++b->revision;
            ++revision;
            note_step(b, view.edit, n->modificationType);
            shift_places(b, n);
            shift_bookmarks(b, view.edit, n);
            shift_scope(b, n);
            if (Repl *r = b->repl.get()) {
                if (r->writing) break;
                // Text dropped or pasted into the output moves the input along.
                if (n->position < r->output_end)
                    r->output_end += n->modificationType & SC_MOD_INSERTTEXT ? n->length
                                                                             : -std::min(n->length, r->output_end - n->position);
            }
            // Results streaming into Find Results are not typing; leave the key trace to the edit.
            if (!b->results) changed = true;
            journal_record(b, n);
            matches_edited(g);
            last_typed_us = g_get_monotonic_time();
            if (b->base || !b->open_hunks.empty()) schedule_changes(false);
            if (b->user_settings || (b->lang == Language::Csv && !b->diagnostics.empty())) recheck_soon();
            lint_soon(b);
            if (b->workspace) lsp_record(b, view.edit, n);
            else if (!b->diagnostics.empty() || !b->fields.empty()) shift_positions(b, n);
            schedule_spell(400);
            if (copilot) copilot_edited(b, n);
            if (latex_fresh_shown && (b->lang == Language::LaTeX || b->lang == Language::BibTeX)) {
                latex_fresh_shown = false;
                schedule_python_status();  // The PDF is now stale.
            }
            // Keep frame scheduling alive through short pauses in typing,
            // without queueing redraws: the next key is then painted sooner.
            view.last_edit = g_get_monotonic_time();
            if (!view.tick) {
                view.tick = gtk_widget_add_tick_callback(view.edit.widget,
                    [](GtkWidget *, GdkFrameClock *, gpointer data) -> gboolean {
                        auto *v = static_cast<View *>(data);
                        if (g_get_monotonic_time() - v->last_edit < 100000) return G_SOURCE_CONTINUE;
                        return G_SOURCE_REMOVE;
                    }, &view, [](gpointer data) {
                        // Also runs when the widget is destroyed at quit.
                        static_cast<View *>(data)->tick = 0;
                    });
            }
        }
        break;
    case SCN_MARGINCLICK: {
        const sptr_t line = view.edit.line_of(n->position);
        if (n->margin == fold_margin) fold_line(g, line, view.edit.send(SCI_GETFOLDEXPANDED, line));
        else if (n->margin == change_margin && (view.edit.send(SCI_MARKERGET, line) & change_marks)) toggle_inline_diff(line);
        break;
    }
    case kCopied:
        note_copy({std::string(n->text, static_cast<size_t>(n->length)), *reinterpret_cast<const std::vector<std::string> *>(n->lParam)});
        break;
    case kPasting:
        if (!g.shown || !g.shown->hard_wrap) break;
        g.shown->pasted.clear();
        view.pasting = true;
        break;
    case kPasted:
        if (std::exchange(view.pasting, false) && g.shown) hard_wrap_pasted(g.shown, view.edit);
        break;
    case SCN_CHARADDED:
        if (copilot && g.index == focus) copilot_sync();  // Before the text is drawn.
        if (g.shown && g.shown->hard_wrap && n->characterSource != SC_CHARACTERSOURCE_TENTATIVE_INPUT) hard_wrap_typed(g.shown, view.edit, n->ch);
        if (g.shown && g.shown->lang == Language::Python && !g.shown->repl && settings.python.auto_complete) {
            const int ch = n->ch;
            const bool word = g_ascii_isalnum(ch) || ch == '_' || ch >= 0x80;
            if (view.edit.send(SCI_AUTOCACTIVE) && word) {
                completion_typed(g);  // Narrow the list already shown.
            } else if (view.edit.send(SCI_AUTOCACTIVE) && ch != '.') {
                view.edit.send(SCI_AUTOCCANCEL);  // The word is over.
            } else if (ch == '.' || word) {
                // Ask shortly after typing pauses, or at once after a dot.
                if (completion_timer) g_source_remove(completion_timer);
                completion_timer = g_timeout_add(ch == '.' ? 1 : 120, [](gpointer data) -> gboolean {
                    auto *w = static_cast<Window *>(data);
                    w->completion_timer = 0;
                    w->complete(false);
                    return G_SOURCE_REMOVE;
                }, this);
            }
        } else if (g.shown && g.shown->lang == Language::LaTeX) {
            if (settings.latex.auto_complete) latex_char_added(g, n->ch);
        } else if (general(g.shown)) {
            server_char_added(g, n->ch);
        }
        break;
    case SCN_AUTOCSELECTION:
        completion_selected(g);
        break;
    case SCN_USERLISTSELECTION:
        spell_selected(g, n);
        break;
    case SCN_AUTOCSELECTIONCHANGE:
        if (!completion_native) detail_soon();
        break;
    case SCN_AUTOCCANCELLED:
        completion_shown.clear();
        hide_detail();
        break;
    case SCN_DWELLSTART:
        if (n->position >= 0 && g.shown && g.shown->lang == Language::Python &&
            gtk_window_has_toplevel_focus(GTK_WINDOW(window))) {
            show_hover(g, n->position, true);
        } else if (n->position >= 0 && g.shown && g.shown->lang == Language::Csv && settings.csv.show_hover &&
                   gtk_window_has_toplevel_focus(GTK_WINDOW(window))) {
            if (const std::string tip = csv_field(view.edit, g.shown, n->position, true); !tip.empty()) {
                view.edit.send(SCI_CALLTIPSHOW, n->position, tip);
                if (trace) std::fprintf(stderr, "hover tip %s\n", tip.c_str());
            }
        } else if (n->position >= 0 && general(g.shown)) {
            // Problems first, then a formula or figure, then what the server knows.
            const auto &all = g.shown->diagnostics;
            const bool problem = std::any_of(all.begin(), all.end(), [&](const Diagnostic &d) {
                return n->position >= d.start && n->position <= std::max(d.end, d.start + 1);
            });
            if (gtk_window_has_toplevel_focus(GTK_WINDOW(window)) && (problem || !show_preview(g, n->position, true)))
                show_hover(g, n->position, true);
        } else if (n->position >= 0 && g.shown) {
            // Build problems in LaTeX and BibTeX files.
            bool told = false;
            for (const auto &d : g.shown->diagnostics) {
                if (n->position < d.start || n->position > std::max(d.end, d.start + 1)) continue;
                const std::string tip = d.message + "  (" + d.source + ")";
                view.edit.send(SCI_CALLTIPSHOW, n->position, tip);
                if (trace) std::fprintf(stderr, "hover tip %s\n", tip.c_str());
                told = true;
                break;
            }
            if (!told && gtk_window_has_toplevel_focus(GTK_WINDOW(window))) show_preview(g, n->position, true);
        }
        break;
    case SCN_DWELLEND:
        if (view.edit.send(SCI_CALLTIPACTIVE)) view.edit.send(SCI_CALLTIPCANCEL);
        break;
    case SCN_PAINTED:
        painted = true;
        if (g.shown && g.shown->repl) repl_follow(view);
        if (!first_paint) {
            first_paint = true;
            first_paint_us = g_get_monotonic_time();
            // A second face takes about 10 ms to load: the first frame does
            // without it, and it comes in the first quiet moment after.
            slant_timer = g_timeout_add_full(G_PRIORITY_LOW, 150, [](gpointer data) -> gboolean {
                auto *w = static_cast<Window *>(data);
                if (g_get_monotonic_time() - w->last_key_us < 150000) return G_SOURCE_CONTINUE;
                w->slant_timer = 0;
                w->slanted = true;
                gtk_style_context_add_class(gtk_widget_get_style_context(w->sidebar), "settled");  // Bold titles.
                for (Group *g : w->every_group())
                    for (auto &v : g->views)
                        if (v->styled && v->style_lang != Language::Plain) v->edit.italics(v->style_lang);
                if (w->trace) std::fprintf(stderr, "italics on\n");
                return G_SOURCE_REMOVE;
            }, this, nullptr);
            schedule_menu_fill();
            schedule_changes(false);
            read_branch();
            schedule_branch(false);
            start_monitor();
            watch_settings(500);
            settle_timer = g_timeout_add_full(G_PRIORITY_LOW, 700, [](gpointer data) -> gboolean {
                auto *w = static_cast<Window *>(data);
                w->settle_timer = 0;
                w->write_themes();
                w->take_name();
                return G_SOURCE_REMOVE;
            }, this, nullptr);
            if (!track_queue.empty()) {
                Buffer *any = nullptr;
                for (auto &b : buffers)
                    if (b->serial == track_queue.front()) any = b.get();
                if (any) python_track(any);
            }
        }
        update_hscroll(g);
        break;
    case SCN_DOUBLECLICK:
        if (g.shown && g.shown->results) jump_to_result(n->line);
        if (g.shown && g.shown->repl && n->line >= 0) {
            const sptr_t start = view.edit.send(SCI_POSITIONFROMLINE, n->line);
            repl_open_location(g.shown, view.edit.range(start, start + view.edit.send(SCI_LINELENGTH, n->line)), false);
        }
        break;
    case SCN_FOCUSIN:
        if (g.home) bring_forward(g);  // Now its view is that of the pane.
        if (const Group &pane = *view.group; focus != pane.index && pane.index < columns) {
            focus = pane.index;
            mark_pane();
            title();
            refresh();
        }
        if (view.buf && view.buf->repl)
            for (auto &b : buffers)
                if (b.get() == view.buf) last_repl = b;
        break;
    }
}

void Window::after_paint() {
    const auto now = g_get_monotonic_time();
    if (body_paned && panel_stack && gtk_widget_get_visible(panel_stack)) {
        const int room = gtk_widget_get_allocated_height(body_paned), height = room - gtk_paned_get_position(GTK_PANED(body_paned));
        if (std::exchange(panel_drawn, height) != height) std::fprintf(stderr, "panel drawn height=%d of %d\n", height, room);
    }
    if (palette_changed) {
        palette_changed = false;
        if (palette_key) {
            std::fprintf(stderr, "palette us=%ld frame=%ld rows=%zu query=%s\n", long(now - palette_key),
                         long(now - frame_start), palette_visible_rows, palette_query.c_str());
            if (key_time == palette_key) key_time = 0;
            palette_key = 0;
        }
    }
    if (!painted) return;
    painted = false;
    Editor &e = current().view->edit;
    if (loaded_time) {
        std::fprintf(stderr, "frame since_start_us=%ld since_attach_us=%ld lexer=%ld style0=%ld\n",
                     long(now - process_started), long(now - loaded_time), long(e.send(SCI_GETLEXER)),
                     long(e.send(SCI_GETSTYLEAT, 0)));
        loaded_time = 0;
    }
    if (key_time && changed) {
        std::fprintf(stderr, "edit us=%ld frame=%ld selections=%ld revision=%zu\n", long(now - key_time),
                     long(now - frame_start), long(e.send(SCI_GETSELECTIONS)), revision);
        key_time = 0;
        changed = false;
    } else if (key_time) {
        // A command that repainted without editing, such as a tab switch.
        std::fprintf(stderr, "paint us=%ld frame=%ld\n", long(now - key_time), long(now - frame_start));
        key_time = 0;
    }
}

bool Window::key(GdkEventKey *event) {
    last_key_us = g_get_monotonic_time();
    if (trace) {
        key_time = g_get_monotonic_time();
        changed = false;
    }
    if (hover_card && !event->is_modifier) {
        hide_hover();
        // The mouse may have brought the card up during a search: the same Escape
        // closes the bar too.
        const auto open = [](GtkWidget *bar) { return bar && gtk_widget_get_visible(bar); };
        if (event->keyval == GDK_KEY_Escape && (terminal_focused() || !(open(find_bar) || open(search_bar)))) return true;
    }
    const bool after_dead_key = dead_key;
    if (!event->is_modifier) dead_key = event->keyval >= GDK_KEY_dead_grave && event->keyval <= GDK_KEY_dead_longsolidusoverlay;
    GtkWidget *focused = gtk_window_get_focus(GTK_WINDOW(window));
    const bool in_entry = focused && GTK_IS_ENTRY(focused);
    const unsigned mods = event->state & (GDK_CONTROL_MASK | GDK_SHIFT_MASK | GDK_MOD1_MASK | GDK_SUPER_MASK);
    if (Terminal *t = terminal_focused()) return !event->is_modifier && terminal_key(*t, event);
    if (copilot && focused && focused == current().view->edit.widget && copilot_key(event->keyval, mods)) return true;
    if (focused && IS_SCINTILLA(focused) && !mods) {
        // Lists and tips belong to Scintilla while they are open.
        auto *sci = SCINTILLA_OBJECT(focused);
        const guint k = event->keyval;
        if (scintilla_object_send_message(sci, SCI_AUTOCACTIVE, 0, 0) &&
            (k == GDK_KEY_Return || k == GDK_KEY_KP_Enter || k == GDK_KEY_Tab || k == GDK_KEY_Escape ||
             k == GDK_KEY_Up || k == GDK_KEY_Down || k == GDK_KEY_Page_Up || k == GDK_KEY_Page_Down))
            return false;
        if (k == GDK_KEY_Escape && signature_open >= 0) {
            signature_refused = signature_open;
            hide_signature();
            return true;
        }
        if (k == GDK_KEY_Escape && scintilla_object_send_message(sci, SCI_CALLTIPACTIVE, 0, 0)) {
            scintilla_object_send_message(sci, SCI_CALLTIPCANCEL, 0, 0);
            return true;
        }
        // Tab visits the fields of a snippet.
        if (k == GDK_KEY_Tab && focused == current().view->edit.widget && next_field(1)) return true;
    }
    if (focused && focused == current().view->edit.widget && mods == GDK_SHIFT_MASK &&
        event->keyval == GDK_KEY_ISO_Left_Tab && next_field(-1))
        return true;
    // Like Sublime, typing into a group without tabs starts a new file there.
    if (focused && focused == current().view->edit.widget && current().tabs.empty() && !keymap.waiting()) {
        const guint k = event->keyval;
        const bool plain = !(mods & (GDK_CONTROL_MASK | GDK_MOD1_MASK | GDK_SUPER_MASK));
        const guint32 ch = gdk_keyval_to_unicode(k);
        const bool types = plain && ((ch >= 0x20 && ch != 0x7f) || k == GDK_KEY_Return ||
                                     k == GDK_KEY_KP_Enter || k == GDK_KEY_Tab);
        const bool pastes = mods == GDK_CONTROL_MASK && gdk_keyval_to_lower(k) == GDK_KEY_v;
        if (types || pastes) {
            new_file();
            if (trace) std::fprintf(stderr, "typed into empty group %d\n", focus);
        }
    }
    if (focused && focused == current().view->edit.widget && current().shown && current().shown->repl &&
        !keymap.waiting() && repl_key(gdk_keyval_to_lower(event->keyval), mods))
        return true;
    std::string id;
    switch (keymap.feed(event, id)) {
    case Keymap::Prefix:
        return true;
    case Keymap::Run: {
        auto it = command_index.find(id);
        if (it == command_index.end()) {
            message("Unknown command in [keys]: " + id);
            return true;
        }
        const Command &c = commands[it->second];
        if (in_entry && c.text) return false;
        c.run();
        return true;
    }
    default:
        if (focused == current().view->edit.widget) current().view->moved = true;
        if (focused && focused == current().view->edit.widget && !(mods & ~GDK_SHIFT_MASK)) {
            if (event->keyval == GDK_KEY_BackSpace) return !mods && erase_pair();
            if (const guint32 ch = gdk_keyval_to_unicode(event->keyval); (ch == '(' || ch == ',') && current().shown && current().shown->workspace &&
                (settings.python.show_signatures || general(current().shown))) {
                signature_refused = -1;
                signature_soon(15);
            }
            // After a dead key this one may still become part of a letter.
            if (!after_dead_key) return type_bracket(gdk_keyval_to_unicode(event->keyval));
        }
        return false;
    }
}

}  // namespace stc
