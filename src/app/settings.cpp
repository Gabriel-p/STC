#include "settings.hpp"
#include "io/encoding.hpp"
#include "keymap.hpp"
#include "tools/json.hpp"

#include <glib.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <set>
#include <utility>

namespace stc {
namespace {
constexpr Language kLanguages[] = {Language::Plain, Language::Python, Language::LaTeX, Language::BibTeX,
                                   Language::Ini, Language::Markdown, Language::Rst, Language::Csv,
                                   Language::Json, Language::Yaml, Language::JavaScript, Language::TypeScript, Language::Html, Language::Css};
constexpr const char *kOldHead = "# STC settings. Save this file to apply changes.";

std::string trimmed(const std::string &s) {
    const auto a = s.find_first_not_of(" \t\r");
    return a == std::string::npos ? "" : s.substr(a, s.find_last_not_of(" \t\r") - a + 1);
}

// \s, \n, \t, \r and \\ in a value, as in desktop files. Others stay as they are.
std::string unescaped(const std::string &s) {
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        const char next = s[i] == '\\' && i + 1 < s.size() ? s[i + 1] : '\0';
        const char *from = "sntr\\", *to = " \n\t\r\\";
        const char *at = next ? std::strchr(from, next) : nullptr;
        out += at ? to[at - from] : s[i];
        if (at) ++i;
    }
    return out;
}

// How many letters to change to get from one name to the other.
size_t distance(const std::string &a, const std::string &b) {
    std::vector<size_t> row(b.size() + 1);
    for (size_t j = 0; j <= b.size(); ++j) row[j] = j;
    for (size_t i = 1; i <= a.size(); ++i) {
        size_t before = std::exchange(row[0], i);
        for (size_t j = 1; j <= b.size(); ++j)
            before = std::exchange(row[j], std::min({row[j] + 1, row[j - 1] + 1, before + (a[i - 1] != b[j - 1])}));
    }
    return row[b.size()];
}

// Takes values out of the lines of a file and notes what is wrong with them.
// Every setting there is passes through here, so what it was not asked for is
// not a setting.
class Reader {
public:
    Reader(const std::vector<IniLine> &all, std::vector<IniProblem> &out) : lines(all), problems(out) {
        // The last line of a setting counts.
        for (size_t i = 0; i < lines.size(); ++i)
            if (!lines[i].comment && !lines[i].key.empty()) have[{lines[i].section, lines[i].key}] = i;
    }

