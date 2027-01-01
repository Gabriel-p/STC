#include "keymap.hpp"
#include "settings.hpp"
#include "io/disk.hpp"

#include <algorithm>
#include <fstream>
#include <iterator>
#include <sstream>
#include <utility>

namespace stc {
namespace {
constexpr unsigned kMods = GDK_CONTROL_MASK | GDK_SHIFT_MASK | GDK_MOD1_MASK | GDK_SUPER_MASK;

// Keys that every program has. They are built in: the file of defaults does not
// list them, though a line in settings-user.ini can still change one.
const std::pair<const char *, const char *> common[] = {
    {"new_file", "ctrl+n"},
    {"open_file", "ctrl+o"},
    {"save", "ctrl+s"},
    {"save_as", "ctrl+shift+s"},
    {"close_tab", "ctrl+w"},
    {"quit", "ctrl+q"},
    {"next_tab", "ctrl+tab, ctrl+page_down"},
    {"previous_tab", "ctrl+shift+tab, ctrl+page_up"},
    {"select_tab_1", "alt+1"},
    {"select_tab_2", "alt+2"},
    {"select_tab_3", "alt+3"},
    {"select_tab_4", "alt+4"},
    {"select_tab_5", "alt+5"},
    {"select_tab_6", "alt+6"},
    {"select_tab_7", "alt+7"},
    {"select_tab_8", "alt+8"},
    {"select_tab_9", "alt+9"},
    {"undo", "ctrl+z"},
    {"redo", "ctrl+shift+z, ctrl+y"},
    {"escape", "escape"},
    {"newline", "enter"},
    {"find", "ctrl+f"},
    {"replace", "ctrl+h"},
    {"find_next", "f3"},
    {"find_previous", "shift+f3"},
    {"open_menu", "f10"},
    {"zoom_in", "ctrl++, ctrl+=, ctrl+kp_add"},
    {"zoom_out", "ctrl+minus, ctrl+kp_subtract"},
    {"zoom_reset", "ctrl+0"},
};

// These follow Sublime Text on Linux, and its Origami package for panes.
// Without a command, the text heads the lines after it in settings-user.ini.
const std::pair<const char *, const char *> defaults[] = {
    {nullptr, "Files"},
    {"reopen_closed", "ctrl+shift+t"},
    {nullptr, "Tabs"},
    {"move_tab_left", "ctrl+shift+page_up"},
    {"move_tab_right", "ctrl+shift+page_down"},
    {nullptr, "Panes"},
    {"layout_single", "alt+shift+1"},
    {"layout_columns", "alt+shift+2"},
    {"layout_columns_3", "alt+shift+3"},
    {"layout_columns_4", "alt+shift+4"},
    {"layout_grid", "alt+shift+5"},
    {"layout_rows", "alt+shift+8"},
    {"layout_rows_3", "alt+shift+9"},
    // Origami's keys: Ctrl+K, then an arrow with no modifier to go to a pane,
    // Shift to carry the file, Alt to clone it, Ctrl to make a pane, Ctrl+Shift
    // to close one and Ctrl+Alt to make one and carry the file into it.
    {"travel_to_pane_left", "ctrl+k left"},
    {"travel_to_pane_right", "ctrl+k right"},
    {"travel_to_pane_up", "ctrl+k up"},
    {"travel_to_pane_down", "ctrl+k down"},
    {"carry_file_to_pane_left", "ctrl+k shift+left"},
    {"carry_file_to_pane_right", "ctrl+k shift+right"},
    {"carry_file_to_pane_up", "ctrl+k shift+up"},
    {"carry_file_to_pane_down", "ctrl+k shift+down"},
    {"clone_file_to_pane_left", "ctrl+k alt+left"},
    {"clone_file_to_pane_right", "ctrl+k alt+right"},
    {"clone_file_to_pane_up", "ctrl+k alt+up"},
    {"clone_file_to_pane_down", "ctrl+k alt+down"},
    {"create_pane_left", "ctrl+k ctrl+left"},
    {"create_pane_right", "ctrl+k ctrl+right"},
    {"create_pane_up", "ctrl+k ctrl+up"},
    {"create_pane_down", "ctrl+k ctrl+down"},
    {"destroy_pane_left", "ctrl+k ctrl+shift+left"},
    {"destroy_pane_right", "ctrl+k ctrl+shift+right"},
    {"destroy_pane_up", "ctrl+k ctrl+shift+up"},
    {"destroy_pane_down", "ctrl+k ctrl+shift+down"},
    {"create_pane_with_file_left", "ctrl+k ctrl+alt+left"},
    {"create_pane_with_file_right", "ctrl+k ctrl+alt+right"},
    {"create_pane_with_file_up", "ctrl+k ctrl+alt+up"},
    {"create_pane_with_file_down", "ctrl+k ctrl+alt+down"},
    {"focus_group_1", "ctrl+1"},
    {"focus_group_2", "ctrl+2"},
    {"focus_group_3", "ctrl+3"},
    {"move_to_group_1", "ctrl+shift+1"},
    {"move_to_group_2", "ctrl+shift+2"},
    {"move_to_group_3", "ctrl+shift+3"},
    {nullptr, "Editing"},
    {"undo_selection", "ctrl+u"},
    {"select_next", "ctrl+d"},
    {"skip_next", "ctrl+k ctrl+d"},
    {"select_all_matches", "alt+f3"},
    {"split_selection", "ctrl+shift+l"},
    {"add_caret_above", "ctrl+alt+up, alt+shift+up"},
    {"add_caret_below", "ctrl+alt+down, alt+shift+down"},
    {"toggle_comment", "ctrl+/, ctrl+4"},
    {"toggle_block_comment", "ctrl+shift+/, ctrl+shift+4"},
    {"duplicate", "ctrl+shift+d"},
    {"delete_line", "ctrl+shift+k"},
    {"move_line_up", "ctrl+shift+up"},
    {"move_line_down", "ctrl+shift+down"},
    {"select_line", "ctrl+l"},
    {"join_lines", "ctrl+j"},
    {"apply_hard_wrap", "alt+q"},
    {"indent", "ctrl+]"},
    {"unindent", "ctrl+["},
    {"insert_line_after", "ctrl+enter"},
    {"insert_line_before", "ctrl+shift+enter"},
    {"upper_case", "ctrl+k ctrl+u"},
    {"lower_case", "ctrl+k ctrl+l"},
    {"insert_breakpoint", "ctrl+shift+b"},
    {"expand_selection", "ctrl+shift+a"},
    {"shrink_selection", "ctrl+alt+shift+a"},
    {"paste_and_indent", "ctrl+shift+v"},
    {"paste_from_history", "ctrl+k ctrl+v"},
    {nullptr, "Folding"},
    {"fold", "ctrl+shift+[, ctrl+k ctrl+h"},
    {"unfold", "ctrl+shift+], ctrl+k ctrl+e"},
    {"fold_all", "ctrl+k ctrl+1"},
    {"unfold_all", "ctrl+k ctrl+j, ctrl+k ctrl+0"},
    {nullptr, "Changes"},
    {"toggle_inline_diff", "ctrl+k ctrl+/"},
    {"revert_hunk", "ctrl+k ctrl+z"},
    {"blame_line", "ctrl+k ctrl+g"},
    {nullptr, "Finding and going to places"},
    {"find_under", "ctrl+f3"},
    {"goto_line", "ctrl+g"},
    {"goto_anything", "ctrl+p"},
    {"goto_symbol", "ctrl+r"},
    {"goto_project_symbol", "ctrl+shift+r"},
    {"find_in_files", "ctrl+shift+f"},
    {"next_result", "f6"},
    {"previous_result", "shift+f6"},
    {"jump_back", "alt+-"},
    {"jump_forward", "alt+shift+-"},
    {"toggle_bookmark", "ctrl+f2"},
    {"next_bookmark", "f2"},
    {"previous_bookmark", "shift+f2"},
    {"select_bookmarks", "alt+shift+f2"},
    {"clear_bookmarks", "ctrl+shift+f2"},
    {nullptr, "Spelling"},
    {"next_misspelled", "ctrl+f6"},
    {"previous_misspelled", "ctrl+shift+f6"},
    {nullptr, "The window"},
    {"toggle_sidebar", "ctrl+k ctrl+b"},
    {"command_palette", "ctrl+shift+p"},
    {"show_terminal", "ctrl+t, ctrl+`, ctrl+dead_grave"},
    {"toggle_wrap", "alt+z, super+shift+w"},
    {nullptr, "Python"},
    {"python_run", "f5, ctrl+f5"},
    {"python_repl", "f4, ctrl+f4"},
    {"run_cell", "f9"},
    {"run_cell_advance", "shift+f9"},
    {"complete", "ctrl+space"},
    {"copilot_suggest", "alt+enter"},
    {"show_signature", "ctrl+shift+space"},
    {"show_hover", "ctrl+k ctrl+i"},
    {"goto_definition", "f12"},
    {"find_references", "shift+f12"},
    {"show_problems", "f8"},
    {"next_problem", "shift+f8"},
    {"quick_fix", "ctrl+."},
    {"format_file", "ctrl+k ctrl+f"},
    {nullptr, "LaTeX"},
    {"build", "ctrl+b, f7"},
    {"cancel_build", "ctrl+break, ctrl+pause, ctrl+alt+c"},
    {"forward_search", "ctrl+alt+j"},
    {"add_citation", "ctrl+k ctrl+c"},
};

std::string lower(std::string s) {
    for (auto &c : s) c = g_ascii_tolower(c);
    return s;
}

std::string trim(const std::string &s) {
    const auto a = s.find_first_not_of(" \t");
    if (a == s.npos) return {};
    return s.substr(a, s.find_last_not_of(" \t") - a + 1);
}

guint normalize(guint key) {
    key = gdk_keyval_to_lower(key);
    if (key == GDK_KEY_ISO_Left_Tab) return GDK_KEY_Tab;
    if (key == GDK_KEY_KP_Enter) return GDK_KEY_Return;
    return key;
}

guint key_named(const std::string &token) {
    static const std::pair<const char *, const char *> names[] = {
        {"enter", "Return"}, {"return", "Return"}, {"escape", "Escape"}, {"esc", "Escape"},
        {"tab", "Tab"}, {"space", "space"}, {"backspace", "BackSpace"}, {"delete", "Delete"},
        {"insert", "Insert"}, {"home", "Home"}, {"end", "End"}, {"pageup", "Page_Up"},
        {"page_up", "Page_Up"}, {"pagedown", "Page_Down"}, {"page_down", "Page_Down"},
        {"up", "Up"}, {"down", "Down"}, {"left", "Left"}, {"right", "Right"},
        {"plus", "plus"}, {"minus", "minus"}, {"kp_add", "KP_Add"},
        {"kp_subtract", "KP_Subtract"}, {"comma", "comma"}, {"period", "period"},
        {"break", "Break"}, {"pause", "Pause"},
    };
    const auto t = lower(token);
    for (const auto &[name, key] : names)
        if (t == name) return normalize(gdk_keyval_from_name(key));
    if (t.size() == 1) return normalize(gdk_unicode_to_keyval(static_cast<unsigned char>(t[0])));
    if (t.size() <= 3 && t[0] == 'f' && std::all_of(t.begin() + 1, t.end(), [](char c) { return g_ascii_isdigit(c); }))
        return gdk_keyval_from_name(("F" + t.substr(1)).c_str());
    const guint key = gdk_keyval_from_name(token.c_str());
    return key == GDK_KEY_VoidSymbol ? 0 : normalize(key);
}

constexpr const char *intro = R"(# The keys of the commands that have any: one or more sequences, separated by
# commas. The chords of a sequence are separated by spaces: ctrl+k ctrl+d.
# The keys that every program has, such as Ctrl+S and Ctrl+Z, are not listed.
# In settings-user.ini a line with nothing after the = takes a command's keys away.
# Commands not listed here can be given keys too. Their names are in
# docs/CONFIGURATION.md and, with what they do, in the Command Palette.
)";
}  // namespace

