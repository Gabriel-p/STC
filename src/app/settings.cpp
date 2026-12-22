#include "settings.hpp"
#include "io/encoding.hpp"
#include "keymap.hpp"

#include <glib.h>

#include <algorithm>
#include <iterator>

namespace stc {
namespace {
void read(GKeyFile *key, const char *group, Values &v) {
    auto flag = [&](const char *name, bool &out) {
        GError *error = nullptr;
        const bool value = g_key_file_get_boolean(key, group, name, &error);
        if (!error) out = value;
        g_clear_error(&error);
    };
    auto number = [&](const char *name, int &out, int low, int high) {
        GError *error = nullptr;
        const int value = g_key_file_get_integer(key, group, name, &error);
        if (!error && value >= low && value <= high) out = value;
        g_clear_error(&error);
    };
    if (char *font = g_key_file_get_string(key, group, "font_face", nullptr)) {
        if (*font) v.look.font = font;
        g_free(font);
    }
    number("font_size", v.look.size, 6, 72);
    number("ruler", v.look.ruler, 0, 1000);
    number("tab_size", v.tab_size, 1, 16);
    flag("translate_tabs_to_spaces", v.spaces);
    flag("detect_indentation", v.detect);
    flag("auto_indent", v.auto_indent);
    flag("word_wrap", v.wrap);
    flag("highlight_line", v.look.caret_line);
    flag("indent_guides", v.look.guides);
    flag("line_numbers", v.look.numbers);
    flag("scroll_past_end", v.look.past_end);
    flag("trim_trailing_white_space_on_save", v.trim);
    flag("ensure_newline_at_eof_on_save", v.final_newline);
    flag("auto_match_enabled", v.auto_match);
    flag("match_brackets", v.match_brackets);
}
}  // namespace

std::string Settings::template_text() {
    return std::string(R"(# STC settings. Save this file to apply changes.
# [editor] sets defaults. [Python], [LaTeX], [BibTeX], [INI], [Markdown],
# [CSV] and [Plain text] override any of the same keys for one language.
# [keys], at the end, holds the key bindings.

[editor]
# JetBrains Mono comes with STC. Any installed font name works.
font_face=JetBrains Mono
font_size=11
ruler=88
tab_size=4
translate_tabs_to_spaces=true
detect_indentation=true
auto_indent=true
word_wrap=false
highlight_line=true
indent_guides=true
line_numbers=true
scroll_past_end=true
# Close brackets and quotes as they are typed.
auto_match_enabled=true
# Underline the brackets around the caret.
match_brackets=true
trim_trailing_white_space_on_save=false
ensure_newline_at_eof_on_save=false
# How to read files that are not UTF-8 or UTF-16, such as ISO-8859-2 or
# Windows-1251. They are saved the same way.
fallback_encoding=Windows-1252
# Keep unsaved buffers when the window closes, without asking.
hot_exit=true
# Reopen the previous tabs and layout at startup.
remember_session=true
# Mark the lines that differ from the version in git, or from the file on disk
# when git does not know it.
mini_diff=true

[files]
# Hidden from the side bar, Go to File and Find in Files, in addition to
# version control folders, caches and generated TeX output. Separate
# patterns with semicolons; a leading ! re-includes, as in .gitignore.
exclude_patterns=
# Shown in the side bar but skipped by Go to File and Find in Files,
# in addition to images, PDFs, archives and data files.
binary_patterns=
# Skip what .gitignore files and .git/info/exclude ignore.
gitignore=true

[sidebar]
# Size of the text in the side bar, in points, 6 to 32. 0 is the size the
# desktop uses for its own text.
font_size=0
# Select the file being edited in the side bar, opening its folders, when it
# is in a folder added to the project.
follow_file=true

[Python]
# ty or pyright for types, completion and navigation, or none.
# "Python: Choose Type Checker" overrides this for one project.
type_checker=ty
# Ruff for lint, quick fixes, import sorting and formatting.
ruff=true
format_on_save=true
# With format_on_save, also put the import statements in order.
sort_imports_on_save=true
# Save unformatted text if Ruff takes longer than this.
format_timeout_ms=1000
auto_complete=true
# ty and Ruff installed in a project's .venv: ask runs them once you allow
# that project (click the Python status), always runs them in every project.
venv_tools=ask
# Full paths, when the tools are not in the environment or on PATH.
ty_command=
ruff_command=
pyright_command=
# A virtual environment folder, such as ~/work/.venv, for every file. Empty:
# the nearest .venv in the file's folder or above it, then python3 on PATH.
# "Python: Select Interpreter" overrides both for one project.
python_venv_path=
# Where REPL tabs open: true for the next pane, if there is one, false for
# the current pane, or a group's number counted from 0.
open_repl_in_group=true
# Close a REPL tab as soon as its process ends.
view_auto_close=false
# Up and Down step through a REPL's history. false: Alt+P and Alt+N do.
history_arrows=true

[LaTeX]
# pdflatex, xelatex or lualatex. A "% !TEX program = xelatex" line in the
# main document, or LaTeX: Choose Engine, overrides this.
engine=pdflatex
# Full path, when latexmk is not on PATH.
latexmk_command=
# PDF viewer for SyncTeX: auto, okular, okular-flatpak, zathura, default
# (the desktop's PDF application, without SyncTeX) or command.
viewer=auto
# With viewer=command: {pdf}, {line}, {column} and {tex} are filled in.
viewer_command=
# Show the caret's place in the PDF after a successful build.
view_after_build=true
# Open the build output: always, errors or never.
build_panel=errors
spellcheck=true
# A Hunspell or Enchant dictionary name. "% !TEX spellcheck = es_ES" in a
# file's first lines overrides it.
spell_language=en_US
# Show lists after \cite{, \ref{ and \begin{ while typing.
auto_complete=true

[CSV]
# Recognize tables in .txt, .dat, .cat and similar files, and in files without
# an extension, by their text. .csv and .tsv files are always tables.
autodetect=true
# Lines that start with this are not part of the table. Empty: every line is.
comment_prefix=#
# Text in double quotes may go on in the next line.
allow_newlines_in_fields=false
# Name the column under the pointer.
show_hover=true
# Tables have no ruler, whatever [editor] says.
ruler=0

)") + Keymap::template_text();
}

std::vector<IniLine> ini_lines(const std::string &text) {
    std::vector<IniLine> out;
    std::string section;
    for (size_t from = 0; from < text.size();) {
        size_t end = text.find('\n', from);
        if (end == std::string::npos) end = text.size();
        IniLine line;
        line.text = text.substr(from, end - from);
        from = end + 1;
        std::string bare = line.text;
        while (!bare.empty() && g_ascii_isspace(bare.back())) bare.pop_back();
        bare.erase(0, std::min(bare.find_first_not_of(" \t"), bare.size()));
        if (bare.size() > 2 && bare[0] == '[' && bare.back() == ']') {
            section = bare.substr(1, bare.size() - 2);
            line.head = true;
        }
        line.section = section;
        line.comment = !bare.empty() && (bare[0] == '#' || bare[0] == ';');
        if (line.comment) bare.erase(0, std::min(bare.find_first_not_of("#; \t"), bare.size()));
        size_t n = 0;
        while (n < bare.size() && (g_ascii_isalnum(bare[n]) || bare[n] == '_')) ++n;
        const size_t name = n;
        while (n < bare.size() && (bare[n] == ' ' || bare[n] == '\t')) ++n;
        if (name && n < bare.size() && bare[n] == '=') line.key = bare.substr(0, name);
        out.push_back(std::move(line));
    }
    return out;
}

std::string Settings::with_new_keys(const std::string &text, int &added) {
    added = 0;
    std::vector<IniLine> have = ini_lines(text);
    const std::vector<IniLine> all = ini_lines(template_text());
    std::vector<std::string> block;  // The comment above a setting.
    for (const IniLine &line : all) {
        if (line.head || line.section == "keys") {
            block.clear();
            continue;
        }
        if (line.comment && line.key.empty()) {
            block.push_back(line.text);
            continue;
        }
        if (line.key.empty() || line.comment) {
            block.clear();
            continue;
        }
        const bool known = std::any_of(have.begin(), have.end(), [&](const IniLine &h) {
            return h.section == line.section && h.key == line.key;
        });
        if (!known) {
            // After the last line of the section that is not blank.
            size_t at = have.size();
            bool open = false;
            for (size_t i = 0; i < have.size(); ++i)
                if (have[i].section == line.section && have[i].text.find_first_not_of(" \t\r") != std::string::npos) {
                    at = i + 1;
                    open = true;
                }
            std::vector<IniLine> add;
            if (!open) {
                // Before [keys], which stays last.
                at = 0;
                while (at < have.size() && !(have[at].head && have[at].section == "keys")) ++at;
                if (at && !have[at - 1].text.empty()) add.push_back({"", have[at - 1].section, "", false, false});
                add.push_back({"[" + line.section + "]", line.section, "", true, false});
            }
            for (const auto &comment : block) add.push_back({comment, line.section, "", false, true});
            add.push_back(line);
            if (!open && at < have.size()) add.push_back({"", line.section, "", false, false});
            have.insert(have.begin() + static_cast<std::ptrdiff_t>(at), add.begin(), add.end());
            ++added;
        }
        block.clear();
    }
    std::string out;
    for (const auto &line : have) out += line.text + "\n";
    int keys = 0;
    out = Keymap::with_every_command(added ? out : text, keys);
    added += keys;
    return out;
}

void Settings::load(const std::filesystem::path &file) {
    *this = Settings{};
    GKeyFile *key = g_key_file_new();
    GError *problem = nullptr;
    if (g_key_file_load_from_file(key, file.c_str(), G_KEY_FILE_NONE, &problem)) {
        read(key, "editor", base);
        GError *e = nullptr;
        const bool hot = g_key_file_get_boolean(key, "editor", "hot_exit", &e);
        if (!e) hot_exit = hot;
        g_clear_error(&e);
        const bool remember = g_key_file_get_boolean(key, "editor", "remember_session", &e);
        if (!e) remember_session = remember;
        g_clear_error(&e);
        const bool marks = g_key_file_get_boolean(key, "editor", "mini_diff", &e);
        if (!e) mini_diff = marks;
        g_clear_error(&e);
        auto list = [&](const char *name, std::vector<std::string> &out) {
            gsize count = 0;
            char **items = g_key_file_get_string_list(key, "files", name, &count, nullptr);
            for (gsize i = 0; items && i < count; ++i) {
                std::string item = items[i];
                const auto a = item.find_first_not_of(" \t");
                if (a == std::string::npos) continue;
                out.push_back(item.substr(a, item.find_last_not_of(" \t") - a + 1));
            }
            g_strfreev(items);
        };
        list("exclude_patterns", exclude_patterns);
        list("binary_patterns", binary_patterns);
        const bool ignore = g_key_file_get_boolean(key, "files", "gitignore", &e);
        if (!e) gitignore = ignore;
        g_clear_error(&e);
        auto text_in = [&](const char *group, const char *name, std::string &out) {
            if (char *value = g_key_file_get_string(key, group, name, nullptr)) {
                out = value;
                const auto a = out.find_first_not_of(" \t");
                out = a == std::string::npos ? "" : out.substr(a, out.find_last_not_of(" \t") - a + 1);
                g_free(value);
            }
        };
        auto flag_in = [&](const char *group, const char *name, bool &out) {
            const bool value = g_key_file_get_boolean(key, group, name, &e);
            if (!e) out = value;
            g_clear_error(&e);
        };
        text_in("editor", "fallback_encoding", fallback_encoding);
        flag_in("sidebar", "follow_file", follow_file);
        const int side = g_key_file_get_integer(key, "sidebar", "font_size", &e);
        if (!e && (side == 0 || (side >= 6 && side <= 32))) sidebar_font = side;
        g_clear_error(&e);
        auto text = [&](const char *name, std::string &out) { text_in("Python", name, out); };
        auto flag = [&](const char *name, bool &out) { flag_in("Python", name, out); };
        text("type_checker", python.type_checker);
        if (python.type_checker != "ty" && python.type_checker != "pyright" && python.type_checker != "none") {
            error = "Unknown type_checker " + python.type_checker + "; using ty.";
            python.type_checker = "ty";
        }
        flag("ruff", python.ruff);
        flag("format_on_save", python.format_on_save);
        flag("sort_imports_on_save", python.sort_imports_on_save);
        flag("auto_complete", python.auto_complete);
        const int timeout = g_key_file_get_integer(key, "Python", "format_timeout_ms", &e);
        if (!e && timeout >= 50 && timeout <= 60000) python.format_timeout_ms = timeout;
        g_clear_error(&e);
        text("ty_command", python.ty_command);
        text("ruff_command", python.ruff_command);
        text("pyright_command", python.pyright_command);
        text("python_venv_path", python.python_venv_path);
        text("open_repl_in_group", python.open_repl_in_group);
        const std::string &where = python.open_repl_in_group;
        if (where != "true" && where != "false" && (where.size() != 1 || !g_ascii_isdigit(where[0]))) {
            error = "Unknown open_repl_in_group " + where + "; using true.";
            python.open_repl_in_group = "true";
        }
        text("venv_tools", python.venv_tools);
        if (python.venv_tools != "ask" && python.venv_tools != "always") {
            error = "Unknown venv_tools " + python.venv_tools + "; using ask.";
            python.venv_tools = "ask";
        }
        flag("view_auto_close", python.view_auto_close);
        flag("history_arrows", python.history_arrows);
        text_in("LaTeX", "engine", latex.engine);
        if (latex.engine != "pdflatex" && latex.engine != "xelatex" && latex.engine != "lualatex") {
            error = "Unknown LaTeX engine " + latex.engine + "; using pdflatex.";
            latex.engine = "pdflatex";
        }
        text_in("LaTeX", "latexmk_command", latex.latexmk_command);
        text_in("LaTeX", "viewer", latex.viewer);
        static const char *viewers[] = {"auto", "okular", "okular-flatpak", "zathura", "default", "command"};
        if (std::find_if(std::begin(viewers), std::end(viewers), [&](const char *v) { return latex.viewer == v; }) ==
            std::end(viewers)) {
            error = "Unknown LaTeX viewer " + latex.viewer + "; using auto.";
            latex.viewer = "auto";
        }
        text_in("LaTeX", "viewer_command", latex.viewer_command);
        flag_in("LaTeX", "view_after_build", latex.view_after_build);
        text_in("LaTeX", "build_panel", latex.build_panel);
        if (latex.build_panel != "always" && latex.build_panel != "errors" && latex.build_panel != "never")
            latex.build_panel = "errors";
        flag_in("LaTeX", "spellcheck", latex.spellcheck);
        text_in("LaTeX", "spell_language", latex.spell_language);
        flag_in("LaTeX", "auto_complete", latex.auto_complete);
        flag_in("CSV", "autodetect", csv.autodetect);
        text_in("CSV", "comment_prefix", csv.comment_prefix);
        flag_in("CSV", "allow_newlines_in_fields", csv.allow_newlines);
        flag_in("CSV", "show_hover", csv.show_hover);
    } else if (!g_error_matches(problem, G_FILE_ERROR, G_FILE_ERROR_NOENT)) {
        error = std::string("Settings not loaded: ") + problem->message;
    }
    g_clear_error(&problem);
    for (auto language : {Language::Plain, Language::Python, Language::LaTeX, Language::BibTeX, Language::Ini, Language::Markdown, Language::Csv}) {
        Values v = base;
        if (language == Language::Csv) {
            // A table has no margin, and a tab at the end of a line is a field.
            v.look.ruler = 0;
            v.trim = false;
        }
        if (g_key_file_has_group(key, language_name(language))) read(key, language_name(language), v);
        languages[language] = v;
    }
    if (!set_fallback_charset(fallback_encoding)) error = "Unknown fallback_encoding " + fallback_encoding + "; using Windows-1252.";
    g_key_file_free(key);
}

const Values &Settings::get(Language language) const {
    auto it = languages.find(language);
    return it == languages.end() ? base : it->second;
}

}  // namespace stc
