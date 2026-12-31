#include "app/window.hpp"
#include "io/history.hpp"
#include "project/icons.hpp"
#include "theme.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <fstream>
#include <functional>
#include <sstream>
#include <sys/stat.h>

namespace stc {
namespace {
constexpr int kName = kTreeName, kRel = kTreeRel, kDir = kTreeDir, kLoaded = kTreeLoaded, kIgnored = kTreeIgnored, kColumns = kTreeColumns;
constexpr size_t kMostEntries = 20000;  // Per folder in the tree.

fs::path normalize(const fs::path &path) {
    std::error_code ec;
    auto absolute = fs::absolute(path, ec);
    return (ec ? path : absolute).lexically_normal();
}

int delay_from_env(const char *name) {
    const char *value = g_getenv(name);
    return value ? std::atoi(value) : 0;
}

struct TreeEntry {
    std::string name, key;
    bool dir = false, ignored = false;
};

std::string sort_key(const std::string &name, bool dir) {
    char *key = g_utf8_collate_key_for_filename(name.c_str(), -1);
    std::string out = (dir ? "0" : "1") + std::string(key);
    g_free(key);
    return out;
}

std::string join(const std::string &dir, const std::string &name) {
    return dir.empty() ? name : dir + "/" + name;
}

// Whether path is dir or in it. Both are normalized.
bool within(const fs::path &path, const fs::path &dir) {
    const std::string &p = path.native(), &d = dir.native();
    return p.starts_with(d) && (p.size() == d.size() || d.back() == '/' || p[d.size()] == '/');
}

std::string read_text(const fs::path &file) {
    std::ifstream in(file, std::ios::binary);
    std::stringstream s;
    s << in.rdbuf();
    return s.str();
}
}  // namespace

std::optional<std::string> Window::project_relative(const fs::path &path) const {
    if (project_root.empty() || path.empty()) return std::nullopt;
    const auto rel = path.lexically_normal().lexically_relative(project_root);
    const std::string text = rel.string();
    if (text.empty() || text == "." || text.starts_with("..")) return std::nullopt;
    return text;
}

fs::path Window::project_folder(const fs::path &path) const {
    if (project_root.empty() || path.empty()) return {};
    const fs::path clean = path.lexically_normal();
    if (within(clean, project_root)) return project_root;
    for (const auto &f : more_folders)
        if (within(clean, f->path)) return f->path;
    return {};
}

std::string Window::display_path(const fs::path &path) const {
    if (auto rel = project_relative(path)) return *rel;
    // Files of an added folder start with its name.
    if (const fs::path root = project_folder(path); !root.empty() && root != project_root)
        return path.lexically_normal().lexically_relative(root.parent_path()).string();
    return home_path(path);
}

std::string Window::home_path(const fs::path &path) {
    const std::string home = g_get_home_dir();
    std::string text = path.string();
    if (!home.empty() && text.starts_with(home + "/")) text = "~" + text.substr(home.size());
    return text;
}

void Window::open_folder(const fs::path &dir) {
    const fs::path root = normalize(dir);
    std::error_code ec;
    if (!fs::is_directory(root, ec)) {
        message("Not a folder: " + root.string());
        return;
    }
    std::erase(recent_folders, root);
    recent_folders.push_front(root);
    if (recent_folders.size() > 20) recent_folders.pop_back();
    if (root == project_root) {
        if (tree_root != project_root) show_tree(project_root);
        show_sidebar(true);
        return;
    }
    close_folder();
    project_root = root;
    filter = ProjectFilter::defaults(settings.exclude_patterns, settings.binary_patterns, settings.gitignore);
    goto_cache.clear();
    files.reset();
    const gint64 began = g_get_monotonic_time();
    index = std::make_unique<ProjectIndex>(root, filter, [this, began](const SnapshotPtr &snap) {
        if (trace && snap->complete)
            std::fprintf(stderr, "index files=%zu ms=%ld\n", snap->files, long((g_get_monotonic_time() - began) / 1000));
        index_updated(snap);
    }, 2000000, delay_from_env("STC_SCAN_DELAY_US"));
    show_tree(root);
    show_sidebar(!sidebar_hidden);
    title();
    mark_project();
    schedule_session();
}

// Adds a folder to the project, as Sublime does: a second tree in the side bar,
// whose files Go to File and Find in Files see too.
void Window::add_folder(const fs::path &dir) {
    const fs::path root = normalize(dir);
    if (project_root.empty()) return open_folder(root);
    std::error_code ec;
    if (!fs::is_directory(root, ec)) return message("Not a folder: " + root.string());
    sidebar_hidden = false;
    if (tree_root != project_root) show_tree(project_root);
    show_sidebar(true);
    if (root == project_root ||
        std::any_of(more_folders.begin(), more_folders.end(), [&](const auto &f) { return f->path == root; }))
        return message(root.filename().string() + " is already in the project.");
    std::erase(recent_folders, root);
    recent_folders.push_front(root);
    if (recent_folders.size() > 20) recent_folders.pop_back();
    more_folders.push_back(std::make_unique<MoreFolder>());
    MoreFolder &folder = *more_folders.back();
    folder.path = root;
    folder.index = std::make_unique<ProjectIndex>(root, filter, [this, root](const SnapshotPtr &snap) {
        if (!snap->complete) return;
        for (auto &f : more_folders)
            if (f->path == root) return more_files(*f, snap);
    }, 2000000, delay_from_env("STC_SCAN_DELAY_US"));
    add_folder_row(root);
    merge_files();
    title();
    mark_project();
    schedule_session();
    if (trace) std::fprintf(stderr, "folder added %s\n", root.c_str());
}

// Takes a folder out of the project. The disk is not touched.
void Window::remove_folder(const fs::path &dir) {
    if (dir == project_root) {
        // The next folder takes the first one's place.
        std::vector<fs::path> rest;
        for (const auto &f : more_folders) rest.push_back(f->path);
        close_folder();
        for (const auto &path : rest) add_folder(path);
        return;
    }
    const auto it = std::find_if(more_folders.begin(), more_folders.end(), [&](const auto &f) { return f->path == dir; });
    if (it == more_folders.end()) return;
    const std::string key = dir.string();
    GtkTreeIter row;
    if (find_row(key, &row)) {
        tree_selecting = true;
        gtk_tree_store_remove(tree_store, &row);
        tree_selecting = false;
    }
    unwatch_below(key);
    std::erase_if(tree_dirty, [&](const std::string &rel) { return rel == key || rel.starts_with(key + "/"); });
    more_folders.erase(it);
    merge_files();
    files_changed();
    title();
    mark_project();
    schedule_session();
    if (trace) std::fprintf(stderr, "folder removed %s\n", key.c_str());
}

void Window::add_folder_row(const fs::path &dir) {
    GtkTreeIter row, dummy;
    gtk_tree_store_insert_with_values(tree_store, &row, nullptr, -1, kName, dir.filename().c_str(), kRel, dir.c_str(),
                                      kDir, TRUE, kLoaded, FALSE, kIgnored, FALSE, -1);
    gtk_tree_store_insert_with_values(tree_store, &dummy, &row, -1, kName, "", -1);
    GtkTreePath *path = gtk_tree_model_get_path(GTK_TREE_MODEL(tree_store), &row);
    tree_selecting = true;
    gtk_tree_view_expand_row(GTK_TREE_VIEW(tree), path, false);  // Lists and watches it.
    tree_selecting = false;
    gtk_tree_path_free(path);
}

// Names an added folder's files from the folder's own name on, off the main
// thread, and leaves out what the project's other folders already list.
void Window::more_files(MoreFolder &folder, const SnapshotPtr &snap) {
    if (snap->starved) message("There is not enough memory to list all of " + display_path(folder.path) + ".");
    std::vector<std::string> others;
    const std::string mine = folder.path.string() + "/";
    auto other = [&](const fs::path &p) {
        const std::string text = p.string() + "/";
        if (text.starts_with(mine) && text != mine) others.push_back(text.substr(mine.size()));
    };
    other(project_root);
    for (const auto &f : more_folders) other(f->path);
    if (within(folder.path, project_root)) others = {""};  // Every file is listed already.
    auto out = std::make_shared<FileChunk>();
    background([snap, others, out, root = folder.path] {
        out->base = root.parent_path() == "/" ? "" : root.parent_path().string();
        const std::string name = root.filename().string() + "/";
        std::string path;
        for (const auto &chunk : snap->chunks)
            for (size_t i = 0; i < chunk->size(); ++i) {
                const std::string_view rel = chunk->path(i);
                if (std::any_of(others.begin(), others.end(), [&](const std::string &o) { return rel.starts_with(o); })) continue;
                path.assign(name).append(rel);
                out->add(path);
            }
    }, [this, out, root = folder.path] {
        if (closed) return;
        for (auto &f : more_folders)
            if (f->path == root) {
                f->files = out;
                merge_files();
                if (trace) std::fprintf(stderr, "index folder=%s files=%zu\n", root.c_str(), out->size());
                files_changed();
                return;
            }
    });
}

void Window::merge_files() {
    if (!main_files || more_folders.empty()) {
        files = main_files;
    } else {
        auto all = std::make_shared<Snapshot>(*main_files);
        for (const auto &f : more_folders) {
            if (!f->files) {
                all->complete = false;
                continue;
            }
            if (f->files->size()) all->chunks.push_back(f->files);
            all->files += f->files->size();
        }
        all->version += ++merges << 32;
        files = all;
    }
    goto_cache.clear();
}

// The side bar shows tree_root: the project folder, or any folder the user
// browses to from it. Browsing never changes the project or its index.
void Window::show_tree(const fs::path &root) {
    if (!tree) build_sidebar();
    followed.clear();
    if (tree_timer) {
        g_source_remove(tree_timer);
        tree_timer = 0;
    }
    tree_dirty.clear();
    unwatch_below("");
    tree_rules.clear();
    tree_refresh_serial.clear();
    tree_root = root;
    tree_selecting = true;
    gtk_tree_store_clear(tree_store);
    GtkTreeIter top;
    const std::string name = root.has_filename() ? root.filename().string() : root.string();
    gtk_tree_store_insert_with_values(tree_store, &top, nullptr, -1, kName, name.c_str(), kRel, "",
                                      kDir, TRUE, kLoaded, FALSE, kIgnored, FALSE, -1);
    fill_dir(&top, "", false);
    GtkTreePath *path = gtk_tree_model_get_path(GTK_TREE_MODEL(tree_store), &top);
    gtk_tree_view_expand_row(GTK_TREE_VIEW(tree), path, false);
    gtk_tree_path_free(path);
    tree_selecting = false;
    watch_dir("");
    if (root == project_root)
        for (const auto &f : more_folders) add_folder_row(f->path);
    // The header names the folder shown and offers the way back.
    const bool away = root != project_root;
    gtk_label_set_text(GTK_LABEL(tree_where), away ? display_path(root).c_str() : "FOLDERS");
    gtk_widget_set_tooltip_text(tree_where, root.c_str());
    gtk_widget_set_sensitive(tree_up, root.has_relative_path());
    gtk_widget_set_visible(tree_back, away);
    open_files_soon();
    if (trace) std::fprintf(stderr, "tree root=%s project=%d\n", root.c_str(), int(!away));
    if (!away) follow_file();
}

void Window::browse_folder(const fs::path &dir) {
    if (project_root.empty()) return open_folder(dir);
    const fs::path root = normalize(dir);
    std::error_code ec;
    if (!fs::is_directory(root, ec)) {
        message("Not a folder: " + root.string());
        return;
    }
    if (root == tree_root) return;
    show_tree(root);
    show_sidebar(true);
    sidebar_hidden = false;
    schedule_session();
}

bool Window::tree_in_project() const {
    if (project_root.empty() || tree_root.empty()) return false;
    const auto rel = tree_root.lexically_relative(project_root);
    return !rel.empty() && *rel.begin() != "..";
}

void Window::show_pending() {
    Group &g = current();
    if (!g.shown && g.active >= 0 && g.active < static_cast<int>(g.tabs.size())) {
        const int active = g.active;
        g.active = -1;
        show(g, active);
    } else if (g.tabs.empty() && project_root.empty()) {
        new_file();
    }
}

void Window::close_folder() {
    if (project_root.empty()) return;
    if (file_search) cancel_search(true);
    search_waiting = false;
    if (rescan_timer) {
        g_source_remove(rescan_timer);
        rescan_timer = 0;
    }
    if (tree_timer) {
        g_source_remove(tree_timer);
        tree_timer = 0;
    }
    tree_dirty.clear();
    unwatch_below("");
    index.reset();
    more_folders.clear();
    files.reset();
    main_files.reset();
    goto_cache.clear();
    tree_rules.clear();
    if (tree_store) {
        tree_selecting = true;
        gtk_tree_store_clear(tree_store);
        tree_selecting = false;
    }
    project_root.clear();
    tree_root.clear();
    show_sidebar(!sidebar_hidden);
    title();
    mark_project();
    schedule_session();
}

// The side bar frame exists from the start. Without a folder it offers to
// open one; the folder tree is made when the first folder opens.
void Window::build_sidebar_frame() {
    sidebar = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_name(sidebar, "sidebar");
    sidebar_empty = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_widget_set_name(sidebar_empty, "sidebar-empty");
    gtk_box_pack_start(GTK_BOX(sidebar), sidebar_empty, true, true, 0);
    gtk_widget_set_no_show_all(sidebar, true);
    place_sidebar();
    g_signal_connect(side_paned, "size-allocate", callback([](GtkWidget *, GdkRectangle *, Window *w) {
        if (w->sidebar_place_pending) w->place_sidebar();
        if (w->open_files && gtk_widget_get_visible(w->open_files)) w->open_files_soon();
    }), this);
    g_signal_connect(groups_area, "size-allocate", callback([](GtkWidget *, GdkRectangle *, Window *w) {
        if (w->ratios_pending) w->apply_ratios();
    }), this);
    g_signal_connect(side_paned, "notify::position", callback([](GObject *, GParamSpec *, Window *w) {
        if (!gtk_widget_get_visible(w->sidebar) || w->sidebar_place_pending) return;
        const int at = gtk_paned_get_position(GTK_PANED(w->side_paned));
        int width = at;
        if (w->sidebar_right) {
            GtkAllocation a;
            gtk_widget_get_allocation(w->side_paned, &a);
            if (a.width <= 1) return;
            int handle = 1;
            gtk_widget_style_get(w->side_paned, "handle-size", &handle, nullptr);
            width = a.width - at - handle;
        }
        if (width > 40 && width != w->sidebar_width) {
            w->sidebar_width = width;
            w->schedule_session();
        }
    }), this);
}

// A little later, as the click that brings the window to the front may be on one of them.
void Window::recents_soon() {
    if (recents_timer || !project_root.empty()) return;
    recents_timer = g_timeout_add(300, [](gpointer data) -> gboolean {
        auto *w = static_cast<Window *>(data);
        GdkModifierType keys{};
        gdk_window_get_device_position(gtk_widget_get_window(w->window), gdk_seat_get_pointer(gdk_display_get_default_seat(gtk_widget_get_display(w->window))),
                                       nullptr, nullptr, &keys);
        if (keys & GDK_BUTTON1_MASK) return G_SOURCE_CONTINUE;
        w->recents_timer = 0;
        if (!w->project_root.empty() || !gtk_widget_get_visible(w->sidebar)) return G_SOURCE_REMOVE;
        if (std::exchange(w->recents_reading, true)) {
            w->recents_again = true;
            return G_SOURCE_REMOVE;
        }
        // On a worker, as thousands of projects that are gone take a while.
        auto found = std::make_shared<std::vector<fs::path>>();
        background([found, state = w->state_dir, own = w->project_file] { *found = project_file::recent(state, 5, own); },
                  [w, found, own = w->project_file] {
            w->recents_reading = false;
            if (w->closed) return;
            if (std::exchange(w->recents_again, false) || own != w->project_file) return w->recents_soon();
            if (!w->project_root.empty() || !gtk_widget_get_visible(w->sidebar) || w->recents_now(*found) == w->recents_shown) return;
            GtkWidget *focused = gtk_window_get_focus(GTK_WINDOW(w->window));
            const bool inside = focused && gtk_widget_is_ancestor(focused, w->sidebar_empty);
            w->fill_sidebar_empty(*found);
            gtk_widget_show_all(w->sidebar_empty);
            if (inside) gtk_widget_grab_focus(w->current().view->edit.widget);
        });
        return G_SOURCE_REMOVE;
    }, this);
}

Window::Recents Window::recents_now(std::vector<fs::path> projects) const {
    Recents r{std::move(projects), {recent_folders.begin(), recent_folders.end()}};
    if (r.folders.size() > 8) r.folders.resize(8);
    return r;
}

// The first list looks at the latest projects only, and a full one follows if
// too many of those are gone. Until then the projects of the last one stay.
void Window::fill_sidebar_empty(std::optional<std::vector<fs::path>> projects) {
    bool more = false;
    if (!projects) projects = project_file::recent(state_dir, 5, project_file, 50, &more);
    std::error_code ec;
    if (more)
        for (const fs::path &p : recents_shown.projects)
            if (projects->size() < 5 && p != project_file && std::find(projects->begin(), projects->end(), p) == projects->end() && fs::is_regular_file(p, ec))
                projects->push_back(p);
    GList *old = gtk_container_get_children(GTK_CONTAINER(sidebar_empty));
    for (GList *item = old; item; item = item->next) gtk_widget_destroy(GTK_WIDGET(item->data));
    g_list_free(old);
    // STC's own class names: desktop themes style "heading" and the like with
    // other font sizes and weights, and each new face costs the first frame.
    GtkWidget *into = sidebar_empty;
    auto add_label = [&](const char *text, const char *style) {
        auto *l = gtk_label_new(text);
        gtk_label_set_xalign(GTK_LABEL(l), 0);
        gtk_label_set_line_wrap(GTK_LABEL(l), true);
        gtk_style_context_add_class(gtk_widget_get_style_context(l), style);
        gtk_box_pack_start(GTK_BOX(into), l, false, false, 0);
    };
    add_label("FOLDERS", "stc-heading");
    add_label("No folder is open.", "stc-note");
    auto *open = gtk_button_new_with_label("Add Folder…");
    gtk_widget_set_name(open, "open-folder");
    gtk_widget_set_focus_on_click(open, false);
    const std::string keys = keymap.label("add_folder");
    gtk_widget_set_tooltip_text(open, ("Project: Add Folder to Project…" + (keys.empty() ? "" : "  " + keys)).c_str());
    g_signal_connect(open, "clicked", callback([](GtkButton *, Window *w) { w->run_command("add_folder"); }), this);
    gtk_box_pack_start(GTK_BOX(sidebar_empty), open, false, false, 4);
    auto add_recent = [&](const fs::path &path, const std::string &text) {
        auto *button = gtk_button_new_with_label(text.c_str());
        gtk_button_set_relief(GTK_BUTTON(button), GTK_RELIEF_NONE);
        gtk_widget_set_focus_on_click(button, false);
        gtk_style_context_add_class(gtk_widget_get_style_context(button), "recent");
        if (auto *l = gtk_bin_get_child(GTK_BIN(button)); GTK_IS_LABEL(l)) {
            gtk_label_set_xalign(GTK_LABEL(l), 0);
            gtk_label_set_ellipsize(GTK_LABEL(l), PANGO_ELLIPSIZE_END);
        }
        gtk_widget_set_tooltip_text(button, display_path(path).c_str());
        g_object_set_data_full(G_OBJECT(button), "path", g_strdup(path.c_str()), g_free);
        g_signal_connect(button, "clicked", callback([](GtkButton *b, Window *w) {
            const fs::path p = static_cast<const char *>(g_object_get_data(G_OBJECT(b), "path"));
            if (std::error_code ec; project_file::named(p) && !fs::is_directory(p, ec)) w->open_path(p);
            else w->open_folder(p);
        }), this);
        gtk_box_pack_start(GTK_BOX(into), button, false, false, 0);
    };
    recents_shown = recents_now(std::move(*projects));
    if (more) recents_soon();
    const auto &[files, folders] = recents_shown;
    if (files.empty() && folders.empty()) return;
    // They scroll, or a full list would make the window higher than some screens.
    into = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    auto *scroller = gtk_scrolled_window_new(nullptr, nullptr);
    gtk_widget_set_name(scroller, "recents");
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroller), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_min_content_height(GTK_SCROLLED_WINDOW(scroller), 60);
    gtk_container_add(GTK_CONTAINER(scroller), into);
    gtk_container_set_focus_vadjustment(GTK_CONTAINER(into), gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(scroller)));
    gtk_box_pack_start(GTK_BOX(sidebar_empty), scroller, true, true, 0);
    if (!files.empty()) add_label("OPEN A RECENT PROJECT", "stc-heading");  // Under "PROJECTS" they looked like a part of a new one.
    for (const auto &file : files) add_recent(file, project_file::title(file));
    if (!folders.empty()) add_label("RECENT", "stc-heading");
    for (const auto &folder : folders) add_recent(folder, folder.filename().string());
}

