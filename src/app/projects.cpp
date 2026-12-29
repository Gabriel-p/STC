// Project files: loading, keeping them up to date, Save Project As, and the
// other STC processes, one for each open project.

#include "app/process.hpp"
#include "app/window.hpp"

#include <unistd.h>

#include <algorithm>
#include <cstdio>

namespace stc {
// The version of the file this window goes by. Used on the journal's thread.
struct Window::ProjectDisk {
    enum Result { Saved, Changed, Gone, Failed };
    Stamp stamp;
    std::string text, error;

    Result write(const fs::path &file, const std::string &data, bool force) {
        error.clear();
        const Stamp now = Stamp::of(file);
        if (!force && stamp.exists && !now.exists) return Gone;
        if (!force && now.exists && !now.same(stamp)) {
            // Only touched, as when a folder is synchronized or checked out again?
            const std::string there = project_file::read(file);
            if (there != text && there != data) return Changed;
            stamp = now;
        }
        if (now.exists && ::access(file.c_str(), W_OK)) {
            error = "It is read-only.";
            return Failed;
        }
        SaveJob job;
        job.target = file;
        job.bytes = data;
        job.expected = stamp;
        job.overwrite = force;
        job.break_links = true;
        job.run();
        if (job.status == SaveJob::Conflict || job.status == SaveJob::Exists) return Changed;
        if (job.status != SaveJob::Ok) {
            error = job.error;
            return Failed;
        }
        stamp = job.result;
        text = data;
        return Saved;
    }
};

namespace {
std::string file_name(const fs::path &file) { return file.filename().string(); }

void name_filter(GtkFileChooser *chooser) {
    auto *filter = gtk_file_filter_new();
    gtk_file_filter_set_name(filter, "STC projects (*.project.stc)");
    gtk_file_filter_add_pattern(filter, "*.project.stc");
    gtk_file_chooser_add_filter(chooser, filter);
}
}  // namespace

// Called before anything of the session is read.
void Window::load_project(const fs::path &file) {
    project_disk = std::make_shared<ProjectDisk>();
    project_disk->stamp = Stamp::of(file);
    project_disk->text = project_text = project_file::read(file);
    project_file = file;
    const auto place = project_file::find_place(state_dir, file, project_file::id_in(project_text));
    project_id = place.id;
    project_before = place.before;
    own_state = place.state;
    project_file::remember_place(place, file);
    // main() has read it too, so this is a file that changed since.
    if (const std::string why = project_file::problem(project_text); !why.empty()) {
        project_held = "is not a project file any more: " + why;
        startup_notes.push_back(file_name(file) + " " + project_held + ".");
    }
}

void Window::mark_project() {
    if (project_file.empty()) return;
    std::vector<fs::path> folders;
    if (!project_root.empty()) folders.push_back(project_root);
    for (const auto &f : more_folders) folders.push_back(f->path);
    project_mark.set(own_state, project_file, folders);
}

// Saves on its own a moment after each change, and when the window closes.
void Window::save_project(bool asked) {
    if (project_file.empty()) return save_project_as();
    if (!asked && !project_held.empty()) return;
    std::string text = session_data();
    if (!asked && text == project_text) return;
    project_text = text;
    auto result = std::make_shared<std::pair<ProjectDisk::Result, std::string>>();
    journal->run([disk = project_disk, file = project_file, text = std::move(text), asked, result] {
        result->first = disk->write(file, text, asked);
        result->second = disk->error;
    }, [this, file = project_file, asked, result] {
        if (closed || quitting || file != project_file) return;
        const std::string name = file_name(file);
        const char *status = "saved";
        switch (result->first) {
        case ProjectDisk::Saved:
            project_held.clear();
            project_failed = false;
            if (asked) message("Saved " + display_path(file) + ".");
            break;
        case ProjectDisk::Changed:
            status = "changed";
            project_held = "was changed by another program";
            message(name + " was changed by another program and is not saved over it. Project: Save Project keeps this "
                           "window's version; to load the new one, close the window and open the project again.");
            break;
        case ProjectDisk::Gone:
            status = "gone";
            project_held = "was moved or deleted";
            message(name + " was moved or deleted. Project: Save Project writes it again.");
            break;
        case ProjectDisk::Failed:
            status = "failed";
            project_text.clear();  // Not on disk: the next change tries again.
            if (asked || !std::exchange(project_failed, true)) message("Could not save " + name + ". " + result->second);
            break;
        }
        if (trace) std::fprintf(stderr, "project %s %s\n", status, name.c_str());
    });
}

// The window becomes the project's: its tabs, folders and unsaved text go
// there, and the plain session starts empty the next time.
void Window::save_project_as() {
    if (trace) std::fprintf(stderr, "dialog project save\n");
    dialog_open = true;
    auto *picker = gtk_file_chooser_dialog_new("Save Project As", GTK_WINDOW(window), GTK_FILE_CHOOSER_ACTION_SAVE,
                                               "_Cancel", GTK_RESPONSE_CANCEL, "_Save", GTK_RESPONSE_ACCEPT, nullptr);
    auto *chooser = GTK_FILE_CHOOSER(picker);
    name_filter(chooser);
    const Buffer *b = active_buffer();
    const fs::path folder = !project_file.empty() ? project_file.parent_path()
                            : !project_root.empty() ? project_root
                            : b && !b->path.empty() ? b->path.parent_path() : fs::path(g_get_home_dir());
    const std::string name = !project_file.empty() ? project_file::title(project_file)
                             : !project_root.empty() ? project_root.filename().string() : "untitled";
    gtk_file_chooser_set_current_folder(chooser, folder.c_str());
    gtk_file_chooser_set_current_name(chooser, (name + std::string(project_file::extension)).c_str());
    fs::path chosen;
    if (gtk_dialog_run(GTK_DIALOG(picker)) == GTK_RESPONSE_ACCEPT) {
        char *path = gtk_file_chooser_get_filename(chooser);
        if (path) chosen = path;
        g_free(path);
    }
    gtk_widget_destroy(picker);
    dialog_open = false;
    gtk_widget_grab_focus(current().view->edit.widget);
    if (chosen.empty()) return;

    const fs::path file = project_file::canonical(project_file::with_extension(chosen));
    if (file == project_file) return save_project(true);
    std::error_code ec;
    // Asked here, as the name may have got its extension only now.
    if (fs::exists(file, ec) &&
        ask("Replace " + file_name(file) + "?", "It is already in " + display_path(file.parent_path()) + ".",
            {{"_Cancel", 0}, {"_Replace", 1}}, 0) != 1)
        return;

    // Its name on the session bus comes first: a window that has the project
    // open already has it.
    auto *named = second_name(project_file::app_id(file));
    g_object_set_data(G_OBJECT(named), "editor", this);
    serve(named);
    GError *error = nullptr;
    if (!g_application_register(named, nullptr, &error)) {
        message("Could not make this the window of " + file_name(file) + ": " + (error ? error->message : "unknown error"));
        g_clear_error(&error);
        g_object_unref(named);
        return;
    }
    if (g_application_get_is_remote(named)) {
        g_object_unref(named);
        return message(file_name(file) + " is open in another window. Close that one first, or choose another name.");
    }

    // Replacing a project keeps its id, so its unsaved text is not left behind.
    const auto place = project_file::find_place(state_dir, file, project_file::id_in(project_file::read(file)));
    const std::string was_id = std::exchange(project_id, place.id);
    const fs::path was_file = project_file;
    std::string plain = was_file.empty() ? session_data(false) : "";
    project_file = file;
    const std::string text = session_data();
    auto disk = std::make_shared<ProjectDisk>();
    if (disk->write(file, text, true) != ProjectDisk::Saved) {
        project_file = was_file;
        project_id = was_id;
        g_object_unref(named);
        message("Could not save " + file_name(file) + ". " + disk->error);
        return;
    }
    project_file::remember_place(place, file);
    if (start_guard_timer) start_guard_done();
    if (session_enabled && was_file.empty()) {
        journal->write_file(own_state / "session.ini", std::move(plain));
    } else if (!was_file.empty() && project_held.empty()) {
        // The other project keeps what it had, as of now.
        project_file = was_file;
        project_id = was_id;
        std::string last = session_data();
        journal->run([disk = project_disk, was_file, last = std::move(last)] { disk->write(was_file, last, false); });
        project_file = file;
        project_id = place.id;
    }
    // New launches of what this window was start afresh.
    if (project_app) {
        g_object_unref(project_app);
    } else if (GDBusConnection *bus = g_application_get_dbus_connection(G_APPLICATION(app))) {
        const char *id = g_application_get_application_id(G_APPLICATION(app));
        GVariant *reply = g_dbus_connection_call_sync(bus, "org.freedesktop.DBus", "/org/freedesktop/DBus",
                                                      "org.freedesktop.DBus", "ReleaseName", g_variant_new("(s)", id),
                                                      nullptr, G_DBUS_CALL_FLAGS_NONE, 1000, nullptr, nullptr);
        if (reply) g_variant_unref(reply);
    }
    project_app = named;
    note_used();
    project_disk = disk;
    project_text = text;
    project_held.clear();
    project_before.clear();
    own_state = place.state;
    session_enabled = true;
    if (!was_file.empty()) repl_new_ids();  // The other project has these tabs too.
    keep_repls(true);
    if (!journal->relocate(own_state / "recovery") && trace) std::fprintf(stderr, "recovery folder stays\n");
    mark_project();
    title();
    if (trace) std::fprintf(stderr, "project taken %s\n", file.c_str());
    recents_soon();
    remember_last();
    message("Saved as " + display_path(file) + ". This window is the project's now and keeps the file up to date.");
}

// A separate window takes no name of its own from GTK. With one, the settings
// know that it is there, and files opened in the desktop find it.
void Window::take_name() {
    if (own_app || (kind != WindowKind::Separate && kind != WindowKind::NewProject)) return;
    own_app = second_name(std::string(kAppId) + ".w" + std::to_string(::getpid()));
    g_object_set_data(G_OBJECT(own_app), "editor", this);
    serve(own_app);
    if (!g_application_register(own_app, nullptr, nullptr)) return g_object_unref(std::exchange(own_app, nullptr));
    note_used();
}

// Tells launches of STC that this window is the current one. See used_last.
void Window::note_used() {
    if (kind == WindowKind::Settings || closed || quitting) return;
    const std::string state = std::to_string(g_get_monotonic_time()) + "\n" + state_dir.string() + "\n" + project_file.string();
    for (GApplication *each : {G_APPLICATION(app), project_app, own_app}) mark_used(each, state);
}

// The project shown last opens again when STC starts without files. The plain
// window takes its place only if there was something in it.
void Window::remember_last() {
    if (kind != WindowKind::Session && project_file.empty()) return;
    const fs::path last = state_dir / "last-project";
    std::error_code ec;
    if (!project_file.empty() && !project_closing && settings.remember_session) return journal->write_file(last, project_file.string() + "\n");
    const bool used = !project_file.empty() || !project_root.empty() || !settings.remember_session ||
                      std::any_of(buffers.begin(), buffers.end(), [](const BufferPtr &b) { return b->label.empty() && (b->dirty || !b->path.empty()); });
    if (used && fs::exists(last, ec)) journal->remove_file(last);
}

bool Window::open_project(const fs::path &path) {
    const fs::path file = project_file::canonical(path);
    if (file == project_file) {
        message("This window shows " + file_name(file) + ".");
        return true;
    }
    if (std::error_code ec; !fs::exists(file, ec)) {
        if (launch({file.string()})) message(file_name(file) + " was not found. An empty window opens in its place.");
        return true;
    }
    if (const std::string why = project_file::problem(project_file::read(file)); !why.empty()) {
        startup_text = file_name(file) + " is not a project STC can open: " + why + ". It is shown as text.";
        message(startup_text);
        return false;
    }
    if (trace) std::fprintf(stderr, "project launch %s\n", file.c_str());
    if (launch({file.string()})) message("Opening " + file_name(file) + " in its own window.");
    return true;
}

void Window::choose_project() {
    if (trace) std::fprintf(stderr, "dialog project open\n");
    dialog_open = true;
    auto *picker = gtk_file_chooser_dialog_new("Open Project", GTK_WINDOW(window), GTK_FILE_CHOOSER_ACTION_OPEN,
                                               "_Cancel", GTK_RESPONSE_CANCEL, "_Open", GTK_RESPONSE_ACCEPT, nullptr);
    name_filter(GTK_FILE_CHOOSER(picker));
    const auto known = project_file::recent(state_dir, 1);
    const fs::path from = !project_file.empty() ? project_file.parent_path()
                          : !known.empty() ? known.front().parent_path()
                          : !project_root.empty() ? project_root : fs::path(g_get_home_dir());
    gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(picker), from.c_str());
    std::optional<fs::path> chosen;
    if (gtk_dialog_run(GTK_DIALOG(picker)) == GTK_RESPONSE_ACCEPT)
        if (char *path = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(picker))) {
            chosen = path;
            g_free(path);
        }
    gtk_widget_destroy(picker);
    dialog_open = false;
    gtk_widget_grab_focus(current().view->edit.widget);
    if (chosen && !open_project(*chosen)) open_path(*chosen, 1);
}