// Until 0.7.1 [keys] in settings.ini opened with an explanation, and before
// that with two examples that described what the keys did anyway.
const char *const Keymap::off_when_commented = "# A line that is commented out or has no keys leaves its command without keys.";

bool Keymap::old_example(const std::string &line) {
    return line == "# toggle_comment = ctrl+/, ctrl+4" || line == "# toggle_wrap = alt+z, super+shift+w";
}

bool Keymap::old_intro(const std::string &line) {
    static const char *const lines[] = {
        off_when_commented,
        "# Each line maps a command to one or more key sequences, separated by commas.",
        "# A sequence of chords is written with spaces, for example ctrl+k ctrl+d.",
        "# An empty value removes the default binding. Run \"Command Palette\" (Ctrl+Shift+P)",
        "# to see command names and their current keys.",
    };
    return std::any_of(std::begin(lines), std::end(lines), [&](const char *l) { return line == l; });
}

bool Keymap::old_default(const std::string &command, const std::string &keys) {
    return command == "zoom_in" && keys == "ctrl+=, ctrl+plus, ctrl+kp_add";
}

bool Keymap::retired(const std::string &command) {
    return command == "new_python_file" || command == "toggle_menu" || command == "theme_dark" || command == "theme_light";
}

std::string Keymap::template_text(bool with_common) {
    std::string out = std::string("[keys]\n") + intro;
    if (with_common)
        for (const auto &[command, spec] : common) out += std::string(command) + "=" + spec + "\n";
    for (const auto &[command, spec] : defaults) out += command ? std::string(command) + "=" + spec + "\n" : std::string("\n# ") + spec + "\n";
    return out;
}