void Window::build_sidebar() {
    tree_scroller = gtk_scrolled_window_new(nullptr, nullptr);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(tree_scroller), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    tree_store = gtk_tree_store_new(kColumns, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_BOOLEAN, G_TYPE_BOOLEAN,
                                    G_TYPE_BOOLEAN);
    tree = gtk_tree_view_new_with_model(GTK_TREE_MODEL(tree_store));
    g_object_unref(tree_store);  // The view keeps it.
    gtk_tree_view_set_headers_visible(GTK_TREE_VIEW(tree), false);
    gtk_tree_view_set_enable_search(GTK_TREE_VIEW(tree), true);
    gtk_tree_view_set_search_column(GTK_TREE_VIEW(tree), kName);
    gtk_tree_view_set_level_indentation(GTK_TREE_VIEW(tree), 4);
    auto *renderer = gtk_cell_renderer_text_new();
    g_object_set(renderer, "ellipsize", PANGO_ELLIPSIZE_END, "ypad", 2, nullptr);
    auto *column = gtk_tree_view_column_new();
    auto *picture = gtk_cell_renderer_pixbuf_new();
    g_object_set(picture, "xpad", 0, "ypad", 0, nullptr);
    gtk_tree_view_column_pack_start(column, picture, false);
    gtk_tree_view_column_set_spacing(column, 5);
    gtk_tree_view_column_set_cell_data_func(column, picture,
        [](GtkTreeViewColumn *, GtkCellRenderer *cell, GtkTreeModel *model, GtkTreeIter *iter, gpointer data) {
            gchar *name = nullptr;
            gboolean dir = false, ignored = false, open = false;
            gtk_tree_model_get(model, iter, kName, &name, kDir, &dir, kIgnored, &ignored, -1);
            g_object_get(cell, "is-expanded", &open, nullptr);
            auto *w = static_cast<Window *>(data);
            g_object_set(cell, "surface", w->tree_icon(std::string(icon_for(name ? name : "")), dir, open, ignored), nullptr);
            g_free(name);
        }, this, nullptr);
    gtk_tree_view_column_pack_start(column, renderer, true);
    gtk_tree_view_column_add_attribute(column, renderer, "text", kName);
    gtk_tree_view_column_set_cell_data_func(column, renderer,
        [](GtkTreeViewColumn *, GtkCellRenderer *cell, GtkTreeModel *model, GtkTreeIter *iter, gpointer) {
            gboolean ignored = false;
            gtk_tree_model_get(model, iter, kIgnored, &ignored, -1);
            const bool top = !gtk_tree_store_iter_depth(GTK_TREE_STORE(model), iter);
            const theme::Hex shade(theme::now.dim);
            g_object_set(cell, "foreground", ignored ? shade.text : nullptr, "foreground-set", ignored,
                         "weight", top ? PANGO_WEIGHT_BOLD : PANGO_WEIGHT_NORMAL, nullptr);
        }, nullptr, nullptr);
    build_marks(column);
    gtk_tree_view_append_column(GTK_TREE_VIEW(tree), column);
    gtk_container_add(GTK_CONTAINER(tree_scroller), tree);
    // Above the tree: the folder shown, and buttons to go up, home and back
    // to the project folder.
    tree_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    auto *head = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 2);
    gtk_widget_set_name(head, "tree-head");
    tree_where = gtk_label_new("FOLDERS");
    gtk_label_set_xalign(GTK_LABEL(tree_where), 0);
    gtk_label_set_ellipsize(GTK_LABEL(tree_where), PANGO_ELLIPSIZE_START);
    gtk_style_context_add_class(gtk_widget_get_style_context(tree_where), "stc-heading");
    gtk_box_pack_start(GTK_BOX(head), tree_where, true, true, 0);
    auto button = [&](const char *icon, const char *tip, void (*run)(GtkButton *, Window *)) {
        auto *b = gtk_button_new_from_icon_name(icon, GTK_ICON_SIZE_MENU);
        gtk_widget_set_name(b, "tree-button");
        gtk_button_set_relief(GTK_BUTTON(b), GTK_RELIEF_NONE);
        gtk_widget_set_focus_on_click(b, false);
        gtk_widget_set_tooltip_text(b, tip);
        g_signal_connect(b, "clicked", G_CALLBACK(run), this);
        gtk_box_pack_start(GTK_BOX(head), b, false, false, 0);
        return b;
    };
    tree_back = button("go-jump-symbolic", "Back to the Project Folder", [](GtkButton *, Window *w) {
        if (!w->project_root.empty()) w->show_tree(w->project_root);
        w->schedule_session();
    });
    tree_up = button("go-up-symbolic", "Up to the Parent Folder", [](GtkButton *, Window *w) {
        if (!w->tree_root.empty()) w->browse_folder(w->tree_root.parent_path());
    });
    button("go-home-symbolic", "Home Folder", [](GtkButton *, Window *w) {
        if (const char *home = g_get_home_dir()) w->browse_folder(home);
    });
    auto *add = gtk_button_new();
    gtk_container_add(GTK_CONTAINER(add), plus_icon());
    gtk_widget_set_name(add, "tree-button");
    gtk_button_set_relief(GTK_BUTTON(add), GTK_RELIEF_NONE);
    gtk_widget_set_focus_on_click(add, false);
    gtk_widget_set_tooltip_text(add, "Add Folder to Project…");
    g_signal_connect(add, "clicked", callback([](GtkButton *, Window *w) { w->run_command("add_folder"); }), this);
    gtk_box_pack_start(GTK_BOX(head), add, false, false, 0);
    gtk_widget_set_no_show_all(tree_back, true);
    gtk_box_pack_start(GTK_BOX(tree_box), head, false, false, 0);
    gtk_box_pack_start(GTK_BOX(tree_box), tree_scroller, true, true, 0);
    gtk_box_pack_start(GTK_BOX(sidebar), tree_box, true, true, 0);
    gtk_widget_set_no_show_all(tree_box, true);

    // The row under the pointer lights up.
    gtk_widget_add_events(tree, GDK_POINTER_MOTION_MASK | GDK_LEAVE_NOTIFY_MASK);
    g_signal_connect_after(tree, "draw", callback([](GtkWidget *, cairo_t *cr, Window *w) -> gboolean {
        w->draw_glows(cr);
        return false;
    }), this);
    g_signal_connect(tree, "motion-notify-event", callback([](GtkWidget *view, GdkEventMotion *ev, Window *w) -> gboolean {
        if (ev->window == gtk_tree_view_get_bin_window(GTK_TREE_VIEW(view)))
            w->glow_row(static_cast<int>(ev->x), static_cast<int>(ev->y));
        return false;
    }), this);
    g_signal_connect(tree, "enter-notify-event", callback([](GtkWidget *view, GdkEventCrossing *ev, Window *w) -> gboolean {
        if (ev->window == gtk_tree_view_get_bin_window(GTK_TREE_VIEW(view)))
            w->glow_row(static_cast<int>(ev->x), static_cast<int>(ev->y));
        return false;
    }), this);
    g_signal_connect(tree, "leave-notify-event", callback([](GtkWidget *, GdkEventCrossing *, Window *w) -> gboolean {
        w->glow_row(-1, -1);
        return false;
    }), this);
    // Scrolling moves another row under the pointer.
    g_signal_connect(gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(tree_scroller)), "value-changed",
        callback([](GtkAdjustment *, Window *w) { w->glow_row(-1, -1); }), this);

    g_signal_connect(tree, "test-expand-row", callback([](GtkTreeView *, GtkTreeIter *iter, GtkTreePath *, Window *w) -> gboolean {
        gchar *rel = nullptr;
        gboolean loaded = false, ignored = false;
        gtk_tree_model_get(GTK_TREE_MODEL(w->tree_store), iter, kRel, &rel, kLoaded, &loaded, kIgnored, &ignored, -1);
        const std::string dir = rel ? rel : "";
        g_free(rel);
        if (!loaded) w->fill_dir(iter, dir, ignored);
        else w->refresh_dir(dir);
        w->watch_dir(dir);
        return false;
    }), this);
    g_signal_connect(tree, "row-collapsed", callback([](GtkTreeView *, GtkTreeIter *iter, GtkTreePath *, Window *w) {
        gchar *rel = nullptr;
        gtk_tree_model_get(GTK_TREE_MODEL(w->tree_store), iter, kRel, &rel, -1);
        if (rel && *rel) w->unwatch_below(rel);
        g_free(rel);
    }), this);
    g_signal_connect(tree, "row-activated", callback([](GtkTreeView *view, GtkTreePath *path, GtkTreeViewColumn *, Window *w) {
        GtkTreeIter iter;
        if (!gtk_tree_model_get_iter(GTK_TREE_MODEL(w->tree_store), &iter, path)) return;
        gchar *rel = nullptr;
        gboolean dir = false;
        gtk_tree_model_get(GTK_TREE_MODEL(w->tree_store), &iter, kRel, &rel, kDir, &dir, -1);
        const std::string where = rel ? rel : "";
        g_free(rel);
        if (dir) {
            if (gtk_tree_view_row_expanded(view, path)) gtk_tree_view_collapse_row(view, path);
            else gtk_tree_view_expand_row(view, path, false);
            return;
        }
        w->open_path(w->tree_root / where);
    }), this);
    g_signal_connect(gtk_tree_view_get_selection(GTK_TREE_VIEW(tree)), "changed",
        callback([](GtkTreeSelection *selection, Window *w) {
            if (w->tree_selecting) return;
            GtkTreeModel *model = nullptr;
            GtkTreeIter iter;
            if (!gtk_tree_selection_get_selected(selection, &model, &iter)) return;
            gchar *rel = nullptr;
            gboolean dir = false;
            gtk_tree_model_get(model, &iter, kRel, &rel, kDir, &dir, -1);
            const std::string where = rel ? rel : "";
            g_free(rel);
            // Like Sublime, selecting a file previews it in a transient tab.
            if (!dir && !where.empty()) w->preview_file(w->tree_root / where);
        }), this);
    g_signal_connect(tree, "popup-menu", callback([](GtkWidget *view, Window *w) -> gboolean {
        GtkTreePath *path = nullptr;
        gtk_tree_view_get_cursor(GTK_TREE_VIEW(view), &path, nullptr);
        if (!path) return false;
        w->tree_menu(path, nullptr);
        gtk_tree_path_free(path);
        return true;
    }), this);
    g_signal_connect(tree, "button-press-event", callback([](GtkWidget *view, GdkEventButton *ev, Window *w) -> gboolean {
        if (ev->type == GDK_BUTTON_PRESS && ev->button == 3) {
            // A menu of actions, as in Sublime. Selecting the row for it
            // must not preview or open the file.
            GtkTreePath *path = nullptr;
            if (!gtk_tree_view_get_path_at_pos(GTK_TREE_VIEW(view), int(ev->x), int(ev->y), &path, nullptr, nullptr, nullptr))
                return true;
            gtk_widget_grab_focus(view);
            w->tree_selecting = true;
            gtk_tree_view_set_cursor(GTK_TREE_VIEW(view), path, nullptr, false);
            w->tree_selecting = false;
            w->tree_menu(path, reinterpret_cast<GdkEvent *>(ev));
            gtk_tree_path_free(path);
            return true;
        }
        if (ev->type != GDK_BUTTON_PRESS || ev->button != 1) return false;
        GtkTreePath *path = nullptr;
        GtkTreeViewColumn *column = nullptr;
        if (!gtk_tree_view_get_path_at_pos(GTK_TREE_VIEW(view), int(ev->x), int(ev->y), &path, &column, nullptr, nullptr))
            return false;
        GdkRectangle cell;
        gtk_tree_view_get_cell_area(GTK_TREE_VIEW(view), path, column, &cell);
        GtkTreeIter iter;
        gboolean dir = false;
        if (gtk_tree_model_get_iter(GTK_TREE_MODEL(w->tree_store), &iter, path))
            gtk_tree_model_get(GTK_TREE_MODEL(w->tree_store), &iter, kDir, &dir, -1);
        // A click on a folder name toggles it; the expander arrow works as usual.
        if (dir && ev->x >= cell.x) {
            gtk_widget_grab_focus(view);
            gtk_tree_view_set_cursor(GTK_TREE_VIEW(view), path, nullptr, false);
            if (gtk_tree_view_row_expanded(GTK_TREE_VIEW(view), path)) gtk_tree_view_collapse_row(GTK_TREE_VIEW(view), path);
            else gtk_tree_view_expand_row(GTK_TREE_VIEW(view), path, false);
            gtk_tree_path_free(path);
            return true;
        }
        gtk_tree_path_free(path);
        return false;
    }), this);
}