    void flag(const char *section, const char *key, bool &out) {
        value(section, key, [&](const std::string &v) {
            const bool on = v == "true" || v == "1";
            if (on || v == "false" || v == "0") out = on;
            else return std::string("must be true or false");
            return std::string();
        });
    }
    void number(const char *section, const char *key, int &out, int low, int high, bool or_zero = false) {
        value(section, key, [&](const std::string &v) {
            char *end = nullptr;
            const long n = std::strtol(v.c_str(), &end, 10);
            if (v.empty() || *end || !((n >= low && n <= high) || (or_zero && n == 0)))
                return "must be a number from " + std::to_string(low) + " to " + std::to_string(high) + (or_zero ? ", or 0" : "");
            out = static_cast<int>(n);
            return std::string();
        });
    }
    void choice(const char *section, const char *key, std::string &out, std::initializer_list<const char *> choices) {
        value(section, key, [&](const std::string &v) {
            std::string all;
            size_t left = choices.size();
            for (const char *c : choices) {
                if (v == c) return out = v, std::string();
                all += (all.empty() ? "" : --left == 1 ? " or " : ", ") + std::string(c);
            }
            return "must be " + all;
        });
    }
    void text(const char *section, const char *key, std::string &out) {
        value(section, key, [&](const std::string &v) { return out = unescaped(v), std::string(); });
    }
    void list(const char *section, const char *key, std::vector<std::string> &out) {
        value(section, key, [&](const std::string &v) {
            out.clear();
            for (size_t from = 0; from <= v.size();) {
                size_t end = from;
                std::string item;
                for (; end < v.size() && v[end] != ';'; ++end) {
                    if (v[end] == '\\' && end + 1 < v.size() && v[end + 1] == ';') ++end;
                    item += v[end];
                }
                if (item = trimmed(unescaped(item)); !item.empty()) out.push_back(item);
                from = end + 1;
            }
            return std::string();
        });
    }
    // read returns what the value must be, or nothing when it took it.
    template <typename F> void value(const char *section, const char *key, F &&read) {
        known.insert({section, key});
        const auto it = have.find({section, key});
        if (it == have.end()) return;
        const std::string &v = lines[it->second].value;
        if (const std::string wrong = read(v); !wrong.empty())
            problems.push_back({it->second, std::string(key) + " " + wrong + ", not " + (v.empty() ? "empty" : "\u201c" + v + "\u201d")});
    }
    // Lines that say nothing STC knows. The keys are for the keymap to read.
    void rest() {
        std::set<std::string> sections{"keys"};
        for (const auto &[section, key] : known) sections.insert(section);
        for (size_t i = 0; i < lines.size(); ++i) {
            const IniLine &l = lines[i];
            if (l.comment || l.blank) continue;
            if (l.head) {
                if (!sections.count(l.section))
                    problems.push_back({i, "There is no section [" + l.section + "]" +
                                               (l.section == "server" ? ": give the server a name, as in [server texlab]" : "")});
            } else if (l.key.empty()) {
                problems.push_back({i, "This is not a setting: write name=value"});
            } else if (l.section.empty()) {
                problems.push_back({i, l.key + " is above the first [section]"});
            } else if (l.section != "keys" && sections.count(l.section) && !known.count({l.section, l.key})) {
                std::string near, there;
                for (const auto &[section, key] : known) {
                    if (section != l.section && key == l.key) there = section;
                    if (section == l.section && (near.empty() || distance(key, l.key) < distance(near, l.key))) near = key;
                }
                problems.push_back({i, "[" + l.section + "] has no setting " + l.key +
                                           (!there.empty()                                      ? ": it belongs to [" + there + "]"
                                            : distance(near, l.key) <= 1 + near.size() / 6 ? ": did you mean " + near + "?" : "")});
            }
        }
    }

private:
    const std::vector<IniLine> &lines;
    std::vector<IniProblem> &problems;
    std::map<std::pair<std::string, std::string>, size_t> have;
    std::set<std::pair<std::string, std::string>> known;
};

constexpr const char *kServerHead = "server ";

// The sections of language servers, by their first line.
void read_servers(Reader &in, const std::vector<IniLine> &lines, std::vector<IniProblem> &problems, std::vector<ServerPrefs> &out) {
    std::set<std::string> seen;
    for (size_t i = 0; i < lines.size(); ++i) {
        const std::string &section = lines[i].section;
        if (!lines[i].head || !section.starts_with(kServerHead) || !seen.insert(section).second) continue;
        ServerPrefs s;
        s.name = trimmed(section.substr(std::strlen(kServerHead)));
        const size_t wrong = problems.size();
        // Not text(): the shell's quotes and JSON have their own use for a backslash.
        in.value(section.c_str(), "command", [&](const std::string &v) {
            int count = 0;
            char **words = nullptr;
            if (!g_shell_parse_argv(v.c_str(), &count, &words, nullptr)) return std::string("must be a program and its arguments");
            s.argv.assign(words, words + count);
            g_strfreev(words);
            return std::string(s.argv[0].find('/') != std::string::npos && s.argv[0][0] != '/' && !s.argv[0].starts_with("~/")
                                   ? "must start with a program's name or its whole path" : "");
        });
        in.list(section.c_str(), "files", s.files);
        for (auto &f : s.files)
            if (f[0] == '*' && f.size() > 1 && f[1] == '.') f.erase(0, 1);
        for (auto &f : s.files)
            if (f[0] == '.') std::transform(f.begin(), f.end(), f.begin(), [](char c) { return g_ascii_tolower(c); });
        in.value(section.c_str(), "files", [&](const std::string &) {
            const bool python = std::any_of(s.files.begin(), s.files.end(), [](const std::string &f) { return f == ".py" || f == ".pyi" || f == ".pyw"; });
            return std::string(python ? "must be without Python files, whose servers are in [Python]" : "");
        });
        in.text(section.c_str(), "language", s.language);
        in.list(section.c_str(), "root_files", s.root_files);
        auto object = [&](const char *key, std::string &into) {
            in.value(section.c_str(), key, [&](const std::string &v) {
                json::Value parsed;
                if (!v.empty() && (!json::parse(v, parsed) || !parsed.is_object())) return std::string("must be JSON in one line, as in {\"name\": {\"key\": true}}");
                into = v;
                return std::string();
            });
        };
        object("settings", s.settings);
        object("init_options", s.init_options);
        in.flag(section.c_str(), "auto_complete", s.auto_complete);
        if (problems.size() == wrong && (s.argv.empty() || s.files.empty()))
            problems.push_back({i, "[" + section + "] needs " + (s.argv.empty() ? "a command, such as command=texlab" : "its kinds of files, such as files=.tex;.bib")});
        if (problems.size() == wrong) out.push_back(std::move(s));
    }
}

void read(Reader &in, const char *group, Values &v) {
    if (std::string font; in.text(group, "font_face", font), !font.empty()) v.look.font = font;
    in.number(group, "font_size", v.look.size, 6, 72);
    in.number(group, "ruler", v.look.ruler, 0, 1000);
    in.number(group, "tab_size", v.tab_size, 1, 16);
    in.flag(group, "translate_tabs_to_spaces", v.spaces);
    in.flag(group, "detect_indentation", v.detect);
    in.flag(group, "auto_indent", v.auto_indent);
    in.flag(group, "word_wrap", v.wrap);
    in.flag(group, "minimap", v.minimap);
    in.flag(group, "highlight_line", v.look.caret_line);
    in.flag(group, "indent_guides", v.look.guides);
    in.flag(group, "line_numbers", v.look.numbers);
    in.flag(group, "scroll_past_end", v.look.past_end);
    in.flag(group, "trim_trailing_white_space_on_save", v.trim);
    in.flag(group, "ensure_newline_at_eof_on_save", v.final_newline);
    in.flag(group, "auto_match_enabled", v.auto_match);
    in.flag(group, "match_brackets", v.match_brackets);
    in.flag(group, "spell_check", v.spell_check);
    in.list(group, "dictionaries", v.dictionaries);
}
}  // namespace

