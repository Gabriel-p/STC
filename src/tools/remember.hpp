#pragma once

#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace stc {

// The commands typed in terminals, to suggest the rest of one that begins like
// an earlier one. STC keeps its own in a file, one per line with the time and
// the folder, and reads the history of the user's shell besides.
class CommandMemory {
public:
    // Reads both. Without a shell history, that is empty.
    void load(const std::filesystem::path &own, const std::filesystem::path &shell_history);
    // Keeps it here and in the file, if it is one to keep.
    void add(const std::string &command, const std::string &folder);
    // Forgets STC's own, also on disk. False if the file is still there.
    bool forget();
    // The last command that goes on after `begin`, first of those typed in the
    // folder. Empty when there is none. `usable` may refuse one.
    std::string suggest(std::string_view begin, const std::string &folder,
                        const std::function<bool(const std::string &)> &usable = {}) const;
    size_t size() const { return all.size(); }

    // One line that is whole: with a space before it, it is private, as in shells.
    static bool worth_keeping(std::string_view command);
    // The commands in the text of a history file of bash or zsh.
    static std::vector<std::string> read_history(const std::string &text);

private:
    struct Entry {
        std::string text, folder;
        bool own = false;
    };
    std::vector<Entry> all;  // The last is the newest.
    std::filesystem::path file;
};

}  // namespace stc