void Window::glow_row(int x, int y) {
    std::string row;
    GtkTreePath *path = nullptr;
    if (x >= 0 && gtk_tree_view_get_path_at_pos(GTK_TREE_VIEW(tree), x, y, &path, nullptr, nullptr, nullptr)) {
        gchar *text = gtk_tree_path_to_string(path);
        row = text;
        g_free(text);
        gtk_tree_path_free(path);
    }
    bool have = row.empty(), change = false;
    for (auto &r : row_glows) {
        const bool on = r.row == row;
        change = change || on != r.on;
        r.on = on;
        have = have || on;
    }
    if (!have) {
        row_glows.push_back({row, 0, true});
        change = true;
        if (trace) std::fprintf(stderr, "row glow %s\n", row.c_str());
    }
    if (!change || glow_tick) return;
    glow_time = g_get_monotonic_time();
    glow_tick = gtk_widget_add_tick_callback(tree, [](GtkWidget *, GdkFrameClock *, gpointer data) -> gboolean {
        return static_cast<Window *>(data)->fade_rows() ? G_SOURCE_CONTINUE : G_SOURCE_REMOVE;
    }, this, nullptr);
}

// One frame. False when every row is fully lit or gone.
bool Window::fade_rows() {
    gboolean animate = true;
    g_object_get(gtk_widget_get_settings(window), "gtk-enable-animations", &animate, nullptr);
    const gint64 now = g_get_monotonic_time();
    const double passed = animate ? double(now - std::exchange(glow_time, now)) : 1e9;
    bool moving = false;
    for (auto &r : row_glows) {
        const double was = r.level;
        r.level = std::clamp(r.level + (r.on ? passed / 90000 : -passed / 200000), 0.0, 1.0);
        moving = moving || r.level != (r.on ? 1.0 : 0.0);
        if (r.level == was) continue;
        GtkTreePath *path = gtk_tree_path_new_from_string(r.row.c_str());
        GdkRectangle area{};
        gtk_tree_view_get_background_area(GTK_TREE_VIEW(tree), path, nullptr, &area);
        gtk_tree_path_free(path);
        int x = 0, y = 0;
        gtk_tree_view_convert_bin_window_to_widget_coords(GTK_TREE_VIEW(tree), 0, area.y, &x, &y);
        gtk_widget_queue_draw_area(tree, 0, y, gtk_widget_get_allocated_width(tree), area.height);
    }
    std::erase_if(row_glows, [](const RowGlow &r) { return !r.on && r.level <= 0; });
    if (!moving) glow_tick = 0;
    return moving;
}

