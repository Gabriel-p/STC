// Marks in the side bar: a dot for files with unsaved changes, a letter for
// those with changes that git has not committed, and a dot on a closed folder
// that holds such files. The lists of changes come with the branch (branch.cpp).
#include "app/window.hpp"
#include "theme.hpp"

#include <algorithm>
#include <cstdio>

namespace stc {
namespace {
// Ends each mark: the scroll bar lies over the right edge and widens under the
// pointer. Room in the text, as a cell of its own would put the marks of rows
// of different depths in different places.
constexpr char kEdge[] = "   ";

enum Mark : unsigned char { kUnsaved = 1, kChanged = 2, kNew = 4, kConflict = 8 };

unsigned char bit(char kind) { return kind == 'N' ? kNew : kind == '!' ? kConflict : kChanged; }

std::string colored(unsigned color, const char *text) {
    return std::string("<span foreground=\"") + theme::Hex(color).text + "\">" + text + "</span>";
}

std::string words(unsigned char m, bool dir) {
    std::string out;
    auto add = [&](unsigned char which, const char *file, const char *folder) {
        if (m & which) out += (out.empty() ? "" : "\n") + std::string(dir ? folder : file);
    };
    add(kUnsaved, "Unsaved changes", "Has files with unsaved changes");
    add(kConflict, "Conflict to resolve in git", "Has conflicts to resolve in git");
    add(kChanged, "Changes not committed", "Has changes not committed");
    add(kNew, "New file, not committed", "Has new files, not committed");
    return out;
}
}  // namespace

// A path as the side bar's tree names it: from the folder shown, or whole in
// an added folder. Nothing when it is in neither.
std::optional<std::string> Window::tree_key(const fs::path &path) const {
    if (tree_root.empty() || path.empty()) return std::nullopt;
    if (const fs::path root = project_folder(path); !root.empty() && root != project_root && tree_root == project_root)
        return path.lexically_normal().string();
    const auto r = path.lexically_normal().lexically_relative(tree_root);
    if (r.empty() || *r.begin() == "..") return std::nullopt;
    return r == "." ? std::string() : r.string();
}

void Window::mark_tree_soon() {
    open_files_soon();
    if (closed || marks_timer || !tree) return;
    marks_timer = g_timeout_add_full(G_PRIORITY_LOW, 40, [](gpointer data) -> gboolean {
        auto *w = static_cast<Window *>(data);
        w->marks_timer = 0;
        w->mark_tree();
        return G_SOURCE_REMOVE;
    }, this, nullptr);
}

void Window::mark_tree() {
    if (closed || !tree || tree_root.empty()) return;
    std::unordered_map<std::string, unsigned char> marks;
    std::set<std::string> fresh;
    // What git says about one listed folder, by the first name below it.
    auto from_git = [&](const std::string &rel) {
        const auto place = repo_places.find((rel.empty() ? tree_root : tree_root / rel).string());
        if (place == repo_places.end() || place->second.top.empty()) return;
        const auto repo = repos.find(place->second.top.string());
        if (repo == repos.end()) return;
        const auto &files = repo->second.files;
        const std::string &top = place->second.top.native(), &folder = place->second.folder.native();
        const std::string prefix = folder.size() > top.size() ? folder.substr(top.size() + (top != "/")) + "/" : "";
        auto from = [&](const std::string &path) {
            return std::lower_bound(files.begin(), files.end(), path, [](const auto &f, const std::string &p) { return f.first < p; });
        };
        // Git names a new folder, not the files in it.
        for (size_t slash = prefix.find('/'); slash != std::string::npos; slash = prefix.find('/', slash + 1)) {
            const std::string above = prefix.substr(0, slash + 1);
            if (const auto it = from(above); it != files.end() && it->first == above) {
                fresh.insert(rel);
                marks[rel] |= kNew;
                return;
            }
        }
        for (auto it = from(prefix); it != files.end() && it->first.starts_with(prefix); ++it) {
            const std::string name = it->first.substr(prefix.size(), it->first.find('/', prefix.size()) - prefix.size());
            marks[rel] |= bit(it->second);
            marks[rel.empty() ? name : rel + "/" + name] |= bit(it->second);
        }
    };
    if (settings.git_status) {
        for (const auto &[rel, monitor] : monitors) from_git(rel);
        if (tree_root == project_root)
            for (const auto &f : more_folders)
                if (!monitors.count(f->path.string())) from_git(f->path.string());
    }
    for (const auto &b : buffers) {
        if (!b->dirty || b->path.empty() || b->repl) continue;
        const auto key = tree_key(b->path);
        if (!key || key->empty()) continue;
        marks[*key] |= kUnsaved;
        const size_t base = folder_key_size(*key);
        for (size_t slash = key->rfind('/'); slash != std::string::npos && slash + 1 >= std::max<size_t>(base, 1); slash = key->rfind('/', slash - 1)) {
            marks[key->substr(0, slash)] |= kUnsaved;
            if (!slash) break;
        }
        if (!base) marks[""] |= kUnsaved;
    }
    if (marks == tree_marks && fresh == tree_fresh) return;
    const bool room = marks.empty() != tree_marks.empty();
    tree_marks = std::move(marks);
    tree_fresh = std::move(fresh);
    if (room) size_marks();
    gtk_widget_queue_draw(tree);
    if (trace) {
        std::string list;
        for (const auto &[key, m] : std::map<std::string, unsigned char>(tree_marks.begin(), tree_marks.end())) {
            if (list.size() > 600) break;
            list += " " + (key.empty() ? "." : key) + "=" + (m & kUnsaved ? "*" : "") + (m & kConflict ? "!" : "") + (m & kChanged ? "M" : "") + (m & kNew ? "N" : "");
        }
        std::fprintf(stderr, "tree marks%s\n", list.c_str());
    }
}

// The marks take room only while there are any.
void Window::size_marks() {
    if (!tree) return;
    int width = 0;
    if (!tree_marks.empty()) {
        PangoLayout *text = gtk_widget_create_pango_layout(tree, nullptr);
        pango_layout_set_markup(text, (std::string("● M") + kEdge).c_str(), -1);
        pango_layout_get_pixel_size(text, &width, nullptr);
        g_object_unref(text);
        width += 8;
    }
    g_object_set(mark_cell, "visible", width > 0, nullptr);
    gtk_cell_renderer_set_fixed_size(mark_cell, width, -1);
    gtk_tree_view_columns_autosize(GTK_TREE_VIEW(tree));
}

unsigned char Window::row_mark(GtkTreeIter *row, bool *is_dir) const {
    if (tree_marks.empty()) return 0;
    gchar *rel = nullptr;
    gboolean dir = false, ignored = false;
    gtk_tree_model_get(GTK_TREE_MODEL(tree_store), row, kTreeRel, &rel, kTreeDir, &dir, kTreeIgnored, &ignored, -1);
    if (!rel) return 0;  // A placeholder.
    const std::string key = rel;
    g_free(rel);
    if (is_dir) *is_dir = dir;
    const auto it = tree_marks.find(key);
    unsigned char m = it == tree_marks.end() ? 0 : it->second;
    if (!tree_fresh.empty() && gtk_tree_store_iter_depth(tree_store, row)) {
        const size_t slash = key.rfind('/');
        if (tree_fresh.count(slash == std::string::npos ? "" : key.substr(0, slash))) m |= kNew;
    }
    return ignored ? m & kUnsaved : m;
}

void Window::build_marks(GtkTreeViewColumn *column) {
    mark_cell = gtk_cell_renderer_text_new();
    g_object_set(mark_cell, "xalign", 1.0f, "xpad", 4, "visible", false, nullptr);
    gtk_tree_view_column_pack_end(column, mark_cell, false);
    gtk_tree_view_column_set_cell_data_func(column, mark_cell,
        [](GtkTreeViewColumn *, GtkCellRenderer *cell, GtkTreeModel *, GtkTreeIter *iter, gpointer data) {
            auto *w = static_cast<Window *>(data);
            if (w->tree_marks.empty()) return;
            bool dir = false;
            const unsigned char m = w->row_mark(iter, &dir);
            std::string text;
            gboolean open = false;
            g_object_get(cell, "is-expanded", &open, nullptr);
            if (m && dir) {
                // An open folder shows its files.
                if (!open) text = colored(m & kUnsaved ? theme::now.orange : m & kConflict ? theme::now.red : m & kChanged ? theme::now.link : theme::now.green, "●");
            } else if (m) {
                if (m & kUnsaved) text = colored(theme::now.orange, "●");
                if (m & ~kUnsaved)
                    text += (text.empty() ? "" : " ") + (m & kConflict ? colored(theme::now.red, "!") : m & kChanged ? colored(theme::now.link, "M") : colored(theme::now.green, "N"));
            }
            if (!text.empty()) text += kEdge;
            g_object_set(cell, "markup", text.c_str(), nullptr);
        }, this, nullptr);
    gtk_widget_set_has_tooltip(tree, true);
    g_signal_connect(tree, "query-tooltip", callback([](GtkWidget *view, gint x, gint y, gboolean keyboard, GtkTooltip *tip, Window *w) -> gboolean {
        GtkTreePath *path = nullptr;
        GtkTreeIter row;
        if (w->tree_marks.empty() || !gtk_tree_view_get_tooltip_context(GTK_TREE_VIEW(view), &x, &y, keyboard, nullptr, &path, &row)) return false;
        bool dir = false;
        const std::string text = words(w->row_mark(&row, &dir), dir);
        if (!text.empty()) {
            gtk_tooltip_set_text(tip, text.c_str());
            gtk_tree_view_set_tooltip_row(GTK_TREE_VIEW(view), tip, path);
        }
        gtk_tree_path_free(path);
        return !text.empty();
    }), this);
}

}  // namespace stc
