#include "app/process.hpp"
#include "app/window.hpp"
#include "project/projectfile.hpp"

#include <cstdio>
#include <filesystem>
#include <fontconfig/fontconfig.h>
#include <gdk/gdkwayland.h>
#include <gdk/gdkx.h>
#include <glib-unix.h>
#include <regex>
#include <thread>

namespace stc {
extern const gint64 process_started = g_get_monotonic_time();

namespace {
std::thread font_thread;
}

// The bundled DejaVu Sans Mono, the default editor font, is added for this
// process only. Fontconfig starts on a thread while GTK starts; the window
// waits for it before its first text is measured.
void start_fonts() {
    font_thread = std::thread([] {
        FcInit();
        const std::filesystem::path exe = process::info().exe, dir = exe.parent_path();
        int added = 0;
        for (const auto &fonts : {dir / "data/fonts", dir / "../data/fonts"}) {
            std::error_code ec;
            if (!std::filesystem::is_directory(fonts, ec)) continue;
            for (const char *name : {"DejaVuSansMono.ttf", "DejaVuSansMono-Bold.ttf", "DejaVuSansMono-Oblique.ttf"})
                added += FcConfigAppFontAddFile(nullptr, reinterpret_cast<const FcChar8 *>((fonts / name).c_str()));
            break;
        }
        if (g_getenv("STC_TRACE")) std::fprintf(stderr, "fonts added=%d\n", added);
    });
}

void fonts_ready() {
    if (font_thread.joinable()) font_thread.join();
}

Window *instance(GApplication *app, bool with_files) {
    auto *w = static_cast<Window *>(g_object_get_data(G_OBJECT(app), "editor"));
    if (!w) {
        const auto *project = static_cast<const char *>(g_object_get_data(G_OBJECT(app), "project"));
        const auto *place = static_cast<const char *>(g_object_get_data(G_OBJECT(app), "place"));
        const auto *gone = static_cast<const char *>(g_object_get_data(G_OBJECT(app), "gone"));
        const auto kind = static_cast<WindowKind>(GPOINTER_TO_INT(g_object_get_data(G_OBJECT(app), "kind")));
        w = new Window(GTK_APPLICATION(app), with_files, kind, project ? project : "", place ? place : "");
        if (gone) {
            std::string text = Window::home_path(gone);
            if (kind == WindowKind::NewProject) {
                text += " was not found, so this is a new, empty project.";
                for (const auto &[recovery, file] : project_file::abandoned(process::info().state_dir))
                    if (file == gone) text += " Its unsaved text is kept, and the plain window opens it at its next start.";
            } else {
                text += ", the project shown last, cannot be opened.";
            }
            w->startup_text += (w->startup_text.empty() ? "" : " ") + text;
            w->message(w->startup_text);
        } else if (kind == WindowKind::NewProject) {
            w->message("New project: add its folders, then use Project: Save Project As.");
        }
        g_object_set_data_full(G_OBJECT(app), "editor", w, [](gpointer p) { delete static_cast<Window *>(p); });
    }
    return w;
}
}  // namespace stc

namespace {
// Splits "file:line[:column]" unless a file with that literal name exists.
void parse_location(std::string path, std::string &file, long &line, long &column) {
    file = path;
    line = column = 0;
    static const std::regex suffix(R"(^(.*?):(\d{1,9})(?::(\d{1,9}))?$)");
    std::smatch m;
    if (std::regex_match(path, m, suffix) && !g_file_test(path.c_str(), G_FILE_TEST_EXISTS)) {
        file = m[1];
        line = std::stol(m[2]);
        if (m[3].matched) column = std::stol(m[3]);
    }
}

void usage() {
    std::puts("Usage: stc [--new-instance | --new-project | --no-project | --in-project | --settings] [NAME.project.stc] [folder] [file[:line[:column]] ...]\n\n"
              "  A folder opens in the side bar, for Go to File and Find in Files.\n"
              "  A project opens in a window of its own, with its folders, tabs and layout.\n"
              "  A file opens in the STC window used last, in its selected pane, unless\n"
              "  --new-instance is given. If STC is not open, the project shown last\n"
              "  opens, with the file if there is one.\n\n"
              "  --new-instance  Start a separate process without restoring the session.\n"
              "  --new-project   The same, with an empty window for Save Project As.\n"
              "  --no-project    Use the window without a project, for files and at the start.\n"
              "  --in-project    Open files in the open project that has their folder.\n"
              "  --settings      Show the settings and their defaults.\n"
              "  --version       Print the version.");
}
}  // namespace

