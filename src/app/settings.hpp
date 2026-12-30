#pragma once

#include "editor/editor.hpp"

#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace stc {

// A line of settings-user.ini.
struct IniLine {
    std::string text, section, key, value;  // Also of a commented-out setting.
    bool head = false, comment = false, blank = false;
};
struct IniProblem {
    size_t line = 0;  // Counted from 0.
    std::string text;
    bool warning = false;  // The line is in force all the same.
};
std::vector<IniLine> ini_lines(const std::string &text);

struct Values {
    Look look;
    int tab_size = 4;
    bool spaces = true, detect = true, auto_indent = true, wrap = false, minimap = true;
    bool trim = false, final_newline = false;
    bool auto_match = true, match_brackets = true;
    bool spell_check = true;
    std::vector<std::string> dictionaries{"en_US", "es_ES"};  // A word is right if one has it.
    bool operator==(const Values &) const = default;
};

// [Python] tool choices. These keys apply to Python only.
struct PythonPrefs {
    std::string type_checker = "ty";  // ty, pyright or none. A project choice overrides it.
    bool ruff = true;                 // Lint, quick fixes, imports and formatting.
    bool format_on_save = true;
    bool sort_imports_on_save = true;
    int format_timeout_ms = 1000;
    bool auto_complete = true;        // Ask for completions while typing.
    bool show_signatures = true;      // Show the arguments of the call at the caret.
    bool underline_names = true;      // The other places of the name at the caret.
    // REPL tabs and interpreter discovery, as in the pythonREPL package.
    std::string python_venv_path;            // An environment to use instead of the nearest .venv.
    std::string open_repl_in_group = "true";  // true (the next pane), false (this one) or a pane, from 0.
    bool save_all_on_run = true;             // F5 and F4 save every changed file first, or F5 only the one that it runs.
    bool view_auto_close = false;            // Close the tab when its process ends.
    bool history_arrows = true;              // Up and Down for history, or Alt+P and Alt+N.
    std::string venv_tools = "ask";          // ask per project, or always run ty and Ruff from its .venv.
    // Commands to run instead of searching the environment and PATH.
    std::string ty_command, ruff_command, pyright_command;
    bool operator==(const PythonPrefs &) const = default;
};

// [LaTeX] build and viewer choices.
struct LatexPrefs {
    std::string engine = "pdflatex";   // pdflatex, xelatex or lualatex; % !TEX program overrides it.
    std::string latexmk_command;       // Instead of latexmk from PATH.
    std::string viewer = "auto";       // auto, okular, okular-flatpak, zathura, default or command.
    std::string viewer_command;        // With {pdf}, {line}, {column} and {tex}.
    bool view_after_build = true;      // Show the caret's place in the PDF after a successful Ctrl+B.
    std::string build_panel = "errors";  // When the build output opens: always, errors or never.
    bool show_previews = true;         // Of the formula or figure under the pointer.
    std::string ads_token;             // For entries from ADS.
    bool auto_complete = true;         // Lists after \cite{, \ref{ and \begin{.
    bool operator==(const LatexPrefs &) const = default;
};

// [CSV] tables.
struct CsvPrefs {
    bool autodetect = true;        // Tables in files of other kinds.
    std::string comment_prefix = "#";
    bool allow_newlines = false;   // Quoted fields may go on in the next line.
    bool show_hover = true;
    bool operator==(const CsvPrefs &) const = default;
};

// [Copilot]: suggestions of GitHub Copilot (copilot.cpp).
struct CopilotPrefs {
    bool enabled = false;    // Sends code to GitHub, so only after asking.
    bool automatic = true;   // When typing pauses, or only when asked.
    std::string command;     // Instead of the server that STC downloaded.
    bool operator==(const CopilotPrefs &) const = default;
};

// [server NAME]: a language server for files that are not Python. Only the user's
// settings can name one, since STC runs its command.
struct ServerPrefs {
    std::string name;                // As in the section.
    std::vector<std::string> argv;   // The program, or its path, and its arguments.
    std::vector<std::string> files;  // Endings such as .tex, in lower case, or whole names such as Makefile.
    std::string language;            // What the server calls these files, if not as language_id says.
    std::vector<std::string> root_files;  // The nearest folder with one of them is the server's.
    std::string settings, init_options;   // JSON objects.
    bool auto_complete = true;
    bool serves(const std::filesystem::path &file) const;
    std::string language_id(const std::filesystem::path &file) const;
    bool operator==(const ServerPrefs &) const = default;
};

// User preferences from settings-user.ini. [editor] holds defaults, and the
// section of a language, such as [Python] or [Markdown], overrides them for it.
struct Settings {
    std::vector<std::string> added_words, ignored_words;  // Right for every dictionary.
    std::string theme = "Mariana";  // The name of a file in the themes folder.
    Values base;
    std::map<Language, Values> languages;
    bool hot_exit = true, remember_session = true;
    bool fold_buttons = true;  // Arrows beside what can be folded.
    bool mini_diff = true;  // Marks on changed lines beside the line numbers.
    // Checked as the settings load: how files that are not UTF-8 are read.
    std::string fallback_encoding = "Windows-1252";
    // [files]: project folder filtering, in .gitignore syntax.
    std::vector<std::string> exclude_patterns, binary_patterns;
    bool gitignore = true;
    bool local_history = true;  // Keeps a copy of each file at every save.
    int history_days = 30;
    // [sidebar]
    int sidebar_font = 0;     // Points; 0 is the desktop's size.
    bool follow_file = true;  // Selects the file being edited in the side bar.
    // [git]: the branch at the bottom, and the program that a click on it runs.
    bool git_status = true;
    std::string git_click;
    bool terminal_vertical = false;  // [terminal]: its tabs in a column at the left.
    bool terminal_suggest = true;  // [terminal]: the rest of a command like an earlier one.
    PythonPrefs python;
    LatexPrefs latex;
    CsvPrefs csv;
    bool check_json = true, check_yaml = true;
    CopilotPrefs copilot;
    std::vector<ServerPrefs> servers;  // In the order of the file.

    // Takes over what the lines of settings-user.ini say. What is wrong with them is
    // returned, by line; those settings keep their defaults.
    std::vector<IniProblem> load(const std::vector<IniLine> &lines);
    bool operator==(const Settings &) const = default;
    const Values &get(Language language) const;
    static std::string template_text(bool common_keys = false);  // Every setting and key with its default.
    static std::string user_text();      // A new settings-user.ini.
    // The text of a settings file with one setting changed or added.
    static std::string list_value(const std::vector<std::string> &items);  // As the lists are written.
    static std::string with_value(const std::string &text, const std::string &section, const std::string &key, const std::string &value);
    // What the settings.ini of 0.7.1 or before, which had every setting in it,
    // changes: the file to keep instead. Nothing for any other file.
    static std::optional<std::string> only_changes(const std::string &text);
};

}  // namespace stc
