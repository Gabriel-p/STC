#pragma once

// Project files, NAME.project.stc: what one project's window shows, in the
// format of session.ini. A window owns its project file and keeps it up to
// date. Only unsaved text stays out of it, in projects/<id> of the state folder.

#include "io/disk.hpp"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace stc {
// Of the program on the desktop, and of the plain window on the session bus;
// the names of the other windows add to it.
constexpr const char *kAppId = "io.github.stc.Editor";
}  // namespace stc

namespace stc::project_file {

constexpr std::string_view extension = ".project.stc";
constexpr int format = 1;

bool named(const fs::path &path);            // Whether its name is a project file's.
std::string title(const fs::path &path);     // The name without the extension.
fs::path with_extension(const fs::path &path);
fs::path canonical(const fs::path &path);    // One path per file, through symbolic links.
std::string app_id(const fs::path &path);    // The name its window has on the session bus.
std::string read(const fs::path &path);
std::string problem(const std::string &text);  // Why the text is not a project file, or empty.
std::string id_in(const std::string &text);    // Empty without a usable one.

// Paths under the project file's folder are stored relative to it, so the
// folder can move or go to another computer. Others are stored whole.
std::string to_saved(const fs::path &path, const fs::path &dir);
fs::path from_saved(const std::string &text, const fs::path &dir);

// Where the project's unsaved text is, found by the id in the file. A copy of a
// project file gets an id of its own; a moved one keeps its id.
struct Place {
    std::string id;
    fs::path state;
    fs::path before;  // The folder the file was in when it was last open here, if another.
};
Place find_place(const fs::path &state_dir, const fs::path &file, const std::string &id);
void remember_place(const Place &place, const fs::path &file);

// The folder that relative paths start from: the file's own, unless only the
// project file moved and what it names stayed behind in its former folder.
fs::path base_folder(const fs::path &file, const fs::path &before, const std::vector<std::string> &saved);

// Tells other STC processes, for as long as this one runs, that the project is
// open and which folders it has.
class OpenMark {
public:
    OpenMark() = default;
    ~OpenMark();
    OpenMark(const OpenMark &) = delete;
    void set(const fs::path &state, const fs::path &file, const std::vector<fs::path> &folders);

private:
    fs::path state;
    std::string written;
    int fd = -1;
};

// The open project whose folders hold the file; the innermost folder decides.
std::optional<fs::path> owner_of(const fs::path &state_dir, const fs::path &file);
// So many of the project files opened here that still exist, the latest first, without one of them.
// Looks at no more than tries of them, and tells if there were others.
std::vector<fs::path> recent(const fs::path &state_dir, size_t most, const fs::path &without = {}, size_t tries = SIZE_MAX, bool *others = nullptr);
// The project shown when STC was last closed, or empty.
fs::path last(const fs::path &state_dir);
// Recovery folders of projects whose file is gone, each with that file.
std::vector<std::pair<fs::path, fs::path>> abandoned(const fs::path &state_dir);

}  // namespace stc::project_file