namespace {
// A second name for a window that is already open. GTK takes only one
// GtkApplication in a process, so this passes on what that would: the right to
// come to the front that a launch hands over.
struct Named {
    GApplication parent;
};
struct NamedClass {
    GApplicationClass parent;
};
G_DEFINE_TYPE(Named, named, G_TYPE_APPLICATION)

void named_before_emit(GApplication *app, GVariant *data) {
    const char *token = nullptr;
    if (!g_variant_lookup(data, "activation-token", "&s", &token)) g_variant_lookup(data, "desktop-startup-id", "&s", &token);
    GdkDisplay *display = gdk_display_get_default();
    if (GDK_IS_WAYLAND_DISPLAY(display)) gdk_wayland_display_set_startup_notification_id(display, token);
    else if (GDK_IS_X11_DISPLAY(display) && token) gdk_x11_display_set_startup_notification_id(display, token);
    G_APPLICATION_CLASS(named_parent_class)->before_emit(app, data);
}

void named_init(Named *) {}
void named_class_init(NamedClass *type) { G_APPLICATION_CLASS(type)->before_emit = named_before_emit; }
}  // namespace

namespace stc {
GApplication *second_name(const std::string &id) {
    return G_APPLICATION(g_object_new(named_get_type(), "application-id", id.c_str(), "flags", G_APPLICATION_HANDLES_OPEN, nullptr));
}

void serve(GApplication *app) {
    // GTK's start sets a class of its own.
    g_signal_connect(app, "startup", callback([](GApplication *, gpointer) {
        gdk_set_program_class(stc::kAppId);
    }), nullptr);
    g_signal_connect(app, "activate", callback([](GApplication *a, gpointer) {
        gtk_window_present(GTK_WINDOW(instance(a, false)->window));
    }), nullptr);
    g_signal_connect(app, "open", callback([](GApplication *a, GFile **files, gint count, const gchar *, gpointer) {
        auto *w = instance(a, true);
        gtk_window_present(GTK_WINDOW(w->window));
        int opened = 0;
        for (gint i = 0; i < count; ++i) {
            char *path = g_file_get_path(files[i]);
            if (!path) {
                w->message("Only local files can be opened.");
                continue;
            }
            if (g_file_test(path, G_FILE_TEST_IS_DIR)) {
                if (w->project_file.empty()) w->open_folder(path);
                else w->add_folder(path);
                g_free(path);
                continue;
            }
            std::string file;
            long line = 0, column = 0;
            parse_location(path, file, line, column);
            g_free(path);
            w->open_path(file, line, column);
            ++opened;
        }
        if (!opened) w->show_pending();
    }), nullptr);
    // The running instance publishes its build. A launch of a different build,
    // such as one just installed, tells it, so it can offer to restart.
    const std::string build = process::build_id();
    auto *build_action = g_simple_action_new_stateful("build", nullptr, g_variant_new_string(build.c_str()));
    g_action_map_add_action(G_ACTION_MAP(app), G_ACTION(build_action));
    g_object_unref(build_action);
    auto *notice = g_simple_action_new("build-notice", G_VARIANT_TYPE_STRING);
    g_signal_connect(notice, "activate", callback([](GSimpleAction *, GVariant *value, GApplication *a) {
        if (auto *w = static_cast<Window *>(g_object_get_data(G_OBJECT(a), "editor")); w && !w->closed)
            w->build_notice(g_variant_get_string(value, nullptr));
    }), app);
    g_action_map_add_action(G_ACTION_MAP(app), G_ACTION(notice));
    g_object_unref(notice);
    // When the window was used last, so that files go there.
    auto *used = g_simple_action_new_stateful("window", nullptr, g_variant_new_string(""));
    g_action_map_add_action(G_ACTION_MAP(app), G_ACTION(used));
    g_object_unref(used);
}

void mark_used(GApplication *app, const std::string &state) {
    if (auto *used = app ? g_action_map_lookup_action(G_ACTION_MAP(app), "window") : nullptr)
        g_simple_action_set_state(G_SIMPLE_ACTION(used), g_variant_new_string(state.c_str()));
}
}  // namespace stc

