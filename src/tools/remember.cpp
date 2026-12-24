#include "tools/remember.hpp"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <ctime>
#include <system_error>
#include <unordered_set>

namespace fs = std::filesystem;

namespace stc {
namespace {
constexpr size_t kKept = 5000, kLongest = 1000;
constexpr off_t kRead = 2 << 20;  // Of the end of a history.

// The end of a file, from the start of a line. Only of regular files: a pipe would wait.
std::string tail(const fs::path &path) {
    std::string out;
    if (path.empty()) return out;
    const int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NONBLOCK);
    if (fd < 0) return out;
    struct stat st {};
    if (fstat(fd, &st) == 0 && S_ISREG(st.st_mode)) {
        const off_t from = std::max<off_t>(0, st.st_size - kRead);
        out.resize(static_cast<size_t>(st.st_size - from));
        size_t have = 0;
        while (have < out.size()) {
            const ssize_t n = pread(fd, out.data() + have, out.size() - have, from + static_cast<off_t>(have));
            if (n <= 0) break;
            have += static_cast<size_t>(n);
        }
        out.resize(have);
        if (from) out.erase(0, std::min(out.find('\n'), out.size() - 1) + 1);
    }
    close(fd);
    return out;
}

std::vector<std::string_view> lines_of(std::string_view text) {
    std::vector<std::string_view> out;
    while (!text.empty()) {
        const size_t end = text.find('\n');
        out.push_back(text.substr(0, end));
        text.remove_prefix(end == std::string_view::npos ? text.size() : end + 1);
    }
    return out;
}

bool digits(std::string_view s) {
    return !s.empty() && std::all_of(s.begin(), s.end(), [](char c) { return c >= '0' && c <= '9'; });
}
}  // namespace

bool CommandMemory::worth_keeping(std::string_view c) {
    if (c.size() < 2 || c.size() > kLongest || c.front() == ' ' || c.front() == '#') return false;
    char quote = 0;
    bool escaped = false;
    for (const char ch : c) {
        if (static_cast<unsigned char>(ch) < 0x20 || ch == 0x7f) return false;
        if (escaped) escaped = false;
        else if (ch == '\\' && quote != '\'') escaped = true;
        else if (quote) quote = ch == quote ? char(0) : quote;
        else if (ch == '\'' || ch == '"' || ch == '`') quote = ch;
    }
    // The first line of several, or the last of them.
    if (quote || escaped || c.find("<<") != std::string_view::npos) return false;
    c = c.substr(0, c.find_last_not_of(' ') + 1);
    if (c.empty()) return false;
    for (const std::string_view end : {"|", "&&", "{", "("})
        if (c.ends_with(end)) return false;
    const std::string_view last = c.substr(c.rfind(' ') + 1);
    if (last == "do" || last == "then" || last == "else") return false;
    for (const std::string_view part : {"done", "fi", "esac", "else", "then", "do"})
        if (c == part) return false;
    return true;
}

std::vector<std::string> CommandMemory::read_history(const std::string &text) {
    std::vector<std::string> out;
    bool goes_on = false;
    for (std::string_view line : lines_of(text)) {
        // zsh ends the lines of a longer command with a backslash: none of them is one by itself.
        const bool part = goes_on;
        goes_on = line.ends_with('\\');
        if (part || goes_on) continue;
        if (line.starts_with('#') && digits(line.substr(1))) continue;  // bash's times.
        // ": 1700000000:0;command" of zsh's extended history.
        if (line.starts_with(": ")) {
            const size_t colon = line.find(':', 2), semi = line.find(';');
            if (colon != std::string_view::npos && semi != std::string_view::npos && colon < semi && digits(line.substr(2, colon - 2)) &&
                digits(line.substr(colon + 1, semi - colon - 1)))
                line.remove_prefix(semi + 1);
        }
        std::string command;
        command.reserve(line.size());
        // zsh writes some bytes as 0x83 and the byte with one bit changed.
        for (size_t i = 0; i < line.size(); ++i)
            if (static_cast<unsigned char>(line[i]) == 0x83 && i + 1 < line.size()) command += static_cast<char>(line[++i] ^ 32);
            else command += line[i];
        while (command.ends_with(' ')) command.pop_back();
        if (worth_keeping(command)) out.push_back(std::move(command));
    }
    return out;
}

void CommandMemory::load(const fs::path &own, const fs::path &shell_history) {
    file = own;
    all.clear();
    std::vector<std::string> theirs = read_history(tail(shell_history));
    if (theirs.size() > 2 * kKept) theirs.erase(theirs.begin(), theirs.end() - 2 * kKept);
    for (std::string &c : theirs) all.push_back({std::move(c), "", false});
    const std::string text = tail(own);
    const auto lines = lines_of(text);
    for (const std::string_view line : lines) {
        const size_t one = line.find('\t'), two = one == std::string_view::npos ? one : line.find('\t', one + 1);
        if (two == std::string_view::npos || !worth_keeping(line.substr(two + 1))) continue;
        all.push_back({std::string(line.substr(two + 1)), std::string(line.substr(one + 1, two - one - 1)), true});
    }
    if (lines.size() <= 2 * kKept) return;
    // The older half goes, through a new file beside this one.
    std::string kept;
    for (size_t i = lines.size() - kKept; i < lines.size(); ++i) kept.append(lines[i]) += '\n';
    const fs::path next = own.string() + ".new";
    const int fd = open(next.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd < 0) return;
    const bool written = write(fd, kept.data(), kept.size()) == static_cast<ssize_t>(kept.size());
    std::error_code ec;
    if (close(fd) == 0 && written) fs::rename(next, own, ec);
    else fs::remove(next, ec);
}

void CommandMemory::add(const std::string &command, const std::string &folder) {
    if (!worth_keeping(command)) return;
    // Again right after itself: nothing new.
    if (!all.empty() && all.back().own && all.back().text == command && all.back().folder == folder) return;
    all.push_back({command, folder, true});
    if (file.empty() || folder.find_first_of("\t\n") != std::string::npos) return;
    // One write at the end of the file, so that several windows can do so.
    const std::string line = std::to_string(std::time(nullptr)) + "\t" + folder + "\t" + command + "\n";
    std::error_code ec;
    fs::create_directories(file.parent_path(), ec);
    const int fd = open(file.c_str(), O_WRONLY | O_APPEND | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (fd < 0) return;
    if (write(fd, line.data(), line.size()) < 0) std::perror("stc: terminal commands");
    close(fd);
}

bool CommandMemory::forget() {
    std::erase_if(all, [](const Entry &e) { return e.own; });
    std::error_code ec;
    fs::remove(file, ec);
    return !ec;
}

std::string CommandMemory::suggest(std::string_view begin, const std::string &folder, const std::function<bool(const std::string &)> &usable) const {
    if (begin.find_first_not_of(' ') != 0) return {};
    std::unordered_set<std::string_view> refused;
    for (const bool here : {true, false})
        for (auto e = all.rbegin(); e != all.rend(); ++e) {
            if (e->text.size() <= begin.size() || !e->text.starts_with(begin) || (here && e->folder != folder)) continue;
            if (!usable) return e->text;
            if (refused.count(e->text)) continue;
            if (usable(e->text)) return e->text;
            refused.insert(e->text);
        }
    return {};
}

}  // namespace stc
