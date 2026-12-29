// The settings file: reading it, showing it beside the defaults, refusing to
// save what STC cannot use, and saying so when another program wrote it.
#include "app/window.hpp"
#include "theme.hpp"
#include "io/encoding.hpp"

#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <utility>

namespace stc {

bool read_file(const fs::path &path, std::string &out) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    out.assign(std::istreambuf_iterator<char>(in), {});
    return !in.bad();
}

std::string write_file(const fs::path &path, const std::string &text) {
    SaveJob job;
    job.target = path;
    job.bytes = text;
    job.expected = Stamp::of(path);
    job.break_links = true;
    job.run();
    return job.status == SaveJob::Ok ? "" : job.error.empty() ? "it changed meanwhile." : job.error;
}

namespace {
std::string listed(const std::vector<IniProblem> &problems) {
    constexpr size_t most = 8;
    std::string out;
    for (size_t i = 0; i < problems.size() && i < most; ++i)
        out += "Line " + std::to_string(problems[i].line + 1) + ": " + problems[i].text + ".\n";
    if (problems.size() > most) out += "And " + std::to_string(problems.size() - most) + " more.\n";
    return out;
}
}  // namespace

fs::path Window::settings_path() const { return config_dir / "settings-user.ini"; }
fs::path Window::defaults_path() const { return config_dir / "settings-default.ini"; }

std::vector<IniProblem> Window::read_settings(const std::string &text, Settings &into, Keymap &keys) const {
    const std::vector<IniLine> lines = ini_lines(text);
    std::vector<IniProblem> problems = into.load(lines);
    if (!has_theme(into.theme)) {
        for (size_t i = lines.size(); i-- > 0;)
            if (!lines[i].comment && lines[i].section == "editor" && lines[i].key == "theme") {
                problems.push_back({i, "theme must be the name of a file in " + display_path(themes_folder()) + ", such as Mariana, not \u201c" + into.theme + "\u201d"});
                break;
            }
        into.theme = theme::supplied[0].name;
    }
    for (auto &p : problems)
        if (const std::string &key = lines[p.line].key; p.text.find("] has no setting ") != std::string::npos && command_index.count(key))
            p.text = key + " is a command: its keys go under [keys]";
    for (auto &p : keys.load(lines, [this](const std::string &id) { return command_index.count(id) || Keymap::retired(id); }))
        problems.push_back(std::move(p));
    std::sort(problems.begin(), problems.end(), [](const IniProblem &a, const IniProblem &b) { return a.line < b.line; });
    return problems;
}

void Window::load_settings() {
    std::string text;
    settings_stamp = Stamp::of(settings_path());
    read_file(settings_path(), text);
    settings_problems = read_settings(text, settings, keymap);
    std::erase_if(settings_problems, [](const IniProblem &p) { return p.warning; });
    set_fallback_charset(settings.fallback_encoding);
    if (trace && !settings_problems.empty()) std::fprintf(stderr, "settings problems %zu\n%s", settings_problems.size(), listed(settings_problems).c_str());
}

// Up to 0.7.3 the file was called settings.ini. Returns what to tell the user, if anything.
std::string Window::rename_settings() {
    const fs::path old = config_dir / "settings.ini";
    std::error_code ec;
    if (!fs::exists(fs::symlink_status(old, ec)) || fs::exists(fs::symlink_status(settings_path(), ec))) return {};
    fs::rename(old, settings_path(), ec);
    if (ec) return "settings.ini could not be renamed to settings-user.ini, so it is not used: " + ec.message() + ".";
    return "Your settings file is now called settings-user.ini.";
}

// Up to 0.7.1 the file held every setting. Keeps only the lines that change
// something and returns what to tell the user, if anything.
std::string Window::split_settings() {
    std::string text;
    if (!read_file(settings_path(), text)) return {};
    const std::optional<std::string> mine = Settings::only_changes(text);
    if (!mine) return {};
    std::error_code ec;
    fs::path kept = config_dir / "settings.ini.bak";
    for (int i = 2; fs::exists(kept, ec); ++i) kept = config_dir / ("settings.ini.bak" + std::to_string(i));
    std::string error = write_file(kept, text);
    if (error.empty()) error = write_file(settings_path(), *mine);
    if (!error.empty()) return "settings-user.ini could not be reduced to your own settings: " + error;
    fs::remove(state_dir / "settings-seen", ec);  // Of 0.7.1, about lines missing in the old file.
    return "settings-user.ini now has only the settings you changed. The file as it was is kept as " + kept.filename().string() + ".";
}