void Window::recent_projects() {
    palette_items.clear();
    for (const auto &file : project_file::recent(state_dir, 50, project_file))
        palette_items.push_back({project_file::title(file), home_path(file.parent_path()), [this, file] { open_path(file); }});
    if (palette_items.empty())
        return message("No other projects yet. Project: Save Project As makes one of this window.");
    show_items("Open a recent project");
}

void Window::use_folder(const fs::path &dir) {
    if (project_file.empty() || project_root.empty() || project_folder(dir) == dir) return open_folder(dir);
    if (launch({dir.string()}))
        message("Opened " + home_path(dir) + " outside this project. Project: Add Folder to Project adds one to it.");
}

bool Window::launch(const std::vector<std::string> &args) {
    std::string line;
    auto add = [&](const std::string &text) {
        char *quoted = g_shell_quote(text.c_str());
        for (const char *c = quoted; *c; ++c) line += *c == '%' ? std::string("%%") : std::string(1, *c);
        line += ' ';
        g_free(quoted);
    };
    add(process::info().relaunch);
    if (args.empty() || !args[0].starts_with("--")) add("--");  // Paths are absolute, so only options start so.
    for (const auto &arg : args) add(arg);
    GError *error = nullptr;
    GAppInfo *info = g_app_info_create_from_commandline(line.c_str(), "STC", G_APP_INFO_CREATE_SUPPORTS_STARTUP_NOTIFICATION, &error);
    bool ok = false;
    if (info) {
        // Carries the right to take the focus over to the new window.
        auto *context = gdk_display_get_app_launch_context(gtk_widget_get_display(window));
        gdk_app_launch_context_set_timestamp(context, gtk_get_current_event_time());
        ok = g_app_info_launch(info, nullptr, G_APP_LAUNCH_CONTEXT(context), &error);
        g_object_unref(context);
        g_object_unref(info);
    }
    if (!ok) message(std::string("Could not start another STC: ") + (error ? error->message : "unknown error"));
    g_clear_error(&error);
    return ok;
}

}  // namespace stc