bool Keymap::bind(const std::string &command, const std::string &spec) {
    std::stringstream alternatives(spec);
    std::string sequence;
    bool ok = true;
    while (std::getline(alternatives, sequence, ',')) {
        sequence = trim(sequence);
        if (sequence.empty()) continue;
        Binding binding{{}, command, lower(sequence), 0};
        std::stringstream chords(sequence);
        std::string chord;
        while (chords >> chord) {
            Chord c;
            std::string token;
            size_t start = 0;
            while (start <= chord.size()) {
                size_t plus = chord.find('+', start);
                if (plus == start && plus + 1 == chord.size()) plus = chord.npos;  // "ctrl++"
                token = chord.substr(start, plus == chord.npos ? chord.npos : plus - start);
                const auto t = lower(token);
                if (plus == chord.npos) {
                    c.key = key_named(token);
                    break;
                }
                if (t == "ctrl" || t == "control") c.mods |= GDK_CONTROL_MASK;
                else if (t == "shift") c.mods |= GDK_SHIFT_MASK;
                else if (t == "alt") c.mods |= GDK_MOD1_MASK;
                else if (t == "super") c.mods |= GDK_SUPER_MASK;
                else ok = false;
                start = plus + 1;
            }
            if (!c.key) ok = false;
            binding.keys.push_back(c);
        }
        if (ok && !binding.keys.empty()) bindings.push_back(std::move(binding));
    }
    return ok;
}