// Up to 0.7.8 the two themes were called dark and light, which no list shows.
// Writes their names of today and returns what to tell the user, if anything.
std::string Window::rename_theme() {
    std::string text, old;
    if (!read_file(settings_path(), text)) return {};
    for (const IniLine &l : ini_lines(text))
        if (!l.comment && l.section == "editor" && l.key == "theme") old = l.value;
    std::error_code ec;
    if ((old != "dark" && old != "light") || fs::exists(theme_path(old), ec)) return {};
    const std::string now = theme::supplied[old == "dark" ? 0 : 1].name;
    if (!write_file(settings_path(), Settings::with_value(text, "editor", "theme", now)).empty()) return {};
    return "The theme \u201c" + old + "\u201d is now called " + now + " in your settings too.";
}

// Reads the file again and brings the window in line with it.
void Window::apply_new_settings() {
    const Settings all = settings;
    const PythonPrefs &before = all.python;
    load_settings();
    if (all.added_words != settings.added_words || all.ignored_words != settings.ignored_words) {
        if (spelling) spelling->accept(accepted_words());
        ++spell_generation;
        schedule_spell(1);
        Settings rest = all;
        rest.added_words = settings.added_words;
        rest.ignored_words = settings.ignored_words;
        if (rest == settings) return;  // Nothing else to draw anew.
    }
    const PythonPrefs &now = settings.python;
    if (before.type_checker != now.type_checker || before.ruff != now.ruff || before.venv_tools != now.venv_tools ||
        before.ty_command != now.ty_command || before.ruff_command != now.ruff_command ||
        before.pyright_command != now.pyright_command || before.python_venv_path != now.python_venv_path)
        for (auto &w : workspaces)
            if (w->general.empty()) restart_python_servers(*w);
    apply_settings();
    if (all.servers != settings.servers) retrack_servers();
    if (all.servers != settings.servers || all.check_json != settings.check_json || all.check_yaml != settings.check_yaml)
        for (auto &b : buffers) lint_soon(b.get(), 60);
    if (all.copilot != settings.copilot) copilot_settings();
}

bool Window::has_setting(const std::string &section, const std::string &key) const {
    std::string text;
    read_file(settings_path(), text);
    const auto lines = ini_lines(text);
    return std::any_of(lines.begin(), lines.end(), [&](const IniLine &l) { return !l.comment && l.section == section && l.key == key; });
}

// Writes one setting that was chosen in a list. The rest of the file stays as it is.
bool Window::change_setting(const std::string &section, const std::string &key, const std::string &value) {
    return change_settings({{section, key, value}});
}

bool Window::change_settings(const std::vector<std::array<std::string, 3>> &all) {
    if (const BufferPtr b = find_buffer(settings_path()); b && (b->dirty || b->saving)) {
        message("settings-user.ini has unsaved changes. Save or undo them first.");
        return false;
    }
    std::error_code ec;
    fs::create_directories(config_dir, ec);
    std::string text;
    if (!read_file(settings_path(), text)) text = Settings::user_text();
    for (const auto &[section, key, value] : all) text = Settings::with_value(text, section, key, value);
    if (const std::string error = write_file(settings_path(), text); !error.empty()) {
        message("settings-user.ini could not be written: " + error);
        return false;
    }
    apply_new_settings();
    check_disk();  // Shows it in its tab.
    return true;
}

// Whether text may be saved as settings-user.ini. Otherwise a window says what is wrong.
bool Window::settings_accepted(const BufferPtr &b) {
    std::string text;
    with_doc(b.get(), [&](Editor &e) { text = e.text(); });
    Settings unused;
    Keymap keys;
    std::vector<IniProblem> problems = read_settings(text, unused, keys);
    if (b->path == settings_path()) mark_settings(b.get(), problems);
    // Keys taken from another command may be meant: the message of the save names them.
    const auto odd = std::stable_partition(problems.begin(), problems.end(), [](const IniProblem &p) { return !p.warning; });
    if (const auto n = problems.end() - odd; n && odd == problems.begin())
        b->save_note = "line " + std::to_string(odd->line + 1) + ": " + odd->text + (n > 1 ? " (and " + std::to_string(n - 1) + " more)" : "");
    problems.erase(odd, problems.end());
    if (problems.empty()) return true;
    if (Group *g = group_showing(b.get())) {
        Editor &e = g->view->edit;
        e.send(SCI_GOTOPOS, e.send(SCI_GETLINEINDENTPOSITION, problems[0].line));
        e.send(SCI_SCROLLCARET);
    }
    message("settings-user.ini was not saved: line " + std::to_string(problems[0].line + 1) + ": " + problems[0].text + ".");
    ask("settings-user.ini was not saved",
        listed(problems) + "\nCorrect this and save again. The settings in force stay as they were.", {{"_OK", 0}}, 0);
    return false;
}

