<div align="center">

<img src="data/io.github.stc.Editor.svg" width="112" alt="STC's icon">

# STC

**A fast, native Linux editor for Python and LaTeX, with the feel of Sublime Text.**

![Version 0.9.16-alpha](https://img.shields.io/badge/version-0.9.16--alpha-3f9c8f)
![Status: alpha](https://img.shields.io/badge/status-alpha-f9ae58)
![Platform: Linux](https://img.shields.io/badge/platform-Linux-6699cc)
![C++20 and GTK 3](https://img.shields.io/badge/C%2B%2B20-GTK%203-c695c6)
[![License: MIT](https://img.shields.io/badge/license-MIT-99c794)](LICENSE)

[Install](#install) · [Features](#features) · [Speed](#speed) · [Shortcuts](#shortcuts) · [Documentation](#documentation)

</div>

![STC editing a Python file, with a definition card open and the program's output in a pane below](docs/images/python.png)

STC starts almost three times as fast as Sublime Text 4, opens a 10 MiB Python file about thirty times as fast, and uses a third of the memory. It is written in C++ on [Scintilla](https://www.scintilla.org/) and GTK, with no browser engine inside. Type checking, linting and LaTeX builds run in separate processes, so typing never waits for them.

> **STC is alpha software.** It is still changing and has had little use beyond its author's, so keep important files in version control or backed up. See [Status](#status).

## Features

### Python

- **Types, completion and navigation** from [ty](https://docs.astral.sh/ty/) (or Pyright), and **linting and quick fixes** from [Ruff](https://docs.astral.sh/ruff/), offered where the pointer rests on a problem.
- **Saving sorts the imports and formats the file**, or says why it could not.
- **The arguments of a call** show as you type it, and the list of completions says what each name is.
- **Rest the pointer on a name** to see its definition, arguments and documentation, or put the caret on it to underline every use.
- **Suggestions from [GitHub Copilot](https://github.com/features/copilot)**, in grey as you type, if you turn it on and have an account.
- **F5 runs the file in a tab**, F4 opens a prompt, and tracebacks are clickable.
- **F9 runs the selection or a `# %%` cell** in a prompt that keeps your variables, as in a notebook.
- **Finds the right interpreter**: the project's `.venv`, conda, virtualenvs or uv.

### LaTeX

- **Ctrl+B builds the whole document** with latexmk, whichever chapter you are in, and underlines errors where they happened.
- **Jump between source and PDF** with SyncTeX, in Okular or zathura.
- **Completes citations, labels and environments** from your own `.bib` and `.tex` files.
- **Adds a citation from a DOI, arXiv or ADS code** to your `.bib` file, and cites it.
- **Shows formulas and figures** as they will look, where the pointer rests.
- **Checks the spelling of the prose** and skips commands, maths and citation keys.

![Completing a citation with the authors, years and titles from the bibliography](docs/images/latex.png)

### Editing

- **Any language server** for other files, such as texlab for LaTeX, clangd for C++ or fortls for Fortran: problems, completion, documentation, definitions and formatting. Pick it in "Set Up Language Servers…".
- **Multiple cursors, Go to File and a command palette**, on the keys Sublime Text users know.
- **Go to any function, class, section or label** of the project, and fold those you are not working on.
- **Brackets and quotes close as you type**, and the pair around the cursor is underlined.
- **Hard Wrap** breaks long lines at the ruler as you type, or only those you select (Alt+Q); in Python only comments and docstrings.
- **Projects in a file of their own**, saved where you like, that bring back folders, tabs and panes. The last one opens with STC, and several can be open at once, each in its window.
- **Up to eight panes**, split as in the Origami package, with tabs you can drag between them. Ctrl+click on tabs shows them side by side for a while.
- **A minimap** that marks the selection, search matches and problems.
- **A terminal** below the editors, which opens in your project or in the folder of any file you right-click, and suggests commands you typed before.
- **Git at a glance**: marks beside changed lines and on changed files in the side bar, and the branch with its count of them at the bottom. A click there can open the program you choose, such as Sublime Merge.
- **See what a changed line was**, bring it back, or find out who changed it last.
- **Spell checking in English and Spanish**, both at once, in text, LaTeX, Markdown, reStructuredText and the comments of Python. Any Hunspell dictionary can be added.
- **Files up to 2 GiB**, in UTF-8, UTF-16, Windows-1252 and other encodings, saved back as they were.
- **CSV and other tables** with a colour for each column, which you can line up, search for errors and query with SQL.
- **JSON and YAML** with their errors underlined as you type, and colours for **JavaScript, TypeScript, HTML and CSS**.
- **Markdown and text files** on a light page of their own, and **reStructuredText**, with highlighted code blocks.
- **Sixteen themes**, among them Mariana, Catppuccin, Dracula, Gruvbox, Monokai, Nord, One Dark, Solarized and Tokyo Night, in plain files that you can change or add to. The window shows each one while you choose.

![A terminal below a Python file, suggesting the rest of a git command typed before](docs/images/terminal.png)

### Your work is safe

- **Unsaved text survives** closing the window, a crash or a `kill -9`. It is journaled within a second of typing.
- **Saves are atomic**: a crash leaves the old file or the new one, never half of each.
- **A copy of every save** is kept for a month, so you can go back without a commit.
- **A project's own tools run only after you allow them**, so opening a cloned repository does not run its code.

<table>
<tr>
<td width="50%"><img src="docs/images/find-in-files.png" alt="Find in Files results grouped by file"><br><b>Find in Files</b> across the project or any folder</td>
<td width="50%"><img src="docs/images/command-palette.png" alt="The command palette listing Python commands and their keys"><br><b>Command palette</b> with every command</td>
</tr>
<tr>
<td width="50%"><img src="docs/images/markdown.png" alt="A Markdown file with headings, a table, a code block and a task list"><br><b>Markdown</b> with highlighting</td>
<td width="50%"><img src="docs/images/light.png" alt="The Python file of the first picture in the light theme"><br><b>Themes</b>: this is Solarized Light, one of sixteen</td>
</tr>
</table>

## Speed

Speed is the reason STC exists, so every release is timed against the one before it. This is version 0.6 beside Sublime Text 4 (build 4215) on the same computer:

| | STC, relative to Sublime Text 4 |
| --- | --- |
| Launch to the first typed character | **2.7× as fast** |
| Open a 10 MiB Python file and type | **32× as fast** |
| Open a 10 MiB LaTeX file and type | **18× as fast** |
| Narrow a search over 50,000 file names | **2× as fast** |
| Switch tabs | **1.6× as fast** |
| Type a character in Python | about the same |
| Memory when idle, editor process | **a third** |

The figures compare 95th percentiles. Both ran with clean profiles on a virtual X display, without third-party plugins or language servers. Sublime's launch, open, file search and memory figures were taken a day before STC's; the others in the same session. STC draws the visible part of a large file first and styles the rest later. It does not win everywhere: with every processor busy, Sublime's file search is faster. The [full report](bench/MILESTONE6.md) has the method, the loaded runs and the exceptions, and the [harness](bench/RUN.md) is here to repeat them.

## Install

STC is built from source. On Ubuntu 24.04 and its relatives:

```sh
sudo apt install git build-essential cmake ninja-build pkg-config libgtk-3-dev curl patch
git clone https://github.com/Gabriel-p/STC.git
cd STC
./install.sh
```

This downloads Scintilla, Lexilla and libyaml, checks their checksums, builds STC and installs it into `~/.local` with a menu entry. No root access is needed after the first line. To try it without installing, run `./build.sh` and then `./stc`.

```sh
~/.local/lib/stc/current/install.sh --uninstall  # Remove it, keeping your settings
```

**What comes with STC:** the editing engine (Scintilla and Lexilla), libyaml, the DejaVu Sans Mono font, English and Spanish dictionaries, the file icons and the themes. It cannot run without GTK 3 and the libraries that come with it, such as PCRE2, and the first line above installs them.

**What does not:** the programs and libraries below. STC works without any of them, uses those it finds, and never installs one without asking. Without one, only its feature is missing.

| For | Install |
| --- | --- |
| Python types, linting and formatting | ty and Ruff. They need [uv](https://docs.astral.sh/uv/) or pipx (`sudo apt install pipx`); then run "Python: Install ty and Ruff…" in STC |
| Running Python files, SQL queries on tables, adding citations, and downloading Copilot's server | Python 3, which Ubuntu already has |
| Marks on changed lines against git, and the branch | git, from the first line above |
| Building LaTeX, and previews of formulas | TeX Live with `latexmk`; `poppler-utils` for the previews |
| Jumping between source and PDF | Okular or zathura |
| Copilot's suggestions | GitHub's server for it, which "Copilot…" in STC's Tools menu downloads after asking, and a GitHub account with Copilot |
| Problems and completion in other languages | Their language server; "Set Up Language Servers…" in STC says how |
| The terminal | The VTE library, `libvte-2.91-0`, which Ubuntu's desktop already has. It uses your own shell: bash, zsh or another |
| Spell checking | The Hunspell library, `libhunspell-1.7-0`, which most desktops already have. English and Spanish dictionaries come with STC. |

Other distributions with GTK 3, CMake 3.20 and a C++20 compiler should work, but only Ubuntu 24.04-based x86-64 systems have been tested.

**Why GTK 3 and not GTK 4?** Scintilla, the engine that gives STC its multiple cursors, folding and syntax colours, supports GTK 2 and 3 on Linux, but not GTK 4. The GTK 4 alternative, GtkSourceView, has no equivalent editing with multiple cursors. GTK 3 is still maintained, and STC will consider moving once Scintilla supports GTK 4.

## Getting started

```sh
stc ~/project                 # Open a folder
stc thesis.project.stc        # Open a project in its own window
stc notes.tex:40:3            # Open a file at line 40, column 3
stc examples/orbit.py         # Try the examples, then press F5
```

The gear button at the bottom left, or F10, opens the menu. Preferences > Settings shows the settings as Sublime Text does: every option with its default and explanation on the left, and on the right your own file, `~/.config/stc/settings-user.ini`, with only what you change. Mistakes and conflicting keys are underlined as you type, and saving applies the changes.

## Shortcuts

| Keys | Action |
| --- | --- |
| Ctrl+Shift+P | Command palette |
| Ctrl+P | Go to a file, `@symbol` or `:line` |
| Alt+- / Alt+Shift+- | Back to where the cursor was before, and forward |
| Ctrl+F2, then F2 | Bookmark a line, then step through the bookmarks |
| Ctrl+D / Ctrl+U / Alt+F3 | Select the next match / take it back / select all matches |
| Ctrl+Shift+L | One cursor on each selected line |
| Ctrl+Shift+F, then F6 | Find in files, then step through the results |
| Ctrl+K, then Ctrl+arrow | New pane on that side |
| F12 / Shift+F12 | Go to definition / find references |
| F8 / Ctrl+. | List the problems / quick fix or spelling suggestions |
| F5 / F4 | Run the Python file / open a Python prompt |
| Ctrl+B / Ctrl+Alt+J | Build the LaTeX document / show this line in the PDF |

Any of them can be changed. [The guide](docs/GUIDE.md#main-shortcuts) lists more.

## Documentation

- [Guide](docs/GUIDE.md): how each part of STC behaves
- [Configuration](docs/CONFIGURATION.md): every setting, command and file location
- [Changelog](CHANGELOG.md)
- [Development](docs/DEVELOPMENT.md): building, testing and the source layout
- [Design](docs/DESIGN.md): how it works inside, and why

## Status

STC is in alpha: features, settings and defaults can still change between versions. It has an extensive test suite, including crashes during saves and full disks, but it has seen little use beyond its author's. Keep important files in version control or backed up. There are no plugins, debugger or notebooks, and only Linux is supported. Files over 10 MiB open without highlighting.

Crash reports are in `~/.local/state/stc/crashes`. They contain file paths but not file contents.

## Credits

**Built with.** STC is made with [Scintilla and Lexilla](https://www.scintilla.org/) by Neil Hodgson and [GTK](https://www.gtk.org/). It searches with [PCRE2](https://github.com/PCRE2Project/pcre2) and checks YAML with [libyaml](https://github.com/yaml/libyaml). It also checks spelling with [Hunspell](https://hunspell.github.io/), when the system has it, shows terminals with [VTE](https://gitlab.gnome.org/GNOME/vte), likewise, and runs queries on tables with [SQLite](https://www.sqlite.org/) through Python.

**Modelled on.** Much of STC does what these projects do, written anew:

- [Sublime Text](https://www.sublimetext.com/): the interface, the keys and most of the editing.
- [Rainbow CSV](https://github.com/mechatroner/sublime_rainbow_csv) by mechatroner: the tools for tables.
- [Origami](https://github.com/SublimeText/Origami): the commands for panes.
- [pythonREPL](https://github.com/Gabriel-p/pythonREPL): Python prompts in tabs, and how STC finds environments.
- [LSP](https://github.com/sublimelsp/LSP) and [LSP-ruff](https://github.com/sublimelsp/LSP-ruff): links that fix a problem, and marks under the name at the caret.
- [git](https://git-scm.com/): its line comparison, by Davide Libenzi and others, whose steps the marks on changed lines follow.
- [fzf](https://github.com/junegunn/fzf) by Junegunn Choi: how Go to File ranks names.

**Works with.** [ty](https://github.com/astral-sh/ty), [Ruff](https://github.com/astral-sh/ruff), [Pyright](https://github.com/microsoft/pyright), [uv](https://github.com/astral-sh/uv), [pipx](https://github.com/pypa/pipx), [latexmk](https://ctan.org/pkg/latexmk), [SyncTeX](https://github.com/jlaurens/synctex), [Okular](https://okular.kde.org/), [zathura](https://pwmt.org/projects/zathura/) and git, each installed on its own.

**Included.** The [DejaVu Sans Mono](https://dejavu-fonts.github.io/) font, spelling dictionaries from [SCOWL](http://wordlist.aspell.net/) and [RLA-ES](https://github.com/sbosio/rla-es), icons from [FileIcons](https://github.com/braver/FileIcons), the colours of [MarkdownEditing](https://github.com/SublimeText-Markdown/MarkdownEditing) for Markdown, and in the themes those of Sublime Text's Mariana, [Solarized](https://ethanschoonover.com/solarized/) by Ethan Schoonover, [Catppuccin](https://catppuccin.com), [Dracula](https://draculatheme.com), [Gruvbox](https://github.com/morhetz/gruvbox) by Pavel Pertsev, Monokai by Wimer Hazenberg, [Nord](https://www.nordtheme.com) by Sven Greb, One Dark and One Light from [Atom](https://github.com/atom/atom), and [Tokyo Night](https://github.com/tokyo-night/tokyo-night-vscode-theme) by Enkia.


The licenses are in [THIRD_PARTY.txt](THIRD_PARTY.txt).

STC is an independent project. It is not affiliated with or endorsed by Sublime HQ, and contains none of Sublime Text's code. Sublime Text is a trademark of its owner.

## License

[MIT](LICENSE), except `src/project/linediff.cpp`, which is based on git's line comparison and under the [LGPL 2.1](LICENSE.LGPL-2.1) or later.
