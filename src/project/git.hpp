#pragma once

#include <cstddef>
#include <filesystem>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace stc::git {

// The folder at or above `folder` that holds .git, or empty.
std::filesystem::path top_of(std::filesystem::path folder);

// Where the repository at `top` keeps its files: .git, or what a file of that
// name points to, in worktrees and submodules.
std::filesystem::path folder_of(const std::filesystem::path &top);

// Any thread: runs git in a folder and returns its output. Never takes locks,
// asks for a password or starts the programs a repository names for watching files.
std::string run(const std::filesystem::path &folder, std::vector<std::string> args, int timeout_ms, std::string &error);

struct Status {
    std::filesystem::path top;  // Empty outside a repository.
    std::string branch;         // Or the start of a commit's name, when no branch is checked out.
    bool detached = false;
    bool counted = false;
    size_t changes = 0;  // Files that differ from the last commit, new ones included.
    // Those files, sorted, from the top folder: M for changed, N for new and !
    // for a conflict. A folder of new files is one entry that ends in a slash.
    std::vector<std::pair<std::string, char>> files;
    bool operator==(const Status &) const = default;
};

// The repository and branch of a folder, from the files of git alone: at once,
// where asking git takes some hundredths of a second. No branch if they are
// kept in a way that this does not read.
Status head(const std::filesystem::path &folder);

// Any thread. A repository may name programs that convert files as git compares
// them. Those are not run, since opening a file must not run what came with it.
Status status(const std::filesystem::path &folder);
Status parse_status(std::string_view porcelain);  // Of git status --porcelain=v2 --branch -z.

}  // namespace stc::git