std::string Settings::template_text(bool common_keys) {
    return std::string(R"(# STC's settings and their default values. This file is for reference, and STC
# writes it anew: your own values go in settings-user.ini, where they win over these.
#
# FOR ONE KIND OF FILE ONLY: a setting under [editor] holds for every file.
# Those from font_face to ensure_newline_at_eof_on_save can also be set for one
# kind of file, which wins over [editor]. Write the same line under [Python],
# [LaTeX], [BibTeX], [INI], [Markdown], [reStructuredText], [CSV], [JSON],
# [YAML], [JavaScript], [TypeScript], [HTML], [CSS] or [Plain text]. For example, to wrap long lines only in LaTeX files:
#
#   [LaTeX]
#   word_wrap=true
#
# The keys are at the end, under [keys].

[editor]
# The colours of the whole window: Mariana, those of Sublime Text, or the name
# of another file in the folder themes, beside this one, such as Monokai.
# "UI: Select Theme" lists them and shows each one.
theme=Mariana

# From here to ensure_newline_at_eof_on_save: also for one kind of file only.
#
# DejaVu Sans Mono comes with STC. Any installed font name works.
font_face=DejaVu Sans Mono
# Size of the text in points, 6 to 72. Ctrl++ and Ctrl+- zoom from there.
font_size=11
# The column of the vertical line, 0 for none. It is only a guide, except that
# Edit > Hard Wrap breaks lines there.
ruler=88
# How many columns a tab takes, and each level of indentation, 1 to 16.
tab_size=4
# The Tab key writes spaces. false: it writes a tab.
translate_tabs_to_spaces=true
# Indent as the file already does, when it does so clearly. false: always as the
# two settings above say.
detect_indentation=true
# Start a new line with the indentation that the code before it asks for.
auto_indent=true
# Show lines longer than the window in several rows. The file does not change.
# This is for files as they are opened; Alt+Z turns it on or off for one tab.
word_wrap=false
# Show the minimap at the right of the text. This too is for files as they are
# opened; View > Minimap shows or hides it for one tab.
minimap=true
# Shade the line of the caret.
highlight_line=true
# Thin vertical lines at each level of indentation.
indent_guides=true
# Number the lines at the left.
line_numbers=true
# Scroll on until the last line is at the top of the window.
scroll_past_end=true
# Close brackets and quotes as they are typed.
auto_match_enabled=true
# Underline the brackets around the caret.
match_brackets=true
# Underline misspelled words in plain text, LaTeX, Markdown, reStructuredText
# and the comments and docstrings of Python, and count them at the bottom.
spell_check=true
# The dictionaries, separated by semicolons. A word is right if one of them has
# it. "Spelling: Choose Dictionaries" lists what there is, and "Spelling: Add
# Dictionary" takes others. "% !TEX spellcheck = de_DE" in the first lines of a
# LaTeX file sets its own.
dictionaries=en_US;es_ES
# Remove the blanks at the end of every line when a file is saved.
trim_trailing_white_space_on_save=false
# End the last line of a file with a line end when it is saved, if it has none.
ensure_newline_at_eof_on_save=false

# From here on: for all files, only under [editor].
#
# Words that are right whatever the dictionaries say, separated by semicolons.
# "Add to Dictionary" in the menu of a misspelled word writes them here.
added_words=
# The same for the words that "Ignore" in that menu was chosen for.
ignored_words=
# How to read files that are not UTF-8 or UTF-16, such as ISO-8859-2 or
# Windows-1251. They are saved the same way.
fallback_encoding=Windows-1252
# Keep unsaved buffers when the window closes, without asking.
hot_exit=true
# Reopen the previous tabs and layout at startup.
remember_session=true
# Mark the lines that differ from the version in git, or from the file as you
# opened it when git does not know it.
mini_diff=true
# Show arrows beside what can be folded, such as functions and sections, when
# the pointer is at the line numbers, and always beside what is folded.
fold_buttons=true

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
# Keep a copy of each file at every save, in ~/.local/state/stc/history.
# "File: Local History" lists them and brings one back.
local_history=true
# For how many days, 1 to 3650.
local_history_days=30

[sidebar]
# Size of the text in the side bar, in points, 6 to 32. 0 is the size the
# desktop uses for its own text.
font_size=0
# Select the file being edited in the side bar, opening its folders, when it
# is in a folder added to the project.
follow_file=true

[git]
# Show the branch at the bottom, with how many files have changes that are not
# committed, and mark those files in the side bar.
show_status=true
# The program that a click on the branch runs. Nothing by default. {repo} is the
# folder of the repository, {file} the file being edited and {branch} the
# branch. For Sublime Merge: smerge {repo}
click_command=

[terminal]
# Suggest the rest of a command while it is typed, from those typed before in
# STC's terminals and in your shell. Right or End takes it. false: STC neither
# remembers commands nor reads the history of the shell.
suggest_commands=true
# Put the tabs of the terminals one below the other at the left, instead of side
# by side on top. A right click on the tabs changes it too.
vertical_tabs=false

[Python]
# ty or pyright for types, completion and navigation, or none.
# "Python: Choose Type Checker" overrides this for one project.
type_checker=ty
# Ruff for lint, quick fixes, import sorting and formatting.
ruff=true
# Format Python files with Ruff when they are saved.
format_on_save=true
# With format_on_save, also put the import statements in order.
sort_imports_on_save=true
# Save unformatted text if Ruff takes longer than this.
# In milliseconds, 50 to 60000.
format_timeout_ms=1000
# Offer names while typing. false: only when Ctrl+Space asks for them.
auto_complete=true
# Show the arguments of a function while its call is typed.
show_signatures=true
# Underline the name at the caret wherever else it is used.
underline_names=true
# ty and Ruff installed in a project's .venv: ask runs them once you allow
# that project (click the Python status), always runs them in every project.
venv_tools=ask
# Full paths, when the tools are not in the environment or on PATH.
# That of ty:
ty_command=
# That of Ruff:
ruff_command=
# That of pyright, whose program is pyright-langserver:
pyright_command=
# A virtual environment folder, such as ~/work/.venv, for every file. Empty:
# the nearest .venv in the file's folder or above it, then python3 on PATH.
# "Python: Select Interpreter" overrides both for one project.
python_venv_path=
# Where tabs that run Python open: true for the next pane, if there is one, false for
# the current pane, or a pane's number counted from 0.
open_repl_in_group=true
# Save every changed file before a file runs (F5) and before a prompt opens (F4),
# so that Python imports what the tabs show. false: F5 saves only the file that
# it runs, and F4 saves nothing.
save_all_on_run=true
# Close a tab that runs Python as soon as it ends.
view_auto_close=false
# Up and Down step through a prompt's history. false: Alt+P and Alt+N do.
history_arrows=true

[Copilot]
# Suggest in grey at the caret how to go on, from GitHub Copilot, in every kind
# of file. Tab takes it and Escape hides it. It sends the text around the caret,
# and maybe parts of related files, to GitHub, and needs a GitHub account.
# "Copilot…" in the Tools menu turns it on and gets what it needs.
enabled=false
# Suggest when typing pauses. false: only when Alt+Enter asks.
automatic=true
# Full path of copilot-language-server, instead of the one STC downloaded.
command=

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
# Show the formula or the figure under the pointer as it will look. Figures of
# Markdown and reStructuredText files too.
show_previews=true
# Your token for ADS, the astronomy database, to add citations by bibcode. Get
# it at https://ui.adsabs.harvard.edu/user/settings/token. With it, the entries
# for a DOI or an arXiv number come from ADS too when ADS has the paper.
ads_token=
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

[JSON]
# Underline what is wrong, such as a missing comma or a repeated key. A language
# server for these files, below, does it instead if there is one.
check_errors=true

[YAML]
# The same: wrong indentation, quotes and brackets left open, repeated keys.
# Templates with {{ }} or {% %} that are no YAML yet show no errors.
check_errors=true

# LANGUAGE SERVERS FOR OTHER FILES: programs that find errors, complete names
# and go to definitions, one section for each. There are none by default, since
# STC runs what the section names. "Set Up Language Servers" writes it for the
# most used ones. A file uses the first two sections that name its kind; Python
# has its own above. For example, texlab for LaTeX:
#
#   [server texlab]
#   command=texlab
#   files=.tex;.bib;.sty;.cls
#
# command is the program, or its whole path, with its arguments, and files the
# endings of its files or whole names. These lines can be there too:
#
#   language=latex      what the server calls these files, if STC does not know
#   root_files=a;b      its folder is the nearest one with a file called so
#   auto_complete=true  lists names while you type; Ctrl+Space always does
#   settings={"texlab": {"chktex": {"onOpenAndSave": true}}}
#   init_options={}     both are JSON in one line, from the server's own manual

)") + Keymap::template_text(common_keys);
}

