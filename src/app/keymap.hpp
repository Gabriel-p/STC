#pragma once

#include <filesystem>
#include <string>
#include <vector>
#include <gtk/gtk.h>

namespace stc {

// Key bindings: built-in defaults overridden by the [keys] section of
// settings.ini, written as `command = ctrl+k ctrl+d, alt+f3`.
class Keymap {
public:
    enum Result { None, Prefix, Run };

    void load(const std::filesystem::path &settings);
    Result feed(const GdkEventKey *event, std::string &command);
    void reset() { pending.clear(); }
    bool waiting() const { return !pending.empty(); }  // Inside a chord such as ctrl+k.
    std::string label(const std::string &command) const;
    const std::string &error() const { return problem; }
    static std::string template_text();  // The [keys] section of a new settings.ini.
    // The text of a settings.ini with a line in [keys] for every command that has
    // default keys. `added` is the number of lines it did not have.
    static std::string with_every_command(const std::string &text, int &added);
    // Up to 0.6.5 the keys had a file of their own, keymap.ini. Moves its lines
    // into settings.ini and renames it. Returns what to tell the user, if anything.
    static std::string move_into_settings(const std::filesystem::path &config_dir);

private:
    struct Chord {
        guint key = 0;
        unsigned mods = 0;
    };
    struct Press {
        guint key = 0, base = 0;
        unsigned mods = 0;
    };
    struct Binding {
        std::vector<Chord> keys;
        std::string command;
    };
    std::vector<Binding> bindings;
    std::vector<Press> pending;
    std::string problem;

    bool bind(const std::string &command, const std::string &spec);
};

}  // namespace stc