// A light over the drawn row: the tree has no style for one between two states.
void Window::draw_glows(cairo_t *cr) {
    for (const auto &r : row_glows) {
        GtkTreePath *path = gtk_tree_path_new_from_string(r.row.c_str());
        GdkRectangle area{};
        gtk_tree_view_get_background_area(GTK_TREE_VIEW(tree), path, nullptr, &area);
        gtk_tree_path_free(path);
        if (area.height <= 0) continue;
        int x = 0, y = 0;
        gtk_tree_view_convert_bin_window_to_widget_coords(GTK_TREE_VIEW(tree), 0, area.y, &x, &y);
        const double tone = theme::now.light() ? 0 : 1;
        cairo_set_source_rgba(cr, tone, tone, tone, (theme::now.light() ? 0.05 : 0.09) * r.level);
        cairo_rectangle(cr, 0, y, gtk_widget_get_allocated_width(tree), area.height);
        cairo_fill(cr);
    }
}

void Window::show_sidebar(bool visible) {
    if (closed) return;
    const bool folder = !project_root.empty();
    if (tree_box) {
        gtk_widget_set_no_show_all(tree_box, !folder);
        if (folder) gtk_widget_show_all(tree_box);
        else gtk_widget_hide(tree_box);
    }
    gtk_widget_set_no_show_all(sidebar_empty, folder);
    if (folder) {
        gtk_widget_hide(sidebar_empty);
    } else if (visible) {
        fill_sidebar_empty();
        gtk_widget_show_all(sidebar_empty);
    }
    const bool was = gtk_widget_get_visible(sidebar);
    gtk_widget_set_no_show_all(sidebar, !visible);
    if (visible) {
        gtk_widget_show(sidebar);
        if (!was) place_sidebar();
    } else {
        gtk_widget_hide(sidebar);
    }
    if (trace && was != visible) std::fprintf(stderr, "sidebar %s\n", visible ? "shown" : "hidden");
    if (visible) follow_file();
    if (visible) open_files_soon();
    if (visible && !was) schedule_branch(false);
    gtk_widget_set_tooltip_text(sidebar_button, visible ? "Hide the side bar" : "Show the side bar");
    gtk_widget_queue_draw(sidebar_button);
    update_menu_checks();
}