std::string Settings::user_text() {
    return R"(# Your settings. A line here wins over the default for the same setting.
# "Preferences: Settings" shows the defaults, with what each one does, beside
# this file. Copy a line from there, under the same [section], change it and
# save. Most settings of [editor] can also be set for one kind of file only,
# under its name: [Python], [LaTeX], [BibTeX], [INI], [Markdown],
# [reStructuredText], [CSV] or [Plain text]. For example:
#
#   [editor]
#   font_size=12
#
#   [LaTeX]
#   word_wrap=true
#
#   [keys]
#   duplicate=ctrl+shift+d, alt+d

[editor]

[keys]
)";
}

std::vector<IniLine> ini_lines(const std::string &text) {
    std::vector<IniLine> out;
    std::string section;
    for (size_t from = text.starts_with("\xef\xbb\xbf") ? 3 : 0; from < text.size();) {
        size_t end = text.find('\n', from);
        if (end == std::string::npos) end = text.size();
        IniLine line;
        line.text = text.substr(from, end - from);
        from = end + 1;
        std::string bare = trimmed(line.text);
        line.blank = bare.empty();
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
        if (name && n < bare.size() && bare[n] == '=') {
            line.key = bare.substr(0, name);
            line.value = trimmed(bare.substr(n + 1));
        }
        out.push_back(std::move(line));
    }
    return out;
}