std::string Keymap::move_into_settings(const std::filesystem::path &config_dir) {
    namespace fs = std::filesystem;
    const fs::path old = config_dir / "keymap.ini", file = config_dir / "settings-user.ini";
    std::error_code ec;
    if (!fs::exists(old, ec)) return {};
    auto read = [](const fs::path &p, std::string &out) {
        std::ifstream in(p, std::ios::binary);
        if (!in) return false;
        out.assign(std::istreambuf_iterator<char>(in), {});
        return !in.bad();
    };
    std::string keys, text;
    const bool have = fs::exists(file, ec);
    if (!read(old, keys) || (have && !read(file, text)))
        return "The key bindings in keymap.ini could not be moved into settings-user.ini, so they are not used.";
    if (!have) text = Settings::user_text();

    // The [keys] section already in settings-user.ini wins over the old file.
    std::vector<std::string> names;
    GKeyFile *now = g_key_file_new();
    if (g_key_file_load_from_data(now, text.data(), text.size(), G_KEY_FILE_NONE, nullptr))
        if (char **list = g_key_file_get_keys(now, "keys", nullptr, nullptr)) {
            for (char **n = list; *n; ++n) names.push_back(*n);
            g_strfreev(list);
        }
    g_key_file_free(now);

    std::string moved, line;
    std::istringstream lines(keys);
    for (bool inside = false; std::getline(lines, line);) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const std::string t = trim(line);
        if (!t.empty() && t[0] == '[') {
            inside = t == "[keys]";
            continue;
        }
        if (!inside) continue;
        const std::string name = trim(t.substr(0, t.find('=')));
        if (old_example(t) || retired(name) || std::find(names.begin(), names.end(), name) != names.end()) continue;
        moved += line + "\n";
    }
    while (moved.ends_with("\n\n")) moved.pop_back();
    if (moved == "\n") moved.clear();

    if (!moved.empty() || !have) {
        // One past the line that opens the section.
        size_t at = std::string::npos;
        for (size_t from = 0; from < text.size() && at == std::string::npos;) {
            const size_t end = std::min(text.find('\n', from), text.size());
            std::string head = text.substr(from, end - from);
            if (!head.empty() && head.back() == '\r') head.pop_back();
            from = std::min(end + 1, text.size());
            if (trim(head) == "[keys]") at = from;
            if (end == text.size()) break;
        }
        if (at != std::string::npos) {
            // After the comments that open the section, before its first key.
            while (at < text.size() && text[at] == '#') {
                const size_t end = text.find('\n', at);
                at = end == std::string::npos ? text.size() : end + 1;
            }
            if (at && text[at - 1] != '\n') moved.insert(0, "\n");
            text.insert(at, moved);
        } else {
            if (!text.empty()) text += text.back() == '\n' ? "\n" : "\n\n";
            text += "[keys]\n" + moved;
        }
        SaveJob job;
        job.target = file;
        job.bytes = text;
        job.expected = Stamp::of(file);
        job.break_links = true;
        job.run();
        if (job.status != SaveJob::Ok)
            return "The key bindings in keymap.ini could not be moved into settings-user.ini, so they are not used: " +
                   (job.error.empty() ? "settings-user.ini changed meanwhile." : job.error);
    }
    fs::path kept = config_dir / "keymap.ini.bak";
    for (int i = 2; fs::exists(kept, ec); ++i) kept = config_dir / ("keymap.ini.bak" + std::to_string(i));
    fs::rename(old, kept, ec);
    return "Key bindings now live in settings-user.ini, under [keys]. The old keymap.ini is kept as " +
           kept.filename().string() + ".";
}