IgnoreChain Window::rules_for(const std::string &dir) {
    // dir is "" for the root, otherwise "a/b/".
    if (!filter.gitignore) return nullptr;
    if (auto it = tree_rules.find(dir); it != tree_rules.end()) return it->second;
    IgnoreChain parent;
    const bool top = dir.empty() || std::any_of(more_folders.begin(), more_folders.end(), [&](const auto &f) {
        return dir.size() == f->path.native().size() + 1 && dir.starts_with(f->path.native());
    });
    if (top) {
        const auto exclude = parse_ignore(read_text(tree_root / dir / ".git/info/exclude"));
        if (!exclude.empty()) {
            auto level = std::make_shared<IgnoreLevel>();
            level->dir = dir;
            level->rules = exclude;
            parent = level;
        }
    } else {
        const auto up = dir.substr(0, dir.size() - 1).rfind('/');
        parent = rules_for(up == std::string::npos ? "" : dir.substr(0, up + 1));
    }
    IgnoreChain chain = parent;
    auto rules = parse_ignore(read_text(tree_root / dir / ".gitignore"));
    if (!rules.empty()) {
        auto level = std::make_shared<IgnoreLevel>();
        level->parent = parent;
        level->dir = dir;
        level->rules = std::move(rules);
        chain = level;
    }
    tree_rules[dir] = chain;
    return chain;
}

namespace {
std::vector<TreeEntry> list_entries(const fs::path &root, const std::string &rel, const ProjectFilter &filter,
                                    const IgnoreChain &chain, bool parent_ignored, bool hidden, size_t skip) {
    // The filter's patterns count from the project folder: skip is the length
    // of an added folder's path at the front of rel.
    std::vector<TreeEntry> out;
    const fs::path where = rel.empty() ? root : root / rel;
    DIR *dp = opendir(where.c_str());
    if (!dp) return out;
    while (dirent *e = readdir(dp)) {
        const char *name = e->d_name;
        if (name[0] == '.' && (!hidden || !name[1] || (name[1] == '.' && !name[2]))) continue;
        int type = e->d_type;
        if (type == DT_LNK || type == DT_UNKNOWN) {
            struct stat st;
            if (fstatat(dirfd(dp), name, &st, 0) != 0) continue;
            type = S_ISDIR(st.st_mode) ? DT_DIR : S_ISREG(st.st_mode) ? DT_REG : DT_UNKNOWN;
        }
        if (type != DT_DIR && type != DT_REG) continue;
        TreeEntry t;
        t.name = name;
        t.dir = type == DT_DIR;
        const std::string child = join(rel, t.name);
        if (filter.excluded(std::string_view(child).substr(skip), t.dir)) continue;
        t.ignored = parent_ignored || (chain && ignored(chain, child, t.dir));
        t.key = sort_key(t.name, t.dir);
        out.push_back(std::move(t));
        if (out.size() >= kMostEntries) break;
    }
    closedir(dp);
    std::sort(out.begin(), out.end(), [](const TreeEntry &a, const TreeEntry &b) { return a.key < b.key; });
    return out;
}

void insert_entry(GtkTreeStore *store, GtkTreeIter *parent, GtkTreeIter *sibling, const std::string &rel,
                  const TreeEntry &e) {
    GtkTreeIter child;
    gtk_tree_store_insert_before(store, &child, parent, sibling);
    const std::string path = join(rel, e.name);
    gtk_tree_store_set(store, &child, kName, e.name.c_str(), kRel, path.c_str(), kDir, e.dir, kLoaded, FALSE,
                       kIgnored, e.ignored, -1);
    if (e.dir) {
        GtkTreeIter dummy;
        gtk_tree_store_insert_with_values(store, &dummy, &child, -1, kName, "", -1);
    }
}
}  // namespace

size_t Window::folder_key_size(const std::string &rel) const {
    if (!rel.starts_with("/")) return 0;
    for (const auto &f : more_folders)
        if (within(rel, f->path)) return f->path.native().size() + 1;
    return 0;
}

void Window::fill_dir(GtkTreeIter *parent, const std::string &rel, bool parent_ignored) {
    GtkTreeIter child;
    while (gtk_tree_model_iter_children(GTK_TREE_MODEL(tree_store), &child, parent))
        gtk_tree_store_remove(tree_store, &child);
    const auto entries = list_entries(tree_root, rel, filter, rules_for(rel.empty() ? "" : rel + "/"), parent_ignored,
                                      hidden_files, folder_key_size(rel));
    for (const auto &e : entries) insert_entry(tree_store, parent, nullptr, rel, e);
    gtk_tree_store_set(tree_store, parent, kLoaded, TRUE, -1);
    if (trace) std::fprintf(stderr, "tree fill rel=%s rows=%zu\n", rel.c_str(), entries.size());
}

bool Window::find_row(const std::string &rel, GtkTreeIter *out) {
    if (!tree_store || closed) return false;
    GtkTreeModel *model = GTK_TREE_MODEL(tree_store);
    GtkTreeIter iter;
    if (!gtk_tree_model_get_iter_first(model, &iter)) return false;
    size_t from = 0;
    if (rel.starts_with("/")) {
        // In an added folder: find its row, then go on below it.
        const size_t size = folder_key_size(rel);
        if (!size) return false;
        while (true) {
            gchar *key = nullptr;
            gtk_tree_model_get(model, &iter, kRel, &key, -1);
            const bool found = key && std::strlen(key) == size - 1 && rel.starts_with(key);
            g_free(key);
            if (found) break;
            if (!gtk_tree_model_iter_next(model, &iter)) return false;
        }
        from = size;
    }
    while (from < rel.size()) {
        size_t slash = rel.find('/', from);
        if (slash == std::string::npos) slash = rel.size();
        const std::string part = rel.substr(from, slash - from);
        from = slash + 1;
        GtkTreeIter child;
        bool found = false;
        for (bool ok = gtk_tree_model_iter_children(model, &child, &iter); ok; ok = gtk_tree_model_iter_next(model, &child)) {
            gchar *name = nullptr;
            gtk_tree_model_get(model, &child, kName, &name, -1);
            found = name && part == name;
            g_free(name);
            if (found) break;
        }
        if (!found) return false;
        iter = child;
    }
    *out = iter;
    return true;
}

void Window::refresh_dir(const std::string &rel) {
    GtkTreeIter parent;
    if (!find_row(rel, &parent)) return;
    gboolean loaded = false, parent_ignored = false;
    gtk_tree_model_get(GTK_TREE_MODEL(tree_store), &parent, kLoaded, &loaded, kIgnored, &parent_ignored, -1);
    if (!loaded) return;
    const gint64 began = g_get_monotonic_time();
    // Rules may have changed with this folder's .gitignore.
    const std::string dir = rel.empty() ? "" : rel + "/";
    std::erase_if(tree_rules, [&](const auto &item) { return item.first.starts_with(dir); });
    // Reading a large folder takes milliseconds, so it runs on a pool thread;
    // only the merge into the tree runs here. A newer refresh supersedes it.
    const unsigned serial = ++tree_refresh_serial[rel];
    auto entries = std::make_shared<std::vector<TreeEntry>>();
    background(
        [entries, root = tree_root, rel, filter = filter, chain = rules_for(dir), parent_ignored = bool(parent_ignored),
         hidden = hidden_files, skip = folder_key_size(rel)] {
            *entries = list_entries(root, rel, filter, chain, parent_ignored, hidden, skip);
        },
        [this, entries, root = tree_root, rel, serial, began] {
            if (closed || root != tree_root || tree_refresh_serial[rel] != serial) return;
            const gint64 merging = g_get_monotonic_time();
            GtkTreeIter parent;
            if (!find_row(rel, &parent)) return;
            GtkTreeModel *model = GTK_TREE_MODEL(tree_store);
            gboolean loaded = false;
            gtk_tree_model_get(model, &parent, kLoaded, &loaded, -1);
            if (!loaded) return;
            // When the selected row goes, GTK selects the next one. That must not
            // preview it, and it does not stay selected, as a click would do nothing.
            const auto selected = [&] {
                GtkTreeIter row;
                gchar *of = nullptr;
                if (gtk_tree_selection_get_selected(gtk_tree_view_get_selection(GTK_TREE_VIEW(tree)), nullptr, &row))
                    gtk_tree_model_get(model, &row, kRel, &of, -1);
                const std::string text = of ? of : "";
                g_free(of);
                return text;
            };
            const std::string chosen = selected();
            tree_selecting = true;
            // Both lists are sorted the same way: merge them.
            GtkTreeIter child;
            bool valid = gtk_tree_model_iter_children(model, &child, &parent);
            size_t k = 0;
            while (valid || k < entries->size()) {
                if (!valid) {
                    insert_entry(tree_store, &parent, nullptr, rel, (*entries)[k++]);
                    continue;
                }
                gchar *name = nullptr, *path = nullptr;
                gboolean is_dir = false, was_ignored = false;
                gtk_tree_model_get(model, &child, kName, &name, kRel, &path, kDir, &is_dir, kIgnored, &was_ignored, -1);
                const std::string have = name ? name : "";
                const bool dummy = !path;
                g_free(name);
                g_free(path);
                if (dummy || k >= entries->size()) {
                    valid = gtk_tree_store_remove(tree_store, &child);
                    continue;
                }
                const TreeEntry &e = (*entries)[k];
                if (have == e.name && bool(is_dir) == e.dir) {
                    if (bool(was_ignored) != e.ignored) gtk_tree_store_set(tree_store, &child, kIgnored, e.ignored, -1);
                    valid = gtk_tree_model_iter_next(model, &child);
                    ++k;
                } else if (sort_key(have, is_dir) < e.key) {
                    valid = gtk_tree_store_remove(tree_store, &child);
                } else {
                    insert_entry(tree_store, &parent, &child, rel, (*entries)[k++]);
                }
            }
            if (selected() != chosen) gtk_tree_selection_unselect_all(gtk_tree_view_get_selection(GTK_TREE_VIEW(tree)));
            tree_selecting = false;
            if (trace)
                std::fprintf(stderr, "tree refresh rel=%s rows=%zu after_us=%ld merge_us=%ld\n", rel.c_str(),
                             entries->size(), long(merging - began), long(g_get_monotonic_time() - merging));
        });
}