std::string Settings::list_value(const std::vector<std::string> &items) {
    std::string out;
    for (const auto &item : items) {
        if (&item != &items.front()) out += ';';
        for (char c : item) out += c == ';' || c == '\\' ? std::string("\\") + c : std::string(1, c);
    }
    return out;
}

std::string Settings::with_value(const std::string &text, const std::string &section, const std::string &key, const std::string &value) {
    const std::vector<IniLine> lines = ini_lines(text);
    size_t at = lines.size(), end = lines.size();  // The line that has it, and the one to put it after.
    for (size_t i = 0; i < lines.size(); ++i) {
        const IniLine &l = lines[i];
        if (l.section != section) continue;
        if (!l.comment && l.key == key) at = i;
        if (!l.blank) end = i;
    }
    std::string out;
    auto write = [&](const std::string &line) { out += line + "\n"; };
    for (size_t i = 0; i < lines.size(); ++i) {
        if (i != at) write(lines[i].text);
        if (at < lines.size() ? i == at : i == end) write(key + "=" + value);
    }
    if (at == lines.size() && end == lines.size()) {
        if (!lines.empty() && !lines.back().blank) write("");
        write("[" + section + "]");
        write(key + "=" + value);
    }
    return out;
}

// Until 0.7.1 the file, then settings.ini, held every setting with its explanation.
std::optional<std::string> Settings::only_changes(const std::string &text) {
    const std::vector<IniLine> old = ini_lines(text);
    if (std::none_of(old.begin(), old.end(), [](const IniLine &l) { return l.text == kOldHead || Keymap::old_intro(l.text); })) return {};
    std::map<std::pair<std::string, std::string>, std::string> defaults;
    std::set<std::string> comments;
    for (const IniLine &l : ini_lines(template_text(true))) {
        if (l.comment) comments.insert(l.text);
        else if (!l.key.empty()) defaults[{l.section, l.key}] = l.value;
    }
    // Then a key that was commented out was off, which now takes a line.
    const bool off = text.find(Keymap::off_when_commented) != std::string::npos;
    std::string out = user_text();
    out.erase(out.find("\n[editor]\n"));
    std::string section;           // Of what was last written.
    std::vector<std::string> above;  // Comments that may belong to the next line.
    auto write = [&](const IniLine &line, const std::string &setting) {
        if (section != line.section) out += "\n[" + (section = line.section) + "]\n";
        for (const auto &c : above) out += c + "\n";
        above.clear();
        if (!setting.empty()) out += setting + "\n";
    };
    // Your own comments stay. Those of STC go, unless they explain a line that stays.
    auto loose = [&](const IniLine &line) {
        std::erase_if(above, [&](const std::string &c) { return comments.count(c); });
        if (!above.empty()) write(line, "");
    };
    size_t first = 0;
    if (!old.empty() && old[0].text == kOldHead)
        while (first < old.size() && old[first].comment) ++first;
    for (size_t i = first; i < old.size(); ++i) {
        const IniLine &l = old[i];
        const auto known = defaults.find({l.section, l.key});
        if (l.section == "keys" && Keymap::retired(l.key)) {
            above.clear();
        } else if (l.comment && l.section == "keys" && known != defaults.end()) {
            above.clear();
            if (off && !Keymap::old_example(l.text)) write(l, l.key + "=");
        } else if (l.comment) {
            if (!Keymap::old_intro(l.text)) above.push_back(l.text);
        } else if (l.key.empty()) {
            loose(i && l.head ? old[i - 1] : l);
            if (!l.blank && !l.head) write(l, l.text);  // Not a setting: for you to see.
        } else if (known != defaults.end() && (known->second == l.value || (l.section == "keys" && Keymap::old_default(l.key, l.value)))) {
            above.clear();
        } else {
            write(l, l.text);
        }
    }
    if (!old.empty()) loose(old.back());
    if (section.empty()) out = user_text();
    return out;
}