namespace {

// Kept open: the application made after this one uses the same connection, and
// opening another takes a millisecond of the start.
GDBusConnection *session_bus() {
    static GDBusConnection *bus = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, nullptr);
    return bus;
}

// Whether another STC has the name on the session bus.
bool running(const std::string &id) {
    GDBusConnection *bus = session_bus();
    if (!bus) return false;
    gboolean has = false;
    if (GVariant *reply = g_dbus_connection_call_sync(bus, "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus",
                                                      "NameHasOwner", g_variant_new("(s)", id.c_str()), G_VARIANT_TYPE("(b)"),
                                                      G_DBUS_CALL_FLAGS_NONE, 1000, nullptr, nullptr)) {
        g_variant_get(reply, "(b)", &has);
        g_variant_unref(reply);
    }
    return has;
}

// The window of STC that was used last: its name on the bus and its project.
struct Used {
    std::string id, project;
    gint64 when = -1;
};
Used used_last() {
    Used best;
    GDBusConnection *bus = session_bus();
    if (!bus) return best;
    std::vector<std::string> names;
    if (GVariant *reply = g_dbus_connection_call_sync(bus, "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus",
                                                      "ListNames", nullptr, G_VARIANT_TYPE("(as)"), G_DBUS_CALL_FLAGS_NONE, 1000, nullptr, nullptr)) {
        GVariantIter *all = nullptr;
        const gchar *name = nullptr;
        g_variant_get(reply, "(as)", &all);
        while (g_variant_iter_next(all, "&s", &name))
            if (const std::string_view n = name; n.starts_with(stc::kAppId) && !n.ends_with(".settings")) names.push_back(name);
        g_variant_iter_free(all);
        g_variant_unref(reply);
    }
    for (const std::string &name : names) {
        std::string path = "/";
        for (const char c : name) path += c == '.' ? '/' : c == '-' ? '_' : c;
        GVariant *reply = g_dbus_connection_call_sync(bus, name.c_str(), path.c_str(), "org.gtk.Actions", "Describe", g_variant_new("(s)", "window"),
                                                      G_VARIANT_TYPE("((bgav))"), G_DBUS_CALL_FLAGS_NO_AUTO_START, 500, nullptr, nullptr);
        if (!reply) continue;  // Of a version before 0.7.9.
        GVariantIter *states = nullptr;
        GVariant *state = nullptr;
        g_variant_get(reply, "((bgav))", nullptr, nullptr, &states);
        while (g_variant_iter_next(states, "v", &state)) {
            // The time, the state folder and the project, each on a line.
            if (g_variant_is_of_type(state, G_VARIANT_TYPE_STRING)) {
                const std::string text = g_variant_get_string(state, nullptr);
                const auto a = text.find('\n'), b = text.find('\n', a + 1);
                if (a != std::string::npos && b != std::string::npos && text.substr(a + 1, b - a - 1) == stc::process::info().state_dir)
                    if (const gint64 when = g_ascii_strtoll(text.c_str(), nullptr, 10); when > best.when) best = {name, text.substr(b + 1), when};
            }
            g_variant_unref(state);
        }
        g_variant_iter_free(states);
        g_variant_unref(reply);
    }
    return best;
}
}  // namespace