// Expanded folders are listed again now, collapsed ones when they expand.
void Window::show_hidden_files(bool visible) {
    hidden_files = visible;
    if (tree) {
        refresh_dir("");
        for (const auto &[dir, monitor] : monitors)
            if (!dir.empty()) refresh_dir(dir);
    }
    if (trace) std::fprintf(stderr, "hidden files %s\n", visible ? "shown" : "hidden");
    update_menu_checks();
    schedule_session();
}

void Window::watch_dir(const std::string &rel) {
    if (monitors.count(rel) || tree_root.empty()) return;
    GFile *file = g_file_new_for_path((rel.empty() ? tree_root : tree_root / rel).c_str());
    GFileMonitor *monitor = g_file_monitor_directory(file, G_FILE_MONITOR_WATCH_MOVES, nullptr, nullptr);
    g_object_unref(file);
    if (!monitor) return;
    g_object_set_data_full(G_OBJECT(monitor), "rel", g_strdup(rel.c_str()), g_free);
    g_signal_connect(monitor, "changed", callback([](GFileMonitor *m, GFile *, GFile *, GFileMonitorEvent event, Window *w) {
        if (event == G_FILE_MONITOR_EVENT_CHANGED || event == G_FILE_MONITOR_EVENT_ATTRIBUTE_CHANGED
            || event == G_FILE_MONITOR_EVENT_PRE_UNMOUNT || event == G_FILE_MONITOR_EVENT_UNMOUNTED)
            return;
        w->schedule_branch(true, 1500);
        if (event == G_FILE_MONITOR_EVENT_CHANGES_DONE_HINT) {
            // Content changes: open buffers may need a reload.
            if (!w->tree_timer)
                w->tree_timer = g_timeout_add(150, [](gpointer data) -> gboolean {
                    auto *win = static_cast<Window *>(data);
                    win->tree_timer = 0;
                    for (const auto &dir : std::exchange(win->tree_dirty, {})) win->refresh_dir(dir);
                    win->check_disk();
                    return G_SOURCE_REMOVE;
                }, w);
            return;
        }
        w->tree_dirty.insert(static_cast<const char *>(g_object_get_data(G_OBJECT(m), "rel")));
        if (!w->tree_timer)
            w->tree_timer = g_timeout_add(150, [](gpointer data) -> gboolean {
                auto *win = static_cast<Window *>(data);
                win->tree_timer = 0;
                for (const auto &dir : std::exchange(win->tree_dirty, {})) win->refresh_dir(dir);
                win->check_disk();
                return G_SOURCE_REMOVE;
            }, w);
        if (w->tree_in_project()) w->schedule_rescan(1000);
    }), this);
    monitors[rel] = monitor;
    schedule_branch(false);  // Marks its files.
    mark_tree_soon();
}

void Window::unwatch_below(const std::string &rel) {
    for (auto it = monitors.begin(); it != monitors.end();) {
        if (rel.empty() || it->first == rel || it->first.starts_with(rel + "/")) {
            g_file_monitor_cancel(it->second);
            g_object_unref(it->second);
            it = monitors.erase(it);
        } else {
            ++it;
        }
    }
}

// Selects the file being edited in the side bar once the tab has settled.
void Window::follow_file() {
    if (closed || !settings.follow_file || follow_timer) return;
    const Buffer *b = active_buffer();
    if (!b || b->path.empty() || b->path == followed) return;
    follow_timer = g_timeout_add_full(G_PRIORITY_LOW, 120, [](gpointer data) -> gboolean {
        auto *w = static_cast<Window *>(data);
        // After the first frame and between keys: opening folders reads them.
        if (!w->first_paint || w->typing_recently() || g_get_monotonic_time() - w->first_paint_us < 400000 ||
            (w->palette && gtk_widget_get_visible(w->palette)))
            return G_SOURCE_CONTINUE;
        w->follow_timer = 0;
        const Buffer *b = w->active_buffer();
        if (!w->settings.follow_file || !b || b->path.empty()) return G_SOURCE_REMOVE;
        // Followed again when the side bar or the project shows up later.
        if (!w->tree || w->sidebar_hidden || w->tree_root != w->project_root || w->project_folder(b->path).empty()) return G_SOURCE_REMOVE;
        w->followed = b->path;
        w->reveal(b->path, true);
        return G_SOURCE_REMOVE;
    }, this, nullptr);
}

void Window::reveal(const fs::path &path, bool follow) {
    auto rel = tree_key(path);
    if (!rel && tree && !project_folder(path).empty()) {
        show_tree(project_root);
        rel = tree_key(path);
    }
    if (!rel || !tree) {
        message("The file is not in the project folder.");
        return;
    }
    if (!follow) {
        show_sidebar(true);
        sidebar_hidden = false;
    }
    // Expand each folder on the way, loading it if needed.
    GtkTreeIter iter;
    size_t from = folder_key_size(*rel);
    std::string sofar = from ? rel->substr(0, from - 1) : "";
    while (true) {
        if (!find_row(sofar, &iter)) {
            if (!hidden_files && !follow) message("The file is hidden in the side bar. View: Toggle Hidden Files shows it.");
            return;
        }
        GtkTreePath *tp = gtk_tree_model_get_path(GTK_TREE_MODEL(tree_store), &iter);
        if (from >= rel->size()) {
            tree_selecting = true;
            gtk_tree_view_expand_to_path(GTK_TREE_VIEW(tree), tp);
            gtk_tree_view_set_cursor(GTK_TREE_VIEW(tree), tp, nullptr, false);
            // A row in sight stays where it is while files are followed.
            gtk_tree_view_scroll_to_cell(GTK_TREE_VIEW(tree), tp, nullptr, !follow, 0.3f, 0);
            if (trace) std::fprintf(stderr, "revealed %s\n", rel->c_str());
            tree_selecting = false;
            gtk_tree_path_free(tp);
            return;
        }
        gtk_tree_view_expand_row(GTK_TREE_VIEW(tree), tp, false);
        gtk_tree_path_free(tp);
        size_t slash = rel->find('/', from);
        if (slash == std::string::npos) slash = rel->size();
        sofar = rel->substr(0, slash);
        from = slash + 1;
    }
}

void Window::schedule_rescan(int delay_ms) {
    if (closed || !index || rescan_timer) return;
    rescan_timer = g_timeout_add(delay_ms, [](gpointer data) -> gboolean {
        auto *w = static_cast<Window *>(data);
        w->rescan_timer = 0;
        if (w->index) w->index->rescan();
        for (auto &f : w->more_folders) f->index->rescan();
        return G_SOURCE_REMOVE;
    }, this);
}

void Window::maybe_rescan() {
    // Focus may return after changes made elsewhere; a recent scan is fresh enough.
    if (index && !index->scanning() && g_get_monotonic_time() - index->finished_us() > 10 * G_USEC_PER_SEC)
        schedule_rescan(200);
}

void Window::note_saved(const fs::path &path) {
    if (!index || project_folder(path).empty()) return;
    const auto rel = project_relative(path);
    if (rel && main_files && main_files->complete && main_files->chunks.size() == 1) {
        const FileChunk &c = *main_files->chunks[0];
        size_t lo = 0, hi = c.size();
        while (lo < hi) {
            const size_t mid = (lo + hi) / 2;
            if (c.path(mid) < *rel) lo = mid + 1;
            else hi = mid;
        }
        if (lo < c.size() && c.path(lo) == *rel) return;  // Already indexed.
    }
    schedule_rescan(300);
}

void Window::index_updated(const SnapshotPtr &snap) {
    if (!index || snap->root != project_root) return;
    main_files = snap;
    if (more_folders.empty()) files = main_files;
    else merge_files();
    files_changed();
}