std::vector<IniProblem> Settings::load(const std::vector<IniLine> &lines) {
    *this = Settings{};
    std::vector<IniProblem> problems;
    Reader in(lines, problems);
    read(in, "editor", base);
    in.list("editor", "added_words", added_words);
    in.list("editor", "ignored_words", ignored_words);
    in.text("editor", "theme", theme);
    in.flag("editor", "hot_exit", hot_exit);
    in.flag("editor", "remember_session", remember_session);
    in.flag("editor", "mini_diff", mini_diff);
    in.flag("editor", "fold_buttons", fold_buttons);
    in.value("editor", "fallback_encoding", [&](const std::string &v) {
        if (!charset_known(v)) return std::string("must be the name of an encoding");
        if (!v.empty()) fallback_encoding = v;
        return std::string();
    });
    in.list("files", "exclude_patterns", exclude_patterns);
    in.list("files", "binary_patterns", binary_patterns);
    in.flag("files", "gitignore", gitignore);
    in.flag("files", "local_history", local_history);
    in.number("files", "local_history_days", history_days, 1, 3650);
    in.number("sidebar", "font_size", sidebar_font, 6, 32, true);
    in.flag("sidebar", "follow_file", follow_file);

    in.flag("git", "show_status", git_status);
    in.text("git", "click_command", git_click);

    in.flag("terminal", "suggest_commands", terminal_suggest);
    in.flag("terminal", "vertical_tabs", terminal_vertical);

    in.choice("Python", "type_checker", python.type_checker, {"ty", "pyright", "none"});
    in.flag("Python", "ruff", python.ruff);
    in.flag("Python", "format_on_save", python.format_on_save);
    in.flag("Python", "sort_imports_on_save", python.sort_imports_on_save);
    in.number("Python", "format_timeout_ms", python.format_timeout_ms, 50, 60000);
    in.flag("Python", "auto_complete", python.auto_complete);
    in.flag("Python", "show_signatures", python.show_signatures);
    in.flag("Python", "underline_names", python.underline_names);
    in.choice("Python", "venv_tools", python.venv_tools, {"ask", "always"});
    in.text("Python", "ty_command", python.ty_command);
    in.text("Python", "ruff_command", python.ruff_command);
    in.text("Python", "pyright_command", python.pyright_command);
    in.text("Python", "python_venv_path", python.python_venv_path);
    in.value("Python", "open_repl_in_group", [&](const std::string &v) {
        if (v != "true" && v != "false" && (v.size() != 1 || !g_ascii_isdigit(v[0]))) return std::string("must be true, false or a pane from 0 to 9");
        python.open_repl_in_group = v;
        return std::string();
    });
    in.flag("Python", "save_all_on_run", python.save_all_on_run);
    in.flag("Python", "view_auto_close", python.view_auto_close);
    in.flag("Python", "history_arrows", python.history_arrows);

    in.flag("Copilot", "enabled", copilot.enabled);
    in.flag("Copilot", "automatic", copilot.automatic);
    in.text("Copilot", "command", copilot.command);

    in.choice("LaTeX", "engine", latex.engine, {"pdflatex", "xelatex", "lualatex"});
    in.text("LaTeX", "latexmk_command", latex.latexmk_command);
    in.choice("LaTeX", "viewer", latex.viewer, {"auto", "okular", "okular-flatpak", "zathura", "default", "command"});
    in.text("LaTeX", "viewer_command", latex.viewer_command);
    in.flag("LaTeX", "view_after_build", latex.view_after_build);
    in.choice("LaTeX", "build_panel", latex.build_panel, {"always", "errors", "never"});
    in.flag("LaTeX", "auto_complete", latex.auto_complete);
    in.flag("LaTeX", "show_previews", latex.show_previews);
    in.text("LaTeX", "ads_token", latex.ads_token);

    in.flag("JSON", "check_errors", check_json);
    in.flag("YAML", "check_errors", check_yaml);

    in.flag("CSV", "autodetect", csv.autodetect);
    in.text("CSV", "comment_prefix", csv.comment_prefix);
    in.flag("CSV", "allow_newlines_in_fields", csv.allow_newlines);
    in.flag("CSV", "show_hover", csv.show_hover);

    read_servers(in, lines, problems, servers);

    for (const Language language : kLanguages) {
        Values v = base;
        if (language == Language::Csv) {
            // A table has no margin, and a tab at the end of a line is a field.
            v.look.ruler = 0;
            v.trim = false;
        }
        if (language == Language::LaTeX) {
            // As they were called up to 0.7.3.
            in.flag("LaTeX", "spellcheck", v.spell_check);
            if (std::string one; in.text("LaTeX", "spell_language", one), !one.empty()) v.dictionaries = {one};
        }
        read(in, language_name(language), v);
        languages[language] = v;
    }
    in.rest();
    return problems;
}

