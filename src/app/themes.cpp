// Themes: files of colours in the themes folder, the list that shows each one
// on the window while you choose, and what happens when a file changes.
#include "app/window.hpp"
#include "theme.hpp"

#include <algorithm>
#include <cstdio>
#include <sstream>
#include <utility>

namespace stc {
namespace {
// Puts the themes that come with STC in the folder, where they can be read,
// changed and copied. A file that STC wrote follows the version of STC until
// somebody changes it.
void put_themes(const fs::path &folder, const fs::path &record, bool trace) {
    std::error_code ec;
    std::map<std::string, std::string> written;  // The sum of what STC wrote, by name.
    std::string text;
    if (read_file(record, text)) {
        std::istringstream lines(text);
        for (std::string sum, name; lines >> sum && std::getline(lines >> std::ws, name);) written[name] = sum;
    }
    const auto before = written;
    auto sum_of = [](std::string_view data) {
        char out[17];
        std::snprintf(out, sizeof out, "%016llx", static_cast<unsigned long long>(fnv1a(data)));
        return std::string(out);
    };
    for (const auto &own : theme::supplied) {
        const fs::path file = folder / (std::string(own.name) + ".ini");
        const std::string wanted = own.text;
        if (read_file(file, text)) {
            if (text != wanted && written[own.name] != sum_of(text)) continue;  // Yours now.
        } else if (fs::exists(fs::symlink_status(file, ec))) {
            continue;
        } else {
            text.clear();
        }
        if (text != wanted) {
            fs::create_directories(folder, ec);
            if (!write_file(file, wanted).empty()) continue;
            if (trace) std::fprintf(stderr, "theme written %s\n", own.name);
        }
        written[own.name] = sum_of(wanted);
    }
    if (written == before) return;
    std::string now;
    for (const auto &[name, sum] : written) now += sum + " " + name + "\n";
    write_file(record, now);
}
}  // namespace

fs::path Window::themes_folder() const { return config_dir / "themes"; }
fs::path Window::theme_path(const std::string &name) const { return themes_folder() / (name + ".ini"); }

bool Window::has_theme(const std::string &name) const {
    std::error_code ec;
    return theme::supplied_as(name) || (!name.empty() && name.find('/') == std::string::npos && fs::is_regular_file(theme_path(name), ec));
}

// The file in the themes folder, or the theme that comes with STC.
theme::Palette Window::read_theme(const std::string &name, std::vector<IniProblem> &problems) const {
    std::string text;
    if (!read_file(theme_path(name), text)) {
        const theme::Supplied *own = theme::supplied_as(name);
        text = own ? own->text : theme::supplied[0].text;
    }
    return theme::read(text, problems);
}

// Every theme there is, by name.
std::vector<std::string> Window::theme_names() const {
    std::vector<std::string> names;
    for (const auto &s : theme::supplied) names.push_back(s.name);
    std::error_code ec;
    for (const auto &entry : fs::directory_iterator(themes_folder(), ec))
        if (entry.path().extension() == ".ini" && entry.is_regular_file(ec) && entry.path().filename().string()[0] != '.')
            names.push_back(entry.path().stem().string());
    std::sort(names.begin(), names.end(), [](const std::string &a, const std::string &b) { return g_utf8_collate(a.c_str(), b.c_str()) < 0; });
    names.erase(std::unique(names.begin(), names.end()), names.end());
    return names;
}

void Window::set_theme(const std::string &name) {
    const bool tried = !std::exchange(theme_tried, "").empty();
    if (settings.theme != name && change_setting("editor", "theme", name)) return;
    if (tried && apply_theme()) restyle();
}

// Lists the themes. The window shows the one that is selected, and Escape
// brings back the one there was.
void Window::choose_theme() {
    palette_items.clear();
    for (const std::string &name : theme_names()) {
        std::vector<IniProblem> problems;
        PaletteItem item{name, read_theme(name, problems).light() ? "light" : "dark", [this, name] { set_theme(name); }};
        item.start = name == settings.theme;
        item.show = [this, name] {
            theme_tried = name;
            if (apply_theme()) restyle();
        };
        palette_items.push_back(std::move(item));
    }
    if (trace) std::fprintf(stderr, "themes %zu\n", palette_items.size());
    show_items("Select a theme");
}

void Window::edit_theme() {
    put_themes(themes_folder(), state_dir / "themes", trace);
    open_path(theme_path(settings.theme));
}

// On a thread, as a first start writes the files through to the disk.
void Window::write_themes() {
    background([folder = themes_folder(), record = state_dir / "themes", trace = trace] { put_themes(folder, record, trace); },
               [this] { watch_themes(); });
}

// Shows what is saved in a theme file at once, in every window.
void Window::watch_themes() {
    std::error_code ec;
    if (theme_monitor || closed || !fs::is_directory(themes_folder(), ec)) return;
    GFile *folder = g_file_new_for_path(themes_folder().c_str());
    theme_monitor = g_file_monitor_directory(folder, G_FILE_MONITOR_WATCH_MOVES, nullptr, nullptr);
    g_object_unref(folder);
    if (!theme_monitor) return;
    g_signal_connect(theme_monitor, "changed", callback([](GFileMonitor *, GFile *, GFile *, GFileMonitorEvent, Window *w) {
        if (w->theme_timer) g_source_remove(w->theme_timer);
        w->theme_timer = g_timeout_add(120, [](gpointer data) -> gboolean {
            auto *win = static_cast<Window *>(data);
            win->theme_timer = 0;
            win->themes_changed();
            return G_SOURCE_REMOVE;
        }, w);
    }), this);
}

void Window::themes_changed() {
    if (closed || quitting) return;
    if (apply_theme()) restyle();
    // What is wrong in the files that are open is underlined there.
    for (auto &b : buffers) {
        if (!b->ready || !b->doc || b->dirty || b->path.parent_path() != themes_folder() || b->path.extension() != ".ini") continue;
        std::string text;
        with_doc(b.get(), [&](Editor &e) { text = e.text(); });
        std::vector<IniProblem> problems;
        theme::read(text, problems);
        mark_settings(b.get(), problems);
        if (!problems.empty() && b.get() == current().shown)
            message(b->name() + " line " + std::to_string(problems[0].line + 1) + ": " + problems[0].text + ".");
    }
}

}  // namespace stc