// Go to File and a waiting search go on with the new list.
void Window::files_changed() {
    if (!files) return;
    if (palette && gtk_widget_get_visible(palette) && palette_mode == PaletteMode::Goto && goto_kind == GotoKind::Files)
        filter_goto();
    if (files->complete && files->truncated)
        message("The project has more files than the index limit; Go to File and Find in Files see part of it.");
    if (files->complete && files->starved)
        message("There is not enough memory to list the whole project; Go to File and Find in Files may miss files.");
    if (files->complete && search_waiting) {
        search_waiting = false;
        start_search(search_replace_after);
    }
}

void Window::keep_tab(Buffer *b) {
    for (Group *g : every_group())
        for (size_t i = 0; i < g->tabs.size(); ++i)
            if (g->tabs[i].buf.get() == b && g->tabs[i].transient) {
                g->tabs[i].transient = false;
                update_tab(*g, static_cast<int>(i));
            }
}

void Window::preview_file(const fs::path &where) {
    const fs::path path = normalize(where);
    Group &g = current();
    const bool palette_open = palette && gtk_widget_get_visible(palette);
    if (trace) std::fprintf(stderr, "preview %s\n", path.filename().c_str());
    if (BufferPtr b = text_of(path)) {
        for (auto *grp : shown_groups(&g)) {
            for (size_t i = 0; i < grp->tabs.size(); ++i)
                if (grp->tabs[i].buf == b) {
                    if (grp->active != static_cast<int>(i)) show(*grp, static_cast<int>(i));
                    if (!palette_open) settle_beside(*grp);
                    return;
                }
        }
    }
    auto b = make_buffer();
    b->path = path;
    b->lang = language_for(path);
    b->wrap = settings.get(b->lang).wrap || force_wrap;
    b->minimap = settings.get(b->lang).minimap;
    // The file that was active when Go to File opened stays, so Escape can
    // return to it even when it is itself a preview.
    int t = -1;
    for (size_t i = 0; i < g.tabs.size(); ++i)
        if (g.tabs[i].transient && !(palette_open && g.tabs[i].buf.get() == palette_origin)) t = static_cast<int>(i);
    if (t >= 0 && !g.tabs[t].buf->unsaved()) {
        // Reuse the preview tab: swap its buffer, then drop the old one.
        BufferPtr old = g.tabs[t].buf;
        std::erase(g.recent, old.get());
        g.tabs[t].buf = b;
        g.tabs[t].state = {};
        g.tabs[t].placed = false;
        show(g, t);
        int refs = 0;
        for (Group *grp : every_group())
            for (auto &tab : grp->tabs) refs += tab.buf == old;
        if (!refs) forget(old.get());
    } else {
        if (t >= 0) {  // An edited preview becomes a normal tab.
            g.tabs[t].transient = false;
            update_tab(g, t);
        }
        t = add_tab(g, b, g.active >= 0 ? g.active + 1 : -1);
        g.tabs[t].transient = true;
        show(g, t);
    }
    if (!palette_open) settle_beside(g);
    update_tab(g, t);
}

void Window::close_preview(Group &g, Buffer *b) {
    for (size_t i = 0; i < g.tabs.size(); ++i) {
        if (g.tabs[i].buf.get() != b || !g.tabs[i].transient) continue;
        BufferPtr keep = g.tabs[i].buf;
        drop_tab(g, static_cast<int>(i));
        int refs = 0;
        for (Group *grp : every_group())
            for (auto &tab : grp->tabs) refs += tab.buf == keep;
        if (!refs && !keep->unsaved()) forget(keep.get());
        return;
    }
}

// A tab with changes stays with its name here, as nobody asks for each file.
BufferPtr Window::open_hidden(const fs::path &where, Group &g) {
    const fs::path path = normalize(where);
    if (BufferPtr b = text_of(path)) {
        if (!b->ready && !b->loading) {  // Its tab came back at the start, and was not shown yet.
            b->failed = false;
            load(b);
        }
        return b;
    }
    if (BufferPtr moved = moved_to(path); moved && !moved->dirty) return take_along(moved, path), moved;
    auto b = make_buffer();
    b->path = path;
    if (opening && !opening->stale) opening->add(b);
    b->lang = language_for(path);
    b->wrap = settings.get(b->lang).wrap || force_wrap;
    b->minimap = settings.get(b->lang).minimap;
    add_tab(g, b);
    load(b);
    return b;
}

namespace {
// Menu items that run a closure, for menus made each time they are shown.
void action(GtkWidget *menu, const char *title, std::function<void()> run, bool enabled = true) {
    auto *item = gtk_menu_item_new_with_label(title);
    gtk_widget_set_sensitive(item, enabled);
    g_signal_connect_data(item, "activate", G_CALLBACK(+[](GtkMenuItem *, gpointer data) {
        (*static_cast<std::function<void()> *>(data))();
    }), new std::function<void()>(std::move(run)), [](gpointer data, GClosure *) {
        delete static_cast<std::function<void()> *>(data);
    }, GConnectFlags(0));
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), item);
}

void rule(GtkWidget *menu) { gtk_menu_shell_append(GTK_MENU_SHELL(menu), gtk_separator_menu_item_new()); }

std::string parent_rel(const std::string &rel) {
    const auto slash = rel.rfind('/');
    return slash == std::string::npos ? std::string() : rel.substr(0, slash);
}
}  // namespace

void Window::tree_menu(GtkTreePath *tree_path, const GdkEvent *event) {
    GtkTreeIter iter;
    if (!gtk_tree_model_get_iter(GTK_TREE_MODEL(tree_store), &iter, tree_path)) return;
    gchar *rel_c = nullptr;
    gboolean dir = false;
    gtk_tree_model_get(GTK_TREE_MODEL(tree_store), &iter, kRel, &rel_c, kDir, &dir, -1);
    if (!rel_c) return;  // A placeholder row.
    const std::string rel = rel_c;
    g_free(rel_c);
    const fs::path where = rel.empty() ? tree_root : tree_root / rel;
    const fs::path folder = dir ? where : where.parent_path();
    const std::string folder_rel = dir ? rel : parent_rel(rel);
    const bool top = !gtk_tree_store_iter_depth(tree_store, &iter);

    auto *menu = gtk_menu_new();
    gtk_menu_attach_to_widget(GTK_MENU(menu), tree, nullptr);
    if (!dir) {
        if (project_file::named(where)) {
            action(menu, "Open Project", [this, where] { open_path(where); });
            action(menu, "Open as Text", [this, where] { open_path(where, 1, 1); });
        } else {
            action(menu, "Open", [this, where] { open_path(where); });
        }
        action(menu, "Open in New Pane Right", [this, where] {
            if (Group *g = create_pane(current(), Direction::Right, false)) {
                focus_group(g->index);
                open_path(where, 0, 0, g->index);
            }
        });
        rule(menu);
    }
    action(menu, "New File…", [this, folder, folder_rel] {
        auto name = ask_text("New File", "File name in " + display_path(folder) + ":", "");
        if (!name || name->empty()) return;
        const fs::path file = folder / *name;
        std::error_code ec;
        fs::create_directories(file.parent_path(), ec);
        if (!fs::exists(file, ec)) {
            std::ofstream out(file);
            if (!out) return message("Could not create " + file.string());
        }
        refresh_dir(folder_rel);
        open_path(file);
    });
    action(menu, "New Folder…", [this, folder, folder_rel] {
        auto name = ask_text("New Folder", "Folder name in " + display_path(folder) + ":", "");
        if (!name || name->empty()) return;
        std::error_code ec;
        fs::create_directories(folder / *name, ec);
        if (ec) return message("Could not create the folder: " + ec.message());
        refresh_dir(folder_rel);
    });
    rule(menu);
    action(menu, "Rename…", [this, where, rel] {
        const std::string old = where.filename().string();
        const auto dot = old.rfind('.');
        auto name = ask_text("Rename", "New name for " + old + ":", old, dot && dot != std::string::npos ? int(dot) : -1);
        if (!name || name->empty() || *name == old) return;
        if (name->find('/') != std::string::npos) return message("A name cannot contain “/”.");
        const fs::path to = where.parent_path() / *name;
        std::error_code ec;
        if (fs::exists(to, ec)) return message(to.filename().string() + " already exists.");
        // One that went from the disk can still be open, and there would be two texts of one file.
        for (const auto &b : buffers)
            if (const auto within = b->path.lexically_relative(to); !b->path.empty() && !within.empty() && *within.begin() != "..")
                return message(b->name() + " is still open in a tab under that name. Close it first, or choose another name.");
        fs::rename(where, to, ec);
        if (ec) return message("Could not rename: " + ec.message());
        moved_on_disk(where, to);
        refresh_dir(parent_rel(rel));
        if (trace) std::fprintf(stderr, "tree renamed %s to %s\n", where.filename().c_str(), to.filename().c_str());
    }, !top);
    action(menu, dir ? "Delete Folder" : "Delete File", [this, where, rel, dir] {
        if (being_written(where)) return;
        std::string lost;
        for (const auto &b : open_under(where))
            if (b->unsaved()) lost += (lost.empty() ? "" : ", ") + b->name();
        if (!lost.empty()) lost = "Unsaved changes will be lost: " + lost + ".";
        if (dir || !lost.empty()) {
            std::string detail = "Move “" + where.filename().string() + "”" + (dir ? " and everything in it" : "") + " to the trash?";
            if (!lost.empty()) detail += "\n\n" + lost;
            dialog_open = true;  // Nothing else asks meanwhile.
            const bool agreed = confirm(dir ? "Delete Folder" : "Delete File", detail, "_Move to Trash");
            dialog_open = false;
            if (!agreed || being_written(where)) return;
        }
        GFile *file = g_file_new_for_path(where.c_str());
        GError *error = nullptr;
        const bool ok = g_file_trash(file, nullptr, &error);
        g_object_unref(file);
        if (!ok) {
            message(std::string("Could not move it to the trash: ") + error->message);
            g_clear_error(&error);
            return;
        }
        close_deleted(where);
        refresh_dir(parent_rel(rel));
        check_disk();
        message("Moved " + where.filename().string() + " to the trash.");
        if (trace) std::fprintf(stderr, "tree trashed %s\n", where.filename().c_str());
    }, !top);
    rule(menu);
    action(menu, "Copy Path", [this, where] {
        gtk_clipboard_set_text(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD), where.c_str(), -1);
        message("Copied " + where.string());
    });
    if (auto from_project = project_relative(where); from_project && !from_project->empty())
        action(menu, "Copy Relative Path", [this, r = *from_project] {
            gtk_clipboard_set_text(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD), r.c_str(), -1);
            message("Copied " + r);
        });
    action(menu, dir ? "Open Folder in File Manager" : "Open Containing Folder", [this, folder] {
        gchar *uri = g_filename_to_uri(folder.c_str(), nullptr, nullptr);
        GError *error = nullptr;
        if (uri && !g_app_info_launch_default_for_uri(uri, nullptr, &error)) {
            message(std::string("Could not open the folder: ") + error->message);
            g_clear_error(&error);
        }
        g_free(uri);
    });
    action(menu, "Open Terminal Here", [this, folder] { open_terminal(folder); });
    action(menu, "Find in Folder…", [this, folder] {
        show_search();
        gtk_entry_set_text(GTK_ENTRY(where_entry), where_text(folder).c_str());
    });
    if (dir) {
        rule(menu);
        if (!top) action(menu, "Browse This Folder", [this, where] { browse_folder(where); });
        if (where != project_root) action(menu, "Open as Project Folder", [this, where] { use_folder(where); });
        if (top && tree_root == project_root) {
            action(menu, "Add Folder to Project…", [this] { run_command("add_folder"); });
            action(menu, "Remove Folder from Project", [this, where] { remove_folder(where); });
        }
        if (top) action(menu, "Refresh", [this, rel] { refresh_dir(rel); });
    }
    rule(menu);
    action(menu, hidden_files ? "Hide Hidden Files" : "Show Hidden Files", [this] { show_hidden_files(!hidden_files); });
    gtk_widget_show_all(menu);
    g_signal_connect(menu, "deactivate", G_CALLBACK(+[](GtkWidget *m, gpointer) {
        // Activation follows deactivation: destroy the menu after it.
        g_idle_add([](gpointer data) -> gboolean {
            gtk_widget_destroy(GTK_WIDGET(data));
            return G_SOURCE_REMOVE;
        }, m);
    }), nullptr);
    if (event) {
        gtk_menu_popup_at_pointer(GTK_MENU(menu), event);
    } else {
        GdkRectangle cell;
        gtk_tree_view_get_cell_area(GTK_TREE_VIEW(tree), tree_path, nullptr, &cell);
        int x = 0, y = 0;
        gtk_tree_view_convert_bin_window_to_widget_coords(GTK_TREE_VIEW(tree), cell.x, cell.y, &x, &y);
        GdkRectangle at{x + 20, y, 1, cell.height};
        gtk_menu_popup_at_rect(GTK_MENU(menu), gtk_widget_get_window(tree), &at, GDK_GRAVITY_SOUTH_WEST,
                               GDK_GRAVITY_NORTH_WEST, nullptr);
    }
    if (trace) std::fprintf(stderr, "tree menu %s %s\n", dir ? "folder" : "file", rel.empty() ? "." : rel.c_str());
}

