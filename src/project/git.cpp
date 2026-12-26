#include "project/git.hpp"
#include "tools/spawn.hpp"

#include <algorithm>
#include <fstream>
#include <set>

namespace fs = std::filesystem;

namespace stc::git {

fs::path top_of(fs::path folder) {
    std::error_code ec;
    for (;; folder = folder.parent_path()) {
        if (folder.empty()) return {};
        if (fs::exists(folder / ".git", ec)) return folder;
        if (!folder.has_relative_path()) return {};
    }
}

fs::path folder_of(const fs::path &top) {
    std::error_code ec;
    const fs::path here = top / ".git";
    if (!fs::is_regular_file(here, ec)) return here;
    std::ifstream in(here);
    std::string line;
    std::getline(in, line);
    if (!line.starts_with("gitdir: ")) return here;
    return (top / line.substr(8)).lexically_normal();  // An absolute one replaces top.
}

Status head(const fs::path &folder) {
    Status out;
    out.top = top_of(folder);
    if (out.top.empty()) return out;
    std::ifstream in(folder_of(out.top) / "HEAD");
    std::string line;
    std::getline(in, line);
    constexpr std::string_view branch = "ref: refs/heads/";
    if (line.starts_with(branch)) {
        out.branch = line.substr(branch.size());
        if (out.branch == ".invalid") out.branch.clear();  // With reftable, HEAD is elsewhere.
    } else if (line.size() >= 40 && line.find_first_not_of("0123456789abcdef") == std::string::npos) {
        out.branch = line.substr(0, 7);
        out.detached = true;
    }
    return out;
}

std::string run(const fs::path &folder, std::vector<std::string> args, int timeout_ms, std::string &error) {
    static const fs::path program = find_on_path("git");
    if (program.empty()) {
        error = "git is not installed.";
        return {};
    }
    SpawnOptions o;
    o.argv = {program.string(), "-c", "core.fsmonitor=false"};
    o.argv.insert(o.argv.end(), args.begin(), args.end());
    o.env = {{"GIT_OPTIONAL_LOCKS", "0"}, {"GIT_TERMINAL_PROMPT", "0"}};
    o.unset = {"GIT_DIR", "GIT_WORK_TREE", "GIT_INDEX_FILE"};
    o.cwd = folder.string();
    return run_captured(o, timeout_ms, error);
}

Status parse_status(std::string_view text) {
    constexpr size_t most = 50000;
    Status out;
    std::string commit;
    // What is left of a line after some fields. Only the path can have spaces.
    auto after = [](std::string_view line, int fields) {
        while (fields-- && !line.empty()) line.remove_prefix(std::min(line.find(' '), line.size() - 1) + 1);
        return std::string(line);
    };
    while (!text.empty()) {
        const size_t end = std::min(text.find('\0'), text.size());
        const std::string_view line = text.substr(0, end);
        text.remove_prefix(std::min(end + 1, text.size()));
        if (line.starts_with("# branch.oid ")) commit = line.substr(13);
        else if (line.starts_with("# branch.head ")) out.branch = line.substr(14);
        if (line.size() < 4 || line[0] == '#' || line[0] == '!') continue;
        ++out.changes;
        const char kind = line[0] == 'u' ? '!' : line[0] == '?' || line[2] == 'A' ? 'N' : 'M';
        if (out.files.size() < most) out.files.emplace_back(after(line, line[0] == '1' ? 8 : line[0] == '2' ? 9 : line[0] == 'u' ? 10 : 1), kind);
        if (line[0] == '2') text.remove_prefix(std::min(text.find('\0'), text.size() - 1) + (text.empty() ? 0 : 1));  // Its former name.
    }
    if (out.branch == "(detached)") {
        out.detached = true;
        out.branch = commit.substr(0, 7);
    }
    std::sort(out.files.begin(), out.files.end());
    out.counted = true;
    return out;
}

Status status(const fs::path &folder) {
    Status none;
    std::error_code ec;
    const fs::path here = fs::canonical(folder, ec);
    if (ec || top_of(here).empty()) return none;
    std::string error;
    // Settings of the repository itself, as "local<tab>filter.NAME.clean".
    const std::string listed = run(here, {"config", "--list", "--show-scope", "--name-only"}, 5000, error);
    std::vector<std::string> args;
    std::set<std::string> filters;
    bool safe = error.empty();
    for (size_t at = 0; at < listed.size();) {
        const size_t end = std::min(listed.find('\n', at), listed.size());
        const std::string_view line = std::string_view(listed).substr(at, end - at);
        at = end + 1;
        const size_t tab = line.find('\t');
        if (tab == std::string_view::npos || line.starts_with("global") || line.starts_with("system") || line.starts_with("command")) continue;
        const std::string_view name = line.substr(tab + 1);
        if (!name.starts_with("filter.")) continue;
        if (name.find('=') != std::string_view::npos) safe = false;
        else filters.insert(std::string(name.substr(0, name.rfind('.'))));
    }
    for (const auto &f : filters)
        for (const char *off : {".clean=", ".process=", ".required=false"}) args.insert(args.end(), {"-c", f + off});
    if (!safe) return none;
    args.insert(args.end(), {"status", "--porcelain=v2", "--branch", "-z", "--ignore-submodules=dirty"});
    const std::string text = run(here, std::move(args), 10000, error);
    Status out = parse_status(text);
    if (!error.empty()) {
        // Too large to look through in time, or not readable: the branch may do.
        const std::string head = run(here, {"symbolic-ref", "--short", "-q", "HEAD"}, 2000, error);
        out = {};
        out.branch = head.substr(0, head.find('\n'));
    }
    if (out.branch.empty()) return none;
    out.top = top_of(here);
    return out;
}

}  // namespace stc::git