int main(int argc, char **argv) {
    stc::process::init(argc, argv);
    using stc::WindowKind;
    WindowKind kind = WindowKind::Session;
    bool last_project = true, in_project = false;
    std::string place;  // Where to open the settings.
    std::vector<char *> args{argv[0]};
    std::vector<std::filesystem::path> projects, missing;
    bool options = true;
    for (int i = 1; i < argc; ++i) {
        const std::string_view a = argv[i];
        if (options && a == "--") {
            options = false;
        } else if (options && a == "--version") {
            std::puts("STC " STC_VERSION);
            return 0;
        } else if (options && (a == "--help" || a == "-h")) {
            usage();
            return 0;
        } else if (options && a == "--new-instance") {
            kind = WindowKind::Separate;
        } else if (options && a == "--new-project") {
            kind = WindowKind::NewProject;
        } else if (options && a == "--no-project") {
            last_project = false;
        } else if (options && a == "--in-project") {
            in_project = true;
        } else if (options && (a == "--settings" || a.starts_with("--settings="))) {
            kind = WindowKind::Settings;
            if (a.size() > 11) place = a.substr(11);
        } else if (options && a.starts_with("-") && a != "-") {
            std::fprintf(stderr, "stc: unknown option %s\n", argv[i]);
            usage();
            return 2;
        } else if (const std::filesystem::path path = argv[i]; stc::project_file::named(path)) {
            std::error_code ec;
            // The plain window shows a damaged one as text and says why.
            if (!std::filesystem::exists(path, ec))
                missing.push_back(stc::project_file::canonical(path));
            else if (stc::project_file::problem(stc::project_file::read(path)).empty())
                projects.push_back(stc::project_file::canonical(path));
            else
                args.push_back(argv[i]);
        } else {
            args.push_back(argv[i]);
        }
    }
    // A project has a process of its own, named after its file.
    for (size_t i = 1; i < projects.size(); ++i) stc::process::start(projects[i].string());
    if (!projects.empty()) kind = WindowKind::Session;
    // One that is not there gives an empty window, and not what the plain one had.
    std::string gone;
    if (projects.empty() && !missing.empty() && kind != WindowKind::Settings) {
        kind = WindowKind::NewProject;
        gone = missing[0].string();
    }
    for (size_t i = gone.empty() ? 0 : 1; i < missing.size(); ++i) stc::process::start(missing[i].string());
    if (kind == WindowKind::Settings) args.resize(1);
    std::string project = projects.empty() ? "" : projects[0].string();
    stc::start_fonts();  // Meanwhile the session bus may be asked for the window to use.
    stc::init_umask();
    Used window;
    bool resume = false;  // Files, and no window to take them.
    if (project.empty() && kind == WindowKind::Session && args.size() > 1) {
        std::string file;
        long line = 0, column = 0;
        parse_location(args[1], file, line, column);
        std::error_code ec;
        const auto path = std::filesystem::absolute(file, ec).lexically_normal();
        if (!std::filesystem::is_directory(path, ec)) {
            // Several windows may be there: the one used last is the current one.
            if (!in_project && last_project) window = used_last();
            project = !window.id.empty() || !last_project ? window.project
                                                          : stc::project_file::owner_of(stc::process::info().state_dir, path).value_or("").string();
            resume = window.id.empty() && last_project && !in_project && project.empty();
        }
    }
    // The project shown last opens again, unless the plain window is there or,
    // without files, its own. Files open in it, as in Sublime Text.
    if (const auto last = stc::project_file::last(stc::process::info().state_dir);
        last_project && !last.empty() && project.empty() && kind == WindowKind::Session && (args.size() == 1 || resume) &&
        stc::process::info().restarted_from.empty() && !running(stc::kAppId) && (resume || !running(stc::project_file::app_id(last)))) {
        std::error_code ec;
        if (stc::project_file::problem(stc::project_file::read(last)).empty()) {
            project = last.string();
        } else {
            gone = last.string();
            if (!std::filesystem::exists(last, ec)) kind = WindowKind::NewProject;
            // On a drive that is not there it may come back.
            if (std::filesystem::is_directory(last.parent_path(), ec))
                std::filesystem::remove(std::filesystem::path(stc::process::info().state_dir) / "last-project", ec);
        }
    }
    // The desktop finds a window's menu entry, icon and dock place by this
    // name: Wayland's app_id is the program name, X11 has its window class.
    g_set_prgname(stc::kAppId);
    const bool own = kind == WindowKind::Separate || kind == WindowKind::NewProject;
    auto flags = static_cast<GApplicationFlags>(G_APPLICATION_HANDLES_OPEN
                                                | (own ? G_APPLICATION_NON_UNIQUE : 0));
    const std::string app_id = !window.id.empty() ? window.id : kind == WindowKind::Settings ? std::string(stc::kAppId) + ".settings" : project.empty() ? stc::kAppId : stc::project_file::app_id(project);
    auto *app = gtk_application_new(app_id.c_str(), flags);
    if (!project.empty()) g_object_set_data_full(G_OBJECT(app), "project", g_strdup(project.c_str()), g_free);
    if (!gone.empty()) g_object_set_data_full(G_OBJECT(app), "gone", g_strdup(gone.c_str()), g_free);
    g_object_set_data(G_OBJECT(app), "kind", GINT_TO_POINTER(static_cast<int>(kind)));
    if (kind == WindowKind::Settings) {
        // The window that is open already goes to the place.
        g_object_set_data_full(G_OBJECT(app), "place", g_strdup(place.c_str()), g_free);
        auto *show = g_simple_action_new("show", G_VARIANT_TYPE_STRING);
        g_signal_connect(show, "activate", stc::callback([](GSimpleAction *, GVariant *value, GApplication *a) {
            if (auto *w = static_cast<stc::Window *>(g_object_get_data(G_OBJECT(a), "editor")); w && !w->closed)
                w->show_settings(g_variant_get_string(value, nullptr));
        }), app);
        g_action_map_add_action(G_ACTION_MAP(app), G_ACTION(show));
        g_object_unref(show);
    }
    stc::serve(G_APPLICATION(app));
    const std::string build = stc::process::build_id();
    // The window may have gone since. A separate one has a name only for itself.
    if (window.id.starts_with(std::string(stc::kAppId) + ".w") && g_application_register(G_APPLICATION(app), nullptr, nullptr) &&
        !g_application_get_is_remote(G_APPLICATION(app)))
        g_object_set_data(G_OBJECT(app), "kind", GINT_TO_POINTER(static_cast<int>(WindowKind::Separate)));
    if (!own && g_application_register(G_APPLICATION(app), nullptr, nullptr) &&
        g_application_get_is_remote(G_APPLICATION(app))) {
        auto *group = G_ACTION_GROUP(app);
        if (kind == WindowKind::Settings) g_action_group_activate_action(group, "show", g_variant_new_string(place.c_str()));
        if (GVariant *state = g_action_group_has_action(group, "build") ? g_action_group_get_action_state(group, "build")
                                                                       : nullptr) {
            const std::string running = g_variant_get_string(state, nullptr);
            // Compare version and binary; the launch path may differ for the same build.
            auto head = [](const std::string &id) { return id.substr(0, id.rfind('\n')); };
            if (head(running) != head(build))
                g_action_group_activate_action(group, "build-notice", g_variant_new_string(build.c_str()));
            g_variant_unref(state);
        }
    }
    for (int signal : {SIGTERM, SIGINT, SIGHUP}) {
        g_unix_signal_add(signal, [](gpointer data) -> gboolean {
            auto *a = static_cast<GtkApplication *>(data);
            if (auto *w = static_cast<stc::Window *>(g_object_get_data(G_OBJECT(a), "editor")); w && !w->closed)
                w->request_quit(true);
            else
                g_application_quit(G_APPLICATION(a));
            return G_SOURCE_CONTINUE;
        }, app);
    }
    const int result = g_application_run(G_APPLICATION(app), static_cast<int>(args.size()), args.data());
    g_object_unref(app);
    stc::fonts_ready();  // A launch that only passed its files on never made a window.
    if (stc::process::restart_pending()) stc::process::exec_restart();
    return result;
}