std::optional<std::string> Window::ask_text(const std::string &title, const std::string &prompt,
                                            const std::string &initial, int select_to) {
    auto *dialog = gtk_dialog_new_with_buttons(title.c_str(), GTK_WINDOW(window), GTK_DIALOG_MODAL, "_Cancel",
                                               GTK_RESPONSE_CANCEL, "_OK", GTK_RESPONSE_OK, nullptr);
    gtk_dialog_set_default_response(GTK_DIALOG(dialog), GTK_RESPONSE_OK);
    auto *area = gtk_dialog_get_content_area(GTK_DIALOG(dialog));
    gtk_container_set_border_width(GTK_CONTAINER(area), 12);
    gtk_box_set_spacing(GTK_BOX(area), 8);
    auto *label = gtk_label_new(prompt.c_str());
    gtk_label_set_xalign(GTK_LABEL(label), 0);
    auto *entry = gtk_entry_new();
    gtk_widget_set_name(entry, "prompt-entry");
    gtk_entry_set_text(GTK_ENTRY(entry), initial.c_str());
    gtk_entry_set_activates_default(GTK_ENTRY(entry), true);
    gtk_entry_set_width_chars(GTK_ENTRY(entry), 40);
    gtk_box_pack_start(GTK_BOX(area), label, false, false, 0);
    gtk_box_pack_start(GTK_BOX(area), entry, false, false, 0);
    gtk_widget_show_all(dialog);
    gtk_widget_grab_focus(entry);
    gtk_editable_select_region(GTK_EDITABLE(entry), 0, select_to);
    if (trace) std::fprintf(stderr, "prompt %s\n", title.c_str());
    std::optional<std::string> out;
    if (gtk_dialog_run(GTK_DIALOG(dialog)) == GTK_RESPONSE_OK) out = gtk_entry_get_text(GTK_ENTRY(entry));
    gtk_widget_destroy(dialog);
    return out;
}

bool Window::confirm(const std::string &title, const std::string &detail, const char *action_label) {
    auto *dialog = gtk_message_dialog_new(GTK_WINDOW(window), GTK_DIALOG_MODAL, GTK_MESSAGE_QUESTION, GTK_BUTTONS_NONE,
                                          "%s", title.c_str());
    gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(dialog), "%s", detail.c_str());
    gtk_dialog_add_buttons(GTK_DIALOG(dialog), "_Cancel", GTK_RESPONSE_CANCEL, action_label, GTK_RESPONSE_OK, nullptr);
    gtk_dialog_set_default_response(GTK_DIALOG(dialog), GTK_RESPONSE_CANCEL);
    gtk_window_set_title(GTK_WINDOW(dialog), "STC");
    if (trace) std::fprintf(stderr, "confirm %s\n", title.c_str());
    const bool ok = gtk_dialog_run(GTK_DIALOG(dialog)) == GTK_RESPONSE_OK;
    gtk_widget_destroy(dialog);
    return ok;
}

// The open files at a path or below it.
std::vector<BufferPtr> Window::open_under(const fs::path &where) const {
    std::vector<BufferPtr> out;
    for (const auto &b : buffers)
        if (!b->path.empty() && within(b->path, where)) out.push_back(b);
    return out;
}

// A save that ends after the file went to the trash would make it again.
bool Window::being_written(const fs::path &where) {
    for (const auto &b : open_under(where))
        if (under_way(b.get()) || (b->reloading && b->dirty) || being_replaced(b.get()) || wished(Wish::SaveAs, b.get())) {
            message(b->name() + " is still being saved or read. Delete it once that is done.");
            return true;
        }
    return false;
}

// Deleted in the side bar: its tabs go in every pane, without a question, as
// that came before. "Reopen Closed Tab" does not offer them.
void Window::close_deleted(const fs::path &where) {
    const auto gone = open_under(where);
    for (Group *g : every_group()) {
        const auto drop = [&](bool shown) {
            for (int i = static_cast<int>(g->tabs.size()) - 1; i >= 0; --i)
                if ((i == g->active) == shown && std::find(gone.begin(), gone.end(), g->tabs[i].buf) != gone.end()) drop_tab(*g, i);
        };
        drop(false);  // First, so that none of them is shown when the one in front goes.
        drop(true);
    }
    for (const auto &b : gone) {
        if (trace) std::fprintf(stderr, "closed deleted %s\n", b->name().c_str());
        forget(b.get());
    }
}

// A file or folder was renamed in the side bar: open files follow it.
void Window::moved_on_disk(const fs::path &from, const fs::path &to) {
    if (!keeper) keeper = std::make_unique<Serial>();
    keeper->post([root = history_folder(), from, to] { history::moved(root, from, to); });
    for (auto &b : buffers) {
        if (b->path.empty()) continue;
        fs::path now;
        if (b->path == from) {
            now = to;
        } else {
            const auto rel = b->path.lexically_relative(from);
            if (rel.empty() || *rel.begin() == ".." || rel == ".") continue;
            now = to / rel;
        }
        python_untrack(b.get());
        b->path = now;
        b->kept_as = {};  // That name may have a history of its own.
        b->label.clear();
        Language lang = language_for(now);
        if (lang == Language::Plain && b->lang == Language::Csv) lang = Language::Csv;
        if (lang != b->lang) {
            forget_problems(b.get());
            b->lang = lang;
            b->setup_done = false;
            with_doc(b.get(), [&](Editor &e) { setup(e, b.get()); });
            lint_soon(b.get(), 60);
        }
        for (Group *g : every_group())  // Also a .txt file has its own page.
            if (g->shown == b.get()) apply_look(*g, false);
        python_track(b.get());
        b->need_base = true;  // Journal metadata must name the new path.
        update_tabs(b.get());
    }
    schedule_flush();
    schedule_session();
    title();
    refresh();
    mark_tree_soon();
    if (tree_in_project() || !project_folder(to).empty()) schedule_rescan(300);
}

}  // namespace stc
