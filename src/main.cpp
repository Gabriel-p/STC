#include "app/process.hpp"
#include "app/window.hpp"

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fontconfig/fontconfig.h>
#include <glib-unix.h>
#include <regex>
#include <thread>

namespace stc {
extern const gint64 process_started = g_get_monotonic_time();

namespace {
std::thread font_thread;
}

// The bundled JetBrains Mono, the default editor font, is added for this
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
            for (const char *name : {"JetBrainsMono-Regular.ttf", "JetBrainsMono-Bold.ttf", "JetBrainsMono-Italic.ttf"})
                added += FcConfigAppFontAddFile(nullptr, reinterpret_cast<const FcChar8 *>((fonts / name).c_str()));
            break;
        }
        if (g_getenv("STC_TRACE")) std::fprintf(stderr, "fonts added=%d\n", added);
    });
}

void fonts_ready() {
    if (font_thread.joinable()) font_thread.join();
}

Window *instance(GtkApplication *app, bool with_files) {
    auto *w = static_cast<Window *>(g_object_get_data(G_OBJECT(app), "editor"));
    if (!w) {
        w = new Window(app, with_files, g_object_get_data(G_OBJECT(app), "new-instance") != nullptr);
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
    static const std::regex suffix(R"(^(.*?):(\d+)(?::(\d+))?$)");
    std::smatch m;
    if (std::regex_match(path, m, suffix) && !g_file_test(path.c_str(), G_FILE_TEST_EXISTS)) {
        file = m[1];
        line = std::stol(m[2]);
        if (m[3].matched) column = std::stol(m[3]);
    }
}

void usage() {
    std::puts("Usage: stc [--new-instance] [folder] [file[:line[:column]] ...]\n\n"
              "  A folder opens as the project: side bar, Go to File and Find in Files.\n"
              "  A running STC receives the request unless --new-instance is given.\n\n"
              "  --new-instance  Start a separate process without restoring the session.\n"
              "  --version       Print the version.");
}
}  // namespace

int main(int argc, char **argv) {
    stc::process::init(argc, argv);
    bool new_instance = false;
    std::vector<char *> args{argv[0]};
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
            new_instance = true;
        } else if (options && a.starts_with("-") && a != "-") {
            std::fprintf(stderr, "stc: unknown option %s\n", argv[i]);
            usage();
            return 2;
        } else {
            args.push_back(argv[i]);
        }
    }
    stc::start_fonts();
    stc::init_umask();
    // The desktop finds a window's menu entry, icon and dock place by this
    // name: Wayland's app_id is the program name, X11 has its window class.
    g_set_prgname("io.github.stc.Editor");
    auto flags = static_cast<GApplicationFlags>(G_APPLICATION_HANDLES_OPEN
                                                | (new_instance ? G_APPLICATION_NON_UNIQUE : 0));
    auto *app = gtk_application_new("io.github.stc.Editor", flags);
    if (new_instance) g_object_set_data(G_OBJECT(app), "new-instance", GINT_TO_POINTER(1));
    // GTK's start sets a class of its own.
    g_signal_connect(app, "startup", stc::callback([](GtkApplication *, gpointer) {
        gdk_set_program_class("io.github.stc.Editor");
    }), nullptr);
    g_signal_connect(app, "activate", stc::callback([](GtkApplication *a, gpointer) {
        gtk_window_present(GTK_WINDOW(stc::instance(a, false)->window));
    }), nullptr);
    g_signal_connect(app, "open", stc::callback([](GtkApplication *a, GFile **files, gint count, const gchar *, gpointer) {
        auto *w = stc::instance(a, true);
        gtk_window_present(GTK_WINDOW(w->window));
        int opened = 0;
        for (gint i = 0; i < count; ++i) {
            char *path = g_file_get_path(files[i]);
            if (!path) {
                w->message("Only local files can be opened.");
                continue;
            }
            if (g_file_test(path, G_FILE_TEST_IS_DIR)) {
                w->open_folder(path);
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
    const std::string build = stc::process::build_id();
    auto *build_action = g_simple_action_new_stateful("build", nullptr, g_variant_new_string(build.c_str()));
    g_action_map_add_action(G_ACTION_MAP(app), G_ACTION(build_action));
    g_object_unref(build_action);
    auto *notice = g_simple_action_new("build-notice", G_VARIANT_TYPE_STRING);
    g_signal_connect(notice, "activate", stc::callback([](GSimpleAction *, GVariant *value, GtkApplication *a) {
        if (auto *w = static_cast<stc::Window *>(g_object_get_data(G_OBJECT(a), "editor")); w && !w->closed)
            w->build_notice(g_variant_get_string(value, nullptr));
    }), app);
    g_action_map_add_action(G_ACTION_MAP(app), G_ACTION(notice));
    g_object_unref(notice);
    if (!new_instance && g_application_register(G_APPLICATION(app), nullptr, nullptr) &&
        g_application_get_is_remote(G_APPLICATION(app))) {
        auto *group = G_ACTION_GROUP(app);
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