std::vector<IniProblem> Keymap::load(const std::vector<IniLine> &lines, const std::function<bool(const std::string &)> &exists) {
    bindings.clear();
    pending.clear();
    for (const auto &[command, spec] : common) bind(command, spec);
    for (const auto &[command, spec] : defaults)
        if (command) bind(command, spec);
    std::vector<Binding> standard = std::exchange(bindings, {});
    std::vector<IniProblem> problems;
    for (size_t i = 0; i < lines.size(); ++i) {
        const IniLine &line = lines[i];
        if (line.section != "keys" || line.comment || line.key.empty()) continue;
        if (!exists(line.key)) {
            problems.push_back({i, "There is no command " + line.key});
            continue;
        }
        std::vector<Binding> before = bindings;
        std::erase_if(bindings, [&](const Binding &b) { return b.command == line.key; });
        if (bind(line.key, line.value)) {
            for (auto &b : bindings)
                if (b.command == line.key) b.line = i;
            std::erase_if(standard, [&](const Binding &b) { return b.command == line.key; });
            continue;
        }
        // A typo must not leave the command without keys.
        bindings = std::move(before);
        problems.push_back({i, line.key + " has keys STC does not know: " + line.value});
    }
    // Yours come first: a default that wants the same keys goes.
    for (size_t i = 0; i < bindings.size(); ++i) {
        const Binding &mine = bindings[i];
        for (size_t j = 0; j < i; ++j) {
            const Binding &other = bindings[j];
            if (other.command == mine.command || !overlap(mine, other)) continue;
            const Binding &wins = mine.keys.size() < other.keys.size() ? mine : other, &loses = &wins == &mine ? other : mine;
            problems.push_back({std::max(mine.line, other.line),
                                loses.text + " never runs " + loses.command + ": " + (wins.keys.size() == loses.keys.size() ? "it" : wins.text) +
                                    " runs " + wins.command + ", on line " + std::to_string(wins.line + 1), true});
        }
        std::vector<std::string> robbed;
        std::erase_if(standard, [&](const Binding &b) {
            if (!overlap(mine, b)) return false;
            if (std::find(robbed.begin(), robbed.end(), b.command) == robbed.end()) robbed.push_back(b.command);
            return true;
        });
        if (robbed.empty()) continue;
        const std::string text = robbed.size() == 1
            ? " was a key of " + robbed[0] + ", which loses it. To settle this, give " + robbed[0] + " other keys or none"
            : " was in the keys of " + robbed[0] + " and " + (robbed.size() == 2 ? robbed[1] : std::to_string(robbed.size() - 1) + " other commands") +
                  ", which lose them. To settle this, give them other keys or none";
        problems.push_back({mine.line, mine.text + text, true});
    }
    bindings.insert(bindings.end(), standard.begin(), standard.end());
    return problems;
}

