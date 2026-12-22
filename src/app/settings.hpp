#pragma once

#include "editor/editor.hpp"

#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace stc {

// A line of settings.ini.
struct IniLine {
    std::string text, section, key;  // key: also of a commented-out setting.
    bool head = false, comment = false;
};
std::vector<IniLine> ini_lines(const std::string &text);

struct Values {
    Look look;
    int tab_size = 4;
    bool spaces = true, detect = true, auto_indent = true, wrap = false;
    bool trim = false, final_newline = false;
    bool auto_match = true, match_brackets = true;
};

// [Python] tool choices. These keys apply to Python only.
struct PythonPrefs {
    std::string type_checker = "ty";  // ty, pyright or none. A project choice overrides it.
    bool ruff = true;                 // Lint, quick fixes, imports and formatting.
    bool format_on_save = true;
    bool sort_imports_on_save = true;
    int format_timeout_ms = 1000;
    bool auto_complete = true;        // Ask for completions while typing.
    // REPL tabs and interpreter discovery, as in the pythonREPL package.
    std::string python_venv_path;            // An environment to use instead of the nearest .venv.
    std::string open_repl_in_group = "true";  // true (the next pane), false (this one) or a group, from 0.
    bool view_auto_close = false;            // Close the tab when its process ends.
    bool history_arrows = true;              // Up and Down for history, or Alt+P and Alt+N.
    std::string venv_tools = "ask";          // ask per project, or always run ty and Ruff from its .venv.
    // Commands to run instead of searching the environment and PATH.
    std::string ty_command, ruff_command, pyright_command;
};

// [LaTeX] build, viewer and spelling choices.
struct LatexPrefs {
    std::string engine = "pdflatex";   // pdflatex, xelatex or lualatex; % !TEX program overrides it.
    std::string latexmk_command;       // Instead of latexmk from PATH.
    std::string viewer = "auto";       // auto, okular, okular-flatpak, zathura, default or command.
    std::string viewer_command;        // With {pdf}, {line}, {column} and {tex}.
    bool view_after_build = true;      // Show the caret's place in the PDF after a successful Ctrl+B.
    std::string build_panel = "errors";  // When the build output opens: always, errors or never.
    bool spellcheck = true;
    std::string spell_language = "en_US";
    bool auto_complete = true;         // Lists after \cite{, \ref{ and \begin{.
};

// [CSV] tables.
struct CsvPrefs {
    bool autodetect = true;        // Tables in files of other kinds.
    std::string comment_prefix = "#";
    bool allow_newlines = false;   // Quoted fields may go on in the next line.
    bool show_hover = true;
};

// User preferences from settings.ini. [editor] holds defaults and
// [Python], [LaTeX], [BibTeX] or [Plain text] override them per language.
struct Settings {
    Values base;
    std::map<Language, Values> languages;
    bool hot_exit = true, remember_session = true;
    bool mini_diff = true;  // Marks on changed lines beside the line numbers.
    // Checked as the settings load: how files that are not UTF-8 are read.
    std::string fallback_encoding = "Windows-1252";
    // [files]: project folder filtering, in .gitignore syntax.
    std::vector<std::string> exclude_patterns, binary_patterns;
    bool gitignore = true;
    // [sidebar]
    int sidebar_font = 0;     // Points; 0 is the desktop's size.
    bool follow_file = true;  // Selects the file being edited in the side bar.
    PythonPrefs python;
    LatexPrefs latex;
    CsvPrefs csv;
    std::string error;

    void load(const std::filesystem::path &file);
    const Values &get(Language language) const;
    static std::string template_text();
    // The text with every setting of the template that it lacks, each added at
    // the end of its section with its comment and default, and every default key.
    // Lines about what is gone are left out.
    static std::string with_new_keys(const std::string &text, int &added);
};

}  // namespace stc