// Underlines what is wrong in the tab, where the list of problems finds it.
void Window::mark_settings(Buffer *b, const std::vector<IniProblem> &problems) {
    std::vector<Diagnostic> found;
    with_doc(b, [&](Editor &e) {
        for (const auto &p : problems) {
            Diagnostic d;
            d.start = e.send(SCI_GETLINEINDENTPOSITION, p.line);
            d.end = e.send(SCI_GETLINEENDPOSITION, p.line);
            d.message = p.text;
            d.severity = p.warning ? 2 : 1;
            d.source = "settings";
            found.push_back(std::move(d));
        }
    });
    if (found == b->diagnostics) return;
    b->diagnostics = std::move(found);
    draw_diagnostics(b);
    if (trace) std::fprintf(stderr, "settings marks %zu\n", b->diagnostics.size());
}

void Window::recheck_soon() {
    if (settings_timer) g_source_remove(settings_timer);
    settings_timer = g_timeout_add(400, [](gpointer data) -> gboolean {
        auto *w = static_cast<Window *>(data);
        w->settings_timer = 0;
        if (Buffer *table = w->current().shown; table && table->lang == Language::Csv && !table->diagnostics.empty()) w->csv_check_again(table);
        const BufferPtr b = w->find_buffer(w->settings_path());
        if (!b || !b->ready || !b->doc) return G_SOURCE_REMOVE;
        std::string text;
        w->with_doc(b.get(), [&](Editor &e) { text = e.text(); });
        Settings unused;
        Keymap keys;
        w->mark_settings(b.get(), w->read_settings(text, unused, keys));
        return G_SOURCE_REMOVE;
    }, this);
}

// The file was written by another program, with lines that STC cannot use.
void Window::settings_alert() {
    if (settings_problems.empty() || closed || quitting || dialog_open) return;
    const size_t n = settings_problems.size();
    const size_t line = settings_problems[0].line + 1;
    const int answer = ask(n == 1 ? "settings-user.ini has an invalid line" : "settings-user.ini has " + std::to_string(n) + " invalid lines",
                           listed(settings_problems) + "\nDefaults are used in their place. The rest of the file is in force.",
                           {{"_OK", 0}, {"_Go to Line", 1}}, 1, 0);
    if (answer == 1 && !closed) open_settings(std::to_string(line));
}

// Another program may have written the file while STC runs.
void Window::settings_changed_outside() {
    const Stamp now = Stamp::of(settings_path());
    if (now.same(settings_stamp) || (!now.exists && !settings_stamp.exists)) return;
    if (const BufferPtr b = find_buffer(settings_path()); b && b->saving) return;
    apply_new_settings();
    message("settings-user.ini changed on disk; its settings are in force.");
    alert_soon();
}

// Once the window is there and no other question is open.
void Window::alert_soon() {
    if (settings_problems.empty() || alert_timer) return;
    alert_timer = g_timeout_add(60, [](gpointer data) -> gboolean {
        auto *w = static_cast<Window *>(data);
        if (!w->first_paint || w->dialog_open) return G_SOURCE_CONTINUE;
        w->alert_timer = 0;
        w->settings_alert();
        return G_SOURCE_REMOVE;
    }, this);
}

// One window for all of STC shows them. If it is open already, it comes forward.
void Window::open_settings(const std::string &place) {
    if (kind == WindowKind::Settings) return show_settings(place);
    take_name();
    launch({place.empty() ? "--settings" : "--settings=" + place});
    watch_settings(1000);  // The folder may be new.
}

// The defaults on the left and the user's file on the right, as Sublime does.
// A section opens both at that section, a line the user's file there.
void Window::show_settings(const std::string &at) {
    const fs::path mine = settings_path(), defaults = defaults_path();
    std::error_code ec;
    settings_changed_outside();
    fs::create_directories(config_dir, ec);
    if (!fs::exists(mine, ec)) {
        if (const std::string error = write_file(mine, Settings::user_text()); !error.empty())
            return message("settings-user.ini could not be made: " + error);
        settings_stamp = Stamp::of(mine);
    }
    write_defaults();
    const sptr_t line = std::atol(at.c_str());
    auto place = [&](const fs::path &path) -> sptr_t {
        if (at.empty() || line) return 0;
        std::string text;
        const BufferPtr open = find_buffer(path);
        if (open && open->ready) with_doc(open.get(), [&](Editor &e) { text = e.text(); });
        else read_file(path, text);
        const std::vector<IniLine> lines = ini_lines(text);
        for (size_t i = 0; i < lines.size(); ++i)
            if (lines[i].head && lines[i].section == at) return static_cast<sptr_t>(i) + 1;
        return 0;
    };
    if (columns < 2) set_layout(Layout::Columns, 2, true);
    open_path(defaults, place(defaults), 1, 0);
    open_path(mine, line ? line : place(mine), 1, 1);
    if (trace) std::fprintf(stderr, "settings opened place=%s\n", at.c_str());
}