bool Keymap::overlap(const Binding &a, const Binding &b) {
    const size_t n = std::min(a.keys.size(), b.keys.size());
    for (size_t i = 0; i < n; ++i)
        if (a.keys[i].key != b.keys[i].key || a.keys[i].mods != b.keys[i].mods) return false;
    return true;
}

Keymap::Result Keymap::feed(const GdkEventKey *event, std::string &command) {
    if (event->is_modifier) return None;
    GdkKeymap *map = gdk_keymap_get_for_display(gdk_window_get_display(event->window));
    GdkModifierType state = static_cast<GdkModifierType>(event->state);
    gdk_keymap_add_virtual_modifiers(map, &state);
    Press press;
    press.mods = state & kMods;
    press.key = normalize(event->keyval);
    guint base = 0;
    if (gdk_keymap_translate_keyboard_state(map, event->hardware_keycode, GdkModifierType(0),
                                            event->group, &base, nullptr, nullptr, nullptr))
        press.base = normalize(base);
    std::vector<Press> sequence = pending;
    sequence.push_back(press);
    const Binding *exact = nullptr;
    bool prefix = false;
    // Where a sign such as + takes Shift, that Shift belongs to the sign, unless
    // a binding asks for it.
    for (const bool lenient : {false, true}) {
        if (exact || prefix) break;
        for (const auto &b : bindings) {
            if (b.keys.size() < sequence.size()) continue;
            bool match = true;
            for (size_t i = 0; i < sequence.size() && match; ++i) {
                const auto &c = b.keys[i];
                const auto &p = sequence[i];
                match = c.mods == p.mods ? c.key == p.key || c.key == p.base
                                         : lenient && c.key == p.key && p.key != p.base && c.mods == (p.mods & ~GDK_SHIFT_MASK) &&
                                               gdk_keyval_to_unicode(p.key) > ' ';
            }
            if (!match) continue;
            if (b.keys.size() == sequence.size()) {
                if (!exact) exact = &b;
            } else {
                prefix = true;
            }
        }
    }
    const bool waiting = !pending.empty();
    if (exact) {
        pending.clear();
        command = exact->command;
        return Run;
    }
    if (prefix) {
        pending = std::move(sequence);
        return Prefix;
    }
    pending.clear();
    return waiting ? Prefix : None;  // Swallow an unmatched second chord.
}

std::string Keymap::alone(const GdkEventKey *event) {
    pending.clear();
    std::string command;
    const Result result = feed(event, command);
    pending.clear();
    return result == Run ? command : std::string();
}

std::string Keymap::label(const std::string &command) const {
    for (const auto &b : bindings) {
        if (b.command != command) continue;
        std::string text;
        for (const auto &c : b.keys) {
            char *part = gtk_accelerator_get_label(c.key, static_cast<GdkModifierType>(c.mods));
            if (!text.empty()) text += " ";
            text += part;
            g_free(part);
        }
        return text;
    }
    return {};
}

}  // namespace stc