bool ServerPrefs::serves(const std::filesystem::path &file) const {
    const std::string whole = file.filename().string();
    std::string ending = file.extension().string();
    std::transform(ending.begin(), ending.end(), ending.begin(), [](char c) { return g_ascii_tolower(c); });
    return std::any_of(files.begin(), files.end(), [&](const std::string &f) { return f == whole || (!ending.empty() && f == ending); });
}

// The protocol's names for what most servers read.
std::string ServerPrefs::language_id(const std::filesystem::path &file) const {
    if (!language.empty()) return language;
    static const std::map<std::string, const char *> known{
        {".tex", "latex"}, {".ltx", "latex"}, {".sty", "latex"}, {".cls", "latex"}, {".bib", "bibtex"},
        {".c", "c"}, {".h", "c"}, {".cc", "cpp"}, {".cpp", "cpp"}, {".cxx", "cpp"}, {".hh", "cpp"}, {".hpp", "cpp"}, {".hxx", "cpp"},
        {".f", "fortran"}, {".for", "fortran"}, {".f77", "fortran"}, {".f90", "fortran"}, {".f95", "fortran"}, {".f03", "fortran"}, {".f08", "fortran"},
        {".sh", "shellscript"}, {".bash", "shellscript"}, {".zsh", "shellscript"}, {".rs", "rust"}, {".go", "go"},
        {".js", "javascript"}, {".mjs", "javascript"}, {".cjs", "javascript"}, {".jsx", "javascriptreact"}, {".ts", "typescript"}, {".tsx", "typescriptreact"},
        {".md", "markdown"}, {".markdown", "markdown"}, {".rst", "restructuredtext"}, {".yml", "yaml"}, {".yaml", "yaml"}, {".json", "json"},
        {".jsonc", "jsonc"}, {".toml", "toml"}, {".lua", "lua"}, {".r", "r"}, {".jl", "julia"}, {".html", "html"}, {".htm", "html"}, {".mts", "typescript"}, {".cts", "typescript"}, {".cff", "yaml"}, {".geojson", "json"}, {".ipynb", "json"}, {".css", "css"}, {".java", "java"},
        {".rb", "ruby"}, {".pl", "perl"}, {".sql", "sql"}, {".tcl", "tcl"}, {".m", "matlab"}, {".cs", "csharp"}, {".php", "php"}, {".zig", "zig"}};
    std::string ending = file.extension().string();
    std::transform(ending.begin(), ending.end(), ending.begin(), [](char c) { return g_ascii_tolower(c); });
    if (const auto it = known.find(ending); it != known.end()) return it->second;
    // Others by their ending, or by their name as in dockerfile.
    std::string rest = ending.size() > 1 ? ending.substr(1) : file.filename().string();
    std::transform(rest.begin(), rest.end(), rest.begin(), [](char c) { return g_ascii_tolower(c); });
    return rest;
}

const Values &Settings::get(Language language) const {
    auto it = languages.find(language);
    return it == languages.end() ? base : it->second;
}

}  // namespace stc