// Applies what another window or program saved. The start calls this too, for
// what changed since the file was read.
void Window::watch_settings(guint delay_ms) {
    if (closed || quitting || !first_paint) return;  // The first frame asks for it.
    if (delay_ms) {
        if (settings_watch_timer) g_source_remove(settings_watch_timer);
        settings_watch_timer = g_timeout_add_full(G_PRIORITY_LOW, delay_ms, [](gpointer data) -> gboolean {
            auto *w = static_cast<Window *>(data);
            w->settings_watch_timer = 0;
            w->watch_settings(0);
            const Stamp now = Stamp::of(w->settings_path());
            if (now.same(w->settings_stamp) || (!now.exists && !w->settings_stamp.exists)) return G_SOURCE_REMOVE;
            if (!gtk_window_is_active(GTK_WINDOW(w->window))) {
                // Errors are told when you come back to this window.
                std::string text;
                Settings unused;
                Keymap keys;
                read_file(w->settings_path(), text);
                const auto problems = w->read_settings(text, unused, keys);
                if (std::any_of(problems.begin(), problems.end(), [](const IniProblem &p) { return !p.warning; })) return G_SOURCE_REMOVE;
            }
            w->check_disk();
            return G_SOURCE_REMOVE;
        }, this, nullptr);
        return;
    }
    std::error_code ec;
    if (settings_monitor || !fs::is_directory(config_dir, ec)) return;
    GFile *file = g_file_new_for_path(settings_path().c_str());
    settings_monitor = g_file_monitor_file(file, G_FILE_MONITOR_WATCH_MOVES, nullptr, nullptr);
    g_object_unref(file);
    if (!settings_monitor) return;
    g_signal_connect(settings_monitor, "changed", callback([](GFileMonitor *, GFile *, GFile *, GFileMonitorEvent, Window *w) {
        w->watch_settings(120);
    }), this);
}

void Window::follow_editors() {
    editors_bus = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, nullptr);
    if (!editors_bus) return;
    editors_watch = g_dbus_connection_signal_subscribe(editors_bus, "org.freedesktop.DBus", "org.freedesktop.DBus", "NameOwnerChanged",
        "/org/freedesktop/DBus", kAppId, G_DBUS_SIGNAL_FLAGS_MATCH_ARG0_NAMESPACE,
        [](GDBusConnection *, const gchar *, const gchar *, const gchar *, const gchar *, GVariant *args, gpointer data) {
            auto *w = static_cast<Window *>(data);
            const gchar *name = nullptr, *before = nullptr, *now = nullptr;
            g_variant_get(args, "(&s&s&s)", &name, &before, &now);
            if (std::string(kAppId) + ".settings" == name) return;
            if (*now) w->editors.insert(name);
            else w->editors.erase(name);
            w->editors_changed();
        }, this, nullptr);
    // Those that are there already. Without any, as from a terminal, the window stays.
    GVariant *reply = g_dbus_connection_call_sync(editors_bus, "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus",
                                                  "ListNames", nullptr, G_VARIANT_TYPE("(as)"), G_DBUS_CALL_FLAGS_NONE, 1000, nullptr, nullptr);
    if (!reply) return;
    GVariantIter *names = nullptr;
    const gchar *name = nullptr;
    g_variant_get(reply, "(as)", &names);
    while (g_variant_iter_next(names, "&s", &name))
        if (g_str_has_prefix(name, kAppId) && std::string(kAppId) + ".settings" != name) editors.insert(name);
    g_variant_iter_free(names);
    g_variant_unref(reply);
}

// A window that restarts is away for a moment only.
void Window::editors_changed() {
    if (editors_timer) g_source_remove(std::exchange(editors_timer, 0));
    if (closed || quitting || !editors.empty()) return;
    editors_timer = g_timeout_add(600, [](gpointer data) -> gboolean {
        auto *w = static_cast<Window *>(data);
        if (w->dialog_open) return G_SOURCE_CONTINUE;
        w->editors_timer = 0;
        if (w->trace) std::fprintf(stderr, "settings close with the editor\n");
        w->request_quit(false);
        return G_SOURCE_REMOVE;
    }, this);
}

// The file of defaults always says what this version does.
void Window::write_defaults() {
    std::string now;
    const std::string text = Settings::template_text();
    if (read_file(defaults_path(), now) && now == text) return;
    if (const std::string error = write_file(defaults_path(), text); !error.empty())
        message("settings-default.ini could not be written: " + error);
}

}  // namespace stc
