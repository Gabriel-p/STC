#pragma once

#include "app/settings.hpp"

#include <filesystem>
#include <functional>
#include <string>
#include <vector>
#include <gtk/gtk.h>

namespace stc {

// Key bindings: built-in defaults overridden by the [keys] section of
// settings-user.ini, written as `command = ctrl+k ctrl+d, alt+f3`.
class Keymap {
public:
    enum Result { None, Prefix, Run };

    // Takes the keys from the lines of settings-user.ini and returns what is wrong
    // with them; those commands keep their keys. exists: whether there is such a command.
    std::vector<IniProblem> load(const std::vector<IniLine> &lines, const std::function<bool(const std::string &)> &exists);
    Result feed(const GdkEventKey *event, std::string &command);
    // The command that has this one chord, whatever came before it. Empty if none.
    std::string alone(const GdkEventKey *event);
    bool waiting() const { return !pending.empty(); }  // Inside a chord such as ctrl+k.
    std::string label(const std::string &command) const;
    // The [keys] section of the defaults; with_common: also with the keys that every
    // program has, which files up to 0.7.4 listed.
    static std::string template_text(bool with_common = false);
    // Lines of [keys] in the settings.ini of 0.7.1 or before.
    static const char *const off_when_commented;
    static bool old_example(const std::string &line);
    static bool old_intro(const std::string &line);
    static bool old_default(const std::string &command, const std::string &keys);  // Of 0.7.1 or before.
    static bool retired(const std::string &command);  // A command that is gone.
    // Up to 0.6.5 the keys had a file of their own, keymap.ini. Moves its lines
    // into settings-user.ini and renames it. Returns what to tell the user, if anything.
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
        std::string command, text;  // The keys as they are written.
        size_t line = 0;            // Of the user's file.
    };
    // Whether both begin with the same keys as far as the shorter one goes: it
    // runs its command, and the longer one is never reached.
    static bool overlap(const Binding &a, const Binding &b);
    std::vector<Binding> bindings;
    std::vector<Press> pending;

    bool bind(const std::string &command, const std::string &spec);
};

}  // namespace stc
