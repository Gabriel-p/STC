#include "projectfile.hpp"

#include <fcntl.h>
#include <glib.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cinttypes>
#include <cstdio>
#include <fstream>
#include <random>
#include <sstream>
#include <utility>

namespace stc::project_file {
namespace {
constexpr size_t kLargest = 16u << 20;  // No project file comes near this.

std::string new_id() {
    std::random_device random;
    char text[33];
    std::snprintf(text, sizeof text, "%08x%08x%08x%08x", random(), random(), random(), random());
    return text;
}

bool within(const std::string &path, const std::string &dir) {
    return path.starts_with(dir) && (path.size() == dir.size() || dir.back() == '/' || path[dir.size()] == '/');
}

std::vector<fs::path> places(const fs::path &state_dir) {
    std::vector<fs::path> out;
    std::error_code ec;
    for (const auto &entry : fs::directory_iterator(state_dir / "projects", ec)) out.push_back(entry.path());
    return out;
}

// Open file description locks: another process can ask whether one is held
// without taking it, and closing another descriptor does not release it.
struct flock whole_file() {
    struct flock lock {};
    lock.l_type = F_WRLCK;
    lock.l_whence = SEEK_SET;
    return lock;
}
}  // namespace

bool named(const fs::path &path) {
    const std::string name = path.filename().string();
    return name.size() > extension.size() && name.ends_with(extension);
}

std::string title(const fs::path &path) {
    const std::string name = path.filename().string();
    return named(path) ? name.substr(0, name.size() - extension.size()) : name;
}

fs::path with_extension(const fs::path &path) {
    if (named(path)) return path;
    std::string name = path.filename().string();
    for (const std::string_view part : {std::string_view(".stc"), std::string_view(".project")})
        if (name.size() > part.size() && name.ends_with(part)) name.resize(name.size() - part.size());
    return path.parent_path() / (name + std::string(extension));
}

fs::path canonical(const fs::path &path) {
    std::error_code ec;
    const fs::path real = fs::weakly_canonical(path, ec);
    if (!ec && real.is_absolute()) return real;
    return fs::absolute(path, ec).lexically_normal();
}

std::string app_id(const fs::path &path) {
    char hash[24];
    std::snprintf(hash, sizeof hash, "%016" PRIx64, fnv1a(project_file::canonical(path).string()));
    return std::string(kAppId) + ".p" + hash;
}

std::string read(const fs::path &path) {
    std::error_code ec;
    if (!fs::is_regular_file(path, ec) || fs::file_size(path, ec) > kLargest) return {};
    std::ifstream in(path, std::ios::binary);
    std::stringstream s;
    s << in.rdbuf();
    return s.str();
}

std::string problem(const std::string &text) {
    if (text.empty()) return "it is empty or cannot be read";
    GKeyFile *key = g_key_file_new();
    GError *error = nullptr;
    std::string why;
    if (!g_key_file_load_from_data(key, text.data(), text.size(), G_KEY_FILE_NONE, &error)) {
        why = error->message;
        g_error_free(error);
    } else {
        const int found = g_key_file_get_integer(key, "project", "format", nullptr);
        if (found <= 0) why = "it has no format line under [project]";
        else if (found > format) why = "a newer STC wrote it";
    }
    g_key_file_free(key);
    return why;
}

std::string id_in(const std::string &text) {
    GKeyFile *key = g_key_file_new();
    std::string id;
    if (g_key_file_load_from_data(key, text.data(), text.size(), G_KEY_FILE_NONE, nullptr))
        if (char *value = g_key_file_get_string(key, "project", "id", nullptr)) {
            id = value;
            g_free(value);
        }
    g_key_file_free(key);
    // It names a folder, and the file may come from anywhere.
    const bool usable = id.size() == 32 && id.find_first_not_of("0123456789abcdef") == std::string::npos;
    return usable ? id : "";
}

std::string to_saved(const fs::path &path, const fs::path &dir) {
    if (path.empty()) return "";
    const fs::path clean = path.lexically_normal();
    if (dir.empty() || !within(clean.string(), dir.string())) return clean.string();
    return clean == dir ? "." : clean.lexically_relative(dir).string();
}

fs::path from_saved(const std::string &text, const fs::path &dir) {
    if (text.empty()) return {};
    fs::path path = fs::path(text);
    if (path.is_relative()) path = dir / path;
    path = path.lexically_normal();
    // "dir/." normalizes to "dir/".
    if (!path.has_filename() && path.has_relative_path()) path = path.parent_path();
    return path;
}

Place find_place(const fs::path &state_dir, const fs::path &file, const std::string &id) {
    Place place;
    if (!id.empty()) {
        const fs::path known = read(state_dir / "projects" / id / "path");
        if (known.empty() || known == file) {
            place.id = id;
        } else {
            place.before = known.parent_path();
            // The other file still has the id: this one is a copy.
            if (id_in(read(known)) != id) place.id = id;
        }
    }
    if (place.before == file.parent_path()) place.before.clear();
    if (place.id.empty()) place.id = new_id();
    place.state = state_dir / "projects" / place.id;
    return place;
}

void remember_place(const Place &place, const fs::path &file) {
    if (g_mkdir_with_parents(place.state.c_str(), 0700)) return;
    // Written anew each time: its age orders the recent projects.
    const fs::path path = place.state / "path", temp = place.state / "path.new";
    {
        std::ofstream out(temp, std::ios::binary);
        out << file.string();
        if (!out) return;
    }
    std::error_code ec;
    fs::rename(temp, path, ec);
}

fs::path base_folder(const fs::path &file, const fs::path &before, const std::vector<std::string> &saved) {
    const fs::path here = file.parent_path();
    std::error_code ec;
    if (before.empty() || before == here || !fs::is_directory(before, ec)) return here;
    int now = 0, then = 0;
    for (const auto &text : saved) {
        if (text.empty() || text == "." || text[0] == '/') continue;
        now += fs::exists(from_saved(text, here), ec);
        then += fs::exists(from_saved(text, before), ec);
    }
    return now && now >= then ? here : before;
}

OpenMark::~OpenMark() {
    if (fd >= 0) ::close(fd);
}

void OpenMark::set(const fs::path &where, const fs::path &file, const std::vector<fs::path> &folders) {
    std::string text = file.string() + "\n";
    for (const auto &folder : folders) text += folder.string() + "\n";
    if (where != state) {
        if (fd >= 0) ::close(fd);
        state = where;
        written.clear();
        fd = ::open((state / "open").c_str(), O_CREAT | O_RDWR | O_CLOEXEC, 0600);
        struct flock lock = whole_file();
        if (fd >= 0 && ::fcntl(fd, F_OFD_SETLK, &lock)) ::close(std::exchange(fd, -1));
    }
    if (fd < 0 || text == written) return;
    if (::ftruncate(fd, 0) == 0 && ::pwrite(fd, text.data(), text.size(), 0) == ssize_t(text.size())) written = text;
}

std::optional<fs::path> owner_of(const fs::path &state_dir, const fs::path &file) {
    std::optional<fs::path> best;
    size_t longest = 0;
    for (const auto &place : places(state_dir)) {
        const int fd = ::open((place / "open").c_str(), O_RDWR | O_CLOEXEC);
        if (fd < 0) continue;
        struct flock lock = whole_file();
        const bool running = ::fcntl(fd, F_OFD_GETLK, &lock) == 0 && lock.l_type != F_UNLCK;
        ::close(fd);
        if (!running) continue;
        std::istringstream lines(read(place / "open"));
        std::string project, folder;
        std::getline(lines, project);
        while (std::getline(lines, folder))
            if (folder.size() > longest && within(file.string(), folder)) {
                longest = folder.size();
                best = project;
            }
    }
    return best;
}

std::vector<fs::path> recent(const fs::path &state_dir, size_t most, const fs::path &without, size_t tries, bool *others) {
    std::vector<std::pair<int64_t, fs::path>> found;
    for (const auto &place : places(state_dir))
        if (const Stamp stamp = Stamp::of(place / "path"); stamp.exists) found.emplace_back(-stamp.mtime_ns, place / "path");
    std::sort(found.begin(), found.end());
    // Only as many as are wanted are read and looked for on the disk.
    std::vector<fs::path> out;
    std::error_code ec;
    for (const auto &[when, place] : found) {
        if (out.size() == most) break;
        if (!tries--) {
            if (others) *others = true;
            break;
        }
        const fs::path file = read(place);
        if (!file.empty() && file != without && std::find(out.begin(), out.end(), file) == out.end() && fs::is_regular_file(file, ec))
            out.push_back(file);
    }
    return out;
}

fs::path last(const fs::path &state_dir) {
    std::string text = read(state_dir / "last-project");
    while (text.ends_with("\n")) text.pop_back();
    return text;
}

std::vector<std::pair<fs::path, fs::path>> abandoned(const fs::path &state_dir) {
    std::vector<std::pair<fs::path, fs::path>> out;
    std::error_code ec;
    for (const auto &place : places(state_dir)) {
        const fs::path file = read(place / "path"), recovery = place / "recovery";
        if (!file.empty() && !fs::exists(file, ec) && fs::is_directory(recovery, ec) && !fs::is_empty(recovery, ec))
            out.emplace_back(recovery, file);
    }
    return out;
}

}  // namespace stc::project_file
