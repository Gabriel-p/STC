# Configuring and running STC

This page covers installing, updating and removing STC, every setting and command, and where STC keeps its files. The [README](../README.md) describes the features. [BETA.md](BETA.md) is the checklist for the first week of use.

## Install, update and roll back

`./install.sh` builds STC, runs the unit checks and installs the build for the current user. It needs no root access and changes nothing outside the prefix (default `~/.local`):

| Path | Contents |
| --- | --- |
| `~/.local/lib/stc/versions/<version>-<id>/` | One folder per installed build: `stc`, a copy of `install.sh`, the icon, the desktop entry template, the DejaVu Sans Mono font files, the spelling dictionaries and these documents |
| `~/.local/lib/stc/current`, `previous` | Links to the active build and the one before it |
| `~/.local/bin/stc` | Link to `current/stc`. Put `~/.local/bin` on `PATH` if it is not already. |
| `~/.local/share/applications/io.github.stc.Editor.desktop` | Menu entry, "Open With" for Python, TeX, BibTeX and text files, and a "New Window" action |
| `~/.local/share/icons/hicolor/scalable/apps/io.github.stc.Editor.svg` | Icon |

| Command | Effect |
| --- | --- |
| `./install.sh` | Build, check and install, then make the new build current. The old current build becomes `previous`. |
| `./install.sh --binary build/stc` | Install an existing executable without building. |
| `./install.sh --prefix DIR` | Install under another prefix. Every other command takes it too. |
| `./install.sh --keep N` | Keep the N newest builds (default 3, minimum 2) besides `current` and `previous`. A build that a running STC uses is never removed. |
| `~/.local/lib/stc/current/install.sh --status` | Show the installed builds and which is current. |
| `~/.local/lib/stc/current/install.sh --rollback` | Swap `current` and `previous`. Running it again swaps them back. |
| `~/.local/lib/stc/current/install.sh --uninstall` | Remove the builds, links, menu entry, icon and the file type of projects. Settings, the session and unsaved buffers stay in `~/.config/stc` and `~/.local/state/stc`. Delete those folders yourself to remove everything. |

The installer refuses to replace a `~/.local/bin/stc` it did not create.

**Updating while STC runs.** Installing a build does not touch the running process. When you next run `stc file.tex` and a different build is installed, the running window opens the file as usual and says that another build was started. Run "STC: Restart" to switch: STC saves the session, keeps unsaved buffers through hot exit and starts the new build in the same process. Each open project is a process of its own and restarts on its own. Restart is refused in the settings' window and in one started with `--new-instance`, or when `hot_exit=false` and a buffer is unsaved. After a restart the window says which versions it switched between, for example "STC restarted: 0.6 → 0.7." "STC: About" shows the running version, its executable and the configuration and state folders.

**Unsaved text across versions.** The recovery journal carries a format number. A build that finds journal files from a newer format, or files it cannot read, leaves them in `~/.local/state/stc/recovery/` and says how many buffers it kept. Rolling forward again recovers them. Builds older than 0.6 do not have this check, so roll back only after saving or after closing STC with no unsaved buffers you care about. Format 1 is written by 0.6 and read by 0.5, as the update test in `tests/beta.py` checks.

## Files STC uses

| Path | Written by | Contents |
| --- | --- | --- |
| `~/.config/stc/settings-user.ini` | You | Your settings and key bindings, below: only what differs from the defaults. "Preferences: Settings" and "Preferences: Key Bindings" open it beside the defaults, in a window for the two, and create it when there is none. Edit this file by hand, and the themes. |
| `~/.config/stc/settings-default.ini` | Opening the settings | Every setting with its explanation and the default keys, for reference. It opens read-only, and STC writes it anew, so changes to it are lost. |
| `~/.config/stc/settings.ini.bak` | The first start of 0.7.2 | The settings file of 0.7.1 and before, as it was before STC reduced it to your changes |
| `~/.config/stc/keymap.ini.bak` | The first start of 0.6.6 | The key bindings file of earlier versions, kept after its lines moved to `[keys]` in the settings |
| `~/.config/stc/themes/` | Starting STC, and you | The [themes](#themes), a file each: those of STC and your own |
| `~/.config/stc/dictionary.txt` | STC up to 0.7.8 | Words you added then, one per line. They still count; new ones go to `added_words` in the settings. |
| `~/.config/stc/dictionaries/` | "Spelling: Add Dictionary…", or you | Your own [spelling dictionaries](#spelling), a `.dic` and an `.aff` file each |
| `~/.local/state/stc/session.ini` | Quitting | Open folder, tabs, layout, carets, terminals, the size of the panel with them, recent files and folders, and whether the side bar, its side, its hidden files and the minimap of each tab are shown |
| `NAME.project.stc`, where you save it | Changes in a project's window, and closing it | The same for one [project](GUIDE.md#projects), except the recent folders. It can be edited by hand while the project is closed; `format=1` and `folder=.` under `[project]` are enough for a new one. |
| `~/.local/state/stc/projects/ID/` | Projects | What a project has on this computer only: its unsaved text in `recovery/`, where its file was last, and `open` while it is. ID is the `id` in the file. |
| `~/.local/state/stc/last-project` | A project's window | The project that the next start without files opens again |
| `~/.local/state/stc/recovery/` | Typing | Journals of unsaved text, removed after a save or a discard |
| `~/.local/state/stc/python.ini` | Python commands | Per-project interpreter, type checker and trust choices, and where Copilot is off |
| `~/.local/share/stc/copilot/` | "Copilot…" | GitHub's server for [Copilot](GUIDE.md#copilot), the newest version and the one before. "Turn off Copilot" offers to remove it. The sign-in is the server's own, in `~/.config/github-copilot`. |
| `~/.local/state/stc/latex.ini` | LaTeX commands | Per-file main document, engine and trust choices |
| `~/.local/state/stc/searches.ini` | The find bar and Find in Files | The last 20 searches, replacements and entries of Where. Only you can read it. "Clear This List" in the arrow of a field empties its list. |
| `~/.local/state/stc/terminal-commands` | Terminals | The commands typed in them, one per line with the time and the folder, for suggestions. Only you can read it. "Terminal: Forget Remembered Commands" deletes it. |
| `~/.local/state/stc/history/` | Saves | The [local history](GUIDE.md#local-history): a folder for each file with its compressed copies. Only you can read it. |
| `~/.local/state/stc/inverse-search` | PDF viewer | Short-lived requests from the viewer's Shift+click |
| `~/.local/state/stc/starting` | Startup | Present only while a start is in progress, see below |
| `~/.local/state/stc/stc.log` | Warnings | GTK and STC warnings and errors with times. Rotated to `stc.log.1` at 1 MiB. |
| `~/.local/state/stc/crashes/crash-*.txt` | Crashes | Version, executable, signal and stack of each crash, with source lines added at the next start. The 20 newest are kept. |

`STC_CONFIG_DIR` and `STC_STATE_DIR` replace the two folders, for example to try a build with a throwaway configuration: `STC_CONFIG_DIR=/tmp/c STC_STATE_DIR=/tmp/s stc --new-instance notes.py`.

**Start guard.** STC writes `starting` before restoring the session and removes it once the first frame is painted and the restored tabs have loaded. If a start is interrupted, the next one moves `session.ini` to `session-skipped.ini` and opens an empty window, with a note. If that start is interrupted too, the following one also leaves the recovery journals alone, so a damaged journal cannot stop STC from starting. The journals are recovered at the next normal start. Neither step deletes anything.

**Crash reports.** After a crash, the next start says where the report is. Reports name only the executable, the signal and code addresses, never file contents or names. The log records warnings, not your text, but it can contain file paths.

**From keymap.ini.** Until 0.6.5 key bindings had a file of their own. When STC starts and finds `keymap.ini`, it copies your lines and comments to `[keys]` in `settings-user.ini`, renames the old file to `keymap.ini.bak` and says so. A command that `[keys]` already lists keeps that line. If you roll back to 0.6.5 or older, rename `keymap.ini.bak` to `keymap.ini` to have your keys there.

**Damaged project files.** One that STC cannot read, or that a newer version wrote, is shown as text with the reason and is not changed. After an interrupted start a project opens without its tabs, and the file as it was is kept as `skipped.project.stc` in its state folder.

**Damaged files.** A damaged `session.ini`, `python.ini` or `latex.ini` is ignored. For errors in `settings-user.ini` see below.

## Settings

Settings are in two files, as in Sublime Text. `settings-default.ini` holds every setting with its default value and explanation. `settings-user.ini` is yours and holds only what you want different: a line in it wins over the default for the same setting, and removing the line brings the default back. "Preferences: Settings", or `stc --settings`, opens both side by side in a window of their own, which all of STC shares; closing either file closes it, after asking about changes you have not saved. To change a setting, copy its line from the left to the right, under the same `[section]`, and save. Every open window follows at once. New versions can improve a default or add settings without touching your file.

**For one kind of file only.** `[editor]` holds for every file. The settings marked "per language" below can also be set for one kind of file, where they win over `[editor]`: write the same line under `[Python]`, `[LaTeX]`, `[BibTeX]`, `[INI]`, `[Markdown]`, `[reStructuredText]`, `[CSV]`, `[JSON]`, `[YAML]`, `[JavaScript]`, `[TypeScript]`, `[HTML]`, `[CSS]` or `[Plain text]`. This wraps long lines in LaTeX files only, and uses larger text in Markdown:

```ini
[LaTeX]
word_wrap=true

[Markdown]
font_size=13
```

**Errors.** STC checks `settings-user.ini` as you type: a section or setting that does not exist, a value that is not allowed, an unknown command or key. It underlines the line, and F8 lists the errors. A file with errors cannot be saved. A window lists the lines and what is wrong with each, and the text stays in the tab for you to correct. If another program saved the file with errors, a window says so when STC starts, or when you come back to STC while it is running. Until you correct them, those lines have their defaults and the rest of the file is in force.

**From earlier versions.** Up to 0.7.3 your file was called `settings.ini`. The first start of 0.7.4 renames it to `settings-user.ini`, with its contents as they are, and says so; a `settings.ini` beside a `settings-user.ini` is ignored. To go back to an older version, rename it back. Up to 0.7.1 the file listed every setting. The first start of a later version keeps the lines that differ from the defaults, with your own comments, and leaves the complete file beside it as `settings.ini.bak`. What STC does stays the same. A key binding that was commented out, which used to leave its command without keys, becomes an empty one such as `toggle_wrap=`. If you roll back to 0.7.1, it fills in the file again; rename `settings.ini.bak` if you prefer the old one.

| Key | Default | Meaning |
| --- | --- | --- |
| **[editor]** | | |
| `theme` | `Mariana` | Colours of the whole window: the name of a file in the [themes](#themes) folder, without `.ini`. "UI: Select Theme" and `toggle_theme` write it. |
| `font_face` | `DejaVu Sans Mono` | Per language. Editor font. STC brings DejaVu Sans Mono with it, for its own windows only; any installed font name works. |
| `font_size` | `11` | Per language. Points, 6–72. |
| `ruler` | `88` | Per language. Column of the vertical guide, 0 for none. [Hard Wrap](GUIDE.md#long-lines) breaks lines there. |
| `tab_size` | `4` | Per language. How many columns a tab and each level of indentation take, 1–16. |
| `translate_tabs_to_spaces` | `true` | Per language. Tab inserts spaces. |
| `detect_indentation` | `true` | Per language. Use the indentation the file already has. |
| `auto_indent` | `true` | Per language. New lines keep the indentation. |
| `word_wrap` | `false` | Per language. Show lines longer than the window in several rows, without changing the file. For files as they are opened; Alt+Z toggles it for one tab. |
| `highlight_line` | `true` | Per language. Shade the caret's line. |
| `indent_guides` | `true` | Per language. Thin vertical lines at each level of indentation. |
| `minimap` | `true` | Per language. Show the minimap at the right of the text. For files as they are opened; View > Minimap shows or hides it for one tab. |
| `line_numbers` | `true` | Per language. Number the lines at the left. |
| `fold_buttons` | `true` | Show arrows beside what can be [folded](GUIDE.md#folding), when the pointer is at the line numbers. |
| `scroll_past_end` | `true` | Per language. Scroll on until the last line is at the top of the window. |
| `auto_match_enabled` | `true` | Per language. Close brackets and quotes as they are typed, step over the closing one and put the pair around a selection. |
| `match_brackets` | `true` | Per language. Underline the bracket beside the caret and its partner, or else the closest pair around the caret. |
| `trim_trailing_white_space_on_save` | `false` | Per language. Remove the blanks at the end of every line when saving. |
| `ensure_newline_at_eof_on_save` | `false` | Per language. End the last line with a line end when saving, if it has none. |
| `spell_check` | `true` | Per language. Underline misspelled words and count them at the bottom. See [Spelling](#spelling) for what is checked. |
| `dictionaries` | `en_US;es_ES` | Per language. The dictionaries, separated by semicolons. A word is right if one of them has it. |
| `added_words` | | Words that are right for every dictionary, separated by semicolons. "Add … to Dictionary" writes them. |
| `ignored_words` | | The same, for "Ignore …". |
| `fallback_encoding` | `Windows-1252` | How to read files that are neither UTF-8 nor UTF-16 with a byte order mark: any name that `iconv -l` lists, such as `ISO-8859-2` or `Windows-1251`. They are saved the same way. |
| `hot_exit` | `true` | Keep unsaved buffers when the window closes, without asking. With `false`, closing asks what to do with unsaved buffers. |
| `remember_session` | `true` | Reopen the previous tabs and layout at startup. [Projects](GUIDE.md#projects) always do. |
| `mini_diff` | `true` | Mark changed lines left of the line numbers: green for added, orange for modified, a red wedge where lines were removed. In a git repository they are compared with git's index, so `git add` or a commit clears them; any other file is compared with its text as you opened it, so they stay after saving until you open it again. |
| **[files]** | | |
| `exclude_patterns` | empty | More paths to hide from the side bar, Go to File and Find in Files. `.gitignore` syntax, separated by semicolons. |
| `binary_patterns` | empty | More paths to show in the side bar but skip in Go to File and Find in Files. |
| `gitignore` | `true` | Skip what `.gitignore` and `.git/info/exclude` ignore. |
| `local_history` | `true` | Keep a copy of each file at every save. See [Local history](GUIDE.md#local-history). |
| `local_history_days` | `30` | For how many days, 1–3650. |
| **[sidebar]** | | |
| `font_size` | `0` | Points, 6–32. 0 is the size the desktop uses for its own text. The rows for processor, memory and disk follow it. |
| `follow_file` | `true` | Select the file being edited in the side bar, opening the folders it is in. Only for files in the project's folders; others leave the side bar as it is. |
| **[git]** | | |
| `show_status` | `true` | Show the branch at the bottom, with how many files have changes that are not committed, and mark those files in the side bar. |
| `click_command` | empty | What a click on the branch runs. Empty: nothing. `{repo}` is the folder of the repository, `{file}` the file being edited and `{branch}` the branch. For Sublime Merge: `smerge {repo}`. |
| **[terminal]** | | |
| `suggest_commands` | `true` | Suggest the rest of a command while it is typed, from those typed before. `false`: STC neither remembers commands nor reads the history of the shell. |
| `vertical_tabs` | `false` | Put the tabs of the terminals in a column at the left instead of on top. A right click on the bar with the tabs changes it too. |
| **[Python]** | | |
| `type_checker` | `ty` | `ty`, `pyright` or `none`. "Python: Choose Type Checker" overrides it for one project. |
| `ruff` | `true` | Lint, quick fixes, import sorting and formatting. |
| `format_on_save` | `true` | Format Python files with Ruff before each save. Needs Ruff: "Python: Install ty and Ruff…" installs it. When a save could not format, its message says why. |
| `sort_imports_on_save` | `true` | With `format_on_save`, also put the import statements in order. Ruff treats this as a fix, separate from formatting, and sorts as the project's own Ruff settings say. |
| `format_timeout_ms` | `1000` | Save unformatted if Ruff takes longer, 50–60000. |
| `auto_complete` | `true` | Open completion while typing. Without a type checker it offers the words of the open Python files, keywords and built-in names. |
| `show_signatures` | `true` | Show the arguments of the call while typing it. |
| `underline_names` | `true` | Underline the places where the name at the caret is used. |
| `ty_command`, `ruff_command`, `pyright_command` | empty | Full paths, when a tool is not on PATH or in the interpreter's environment. |
| `venv_tools` | `ask` | Whether ty, Ruff and Pyright copies inside a project's folder, such as `.venv/bin/ruff`, may run. `ask`: after you allow that project, from the Python status or "Python: Select Interpreter". `always`: in every project, including ones you have just downloaded. Tools on PATH, in `~/.local/bin` or named above always run. |
| `python_venv_path` | empty | A virtual environment, for every file: its folder, such as `~/work/.venv`, or the `python` in it. ty and Ruff installed in it run without asking, because you named it. Empty: the nearest `.venv` in the file's folder or above it, then `python3` on PATH. "Python: Select Interpreter" overrides both for one project. |
| `open_repl_in_group` | `true` | Where F5 and Ctrl+F4 open their tab: `true` for the next pane, if there is one, `false` for the current one, or a pane's number counted from 0. |
| `save_all_on_run` | `true` | Save every changed file before F5 runs one and before F4 opens a prompt, so that Python imports what the tabs show. With `false`, F5 saves only the file that it runs, and F4 saves nothing: save a module before you import it. |
| `view_auto_close` | `false` | Close a tab that runs Python as soon as it ends. |
| `history_arrows` | `true` | Up and Down step through a prompt's history. With `false`, Alt+P and Alt+N do. |
| **[Copilot]** | | |
| `enabled` | `false` | [GitHub Copilot](GUIDE.md#copilot), in every kind of file. "Copilot…" in the Tools menu sets it after saying what is sent to GitHub, and gets the server. |
| `automatic` | `true` | Suggest when typing pauses. `false`: only when Alt+Enter asks, which also spares the monthly limit of the free plan. |
| `command` | empty | A `copilot-language-server` of your own, by its full path or its name on PATH. Empty: the one STC downloaded, then one on PATH. |
| **[LaTeX]** | | |
| `engine` | `pdflatex` | `pdflatex`, `xelatex` or `lualatex`. A `% !TEX program =` line or "LaTeX: Choose Engine" overrides it. |
| `latexmk_command` | empty | Full path, when latexmk is not on PATH. |
| `viewer` | `auto` | `auto`, `okular`, `okular-flatpak`, `zathura`, `default` (desktop PDF application, no SyncTeX) or `command`. |
| `viewer_command` | empty | With `viewer=command`. `{pdf}`, `{line}`, `{column}` and `{tex}` are filled in. |
| `view_after_build` | `true` | Show the caret's place in the PDF after a successful build. |
| `build_panel` | `errors` | Open the build output `always`, on `errors` or `never`. |
| `auto_complete` | `true` | Lists after `\cite{`, `\ref{` and `\begin{`. |
| `show_previews` | `true` | Show the formula or the figure under the pointer as it will look, figures of Markdown and reStructuredText files too. |
| `ads_token` | empty | Your [token for ADS](https://ui.adsabs.harvard.edu/user/settings/token), to add [citations](GUIDE.md#latex) by its codes. It is sent to ADS only. |
| **[CSV]** | | |
| `autodetect` | `true` | Recognize tables in `.txt`, `.dat`, `.data`, `.cat`, `.out` and `.lst` files, and files without an extension, by their first 20 lines: five or more, all with the same number of fields. Files ending in `.csv`, `.ecsv`, `.tsv`, `.tab` and `.psv` are always tables. |
| `comment_prefix` | `#` | Lines that start with this are not part of the table. Empty: every line is. |
| `allow_newlines_in_fields` | `false` | A field in double quotes may go on in the next line, as RFC 4180 allows. |
| `show_hover` | `true` | Name the field under the pointer. |
| `ruler` | `0` | Tables take no ruler and no trimming of trailing white space from `[editor]`, only from `[CSV]`. |
| **[JSON]** | | |
| `check_errors` | `true` | Underline [what is wrong](GUIDE.md#json-yaml-and-web-files) in JSON files. A language server for them does it instead, if there is one. |
| **[YAML]** | | |
| `check_errors` | `true` | The same for YAML files. |

### Language servers

A section called `[server NAME]` has STC run a [language server](GUIDE.md#language-servers) for some kinds of files. There are none until you add them, by hand or with "Set Up Language Servers…". This one is for LaTeX:

```ini
[server texlab]
command=texlab
files=.tex;.bib;.sty;.cls
settings={"texlab": {"chktex": {"onOpenAndSave": true}}}
```

NAME is yours to choose and is what STC shows. Only `command` and `files` are needed:

| Setting | Meaning |
| --- | --- |
| `command` | The program and its arguments, with quotes as in a shell. A program without a path is looked for on `PATH` and in `~/.local/bin`, `~/.cargo/bin` and `~/go/bin`. It must speak LSP over its standard input and output. |
| `files` | The endings of its files, separated by `;`, or whole names such as `Makefile`. Python files cannot be here: their servers are in `[Python]`. |
| `language` | What the server calls these files (`languageId`). STC knows the usual ones; for others it sends the ending without its dot. |
| `root_files` | Names separated by `;`. The server's folder is the nearest one, from the file's upwards, that has one of them. Without this, or if none is found, it is the project folder, a folder with `.git`, or that of the file. |
| `auto_complete` | `false` leaves the list of names to Ctrl+Space. In LaTeX files, `auto_complete` of `[LaTeX]` counts too. |
| `settings` | The server's own settings: JSON in one line, with the names its manual gives. |
| `init_options` | The same, for servers that want them when they start (`initializationOptions`). |

A file uses the first two sections that list it. Both add problems and corrections, and the first that can answers the rest. A change takes effect when you save the settings. A project cannot name a server: only your own settings do.

## The window

The gear button at the bottom left, or F10, opens the menu, with the commands by topic and their keys. The settings and the key bindings are under Preferences. The button before it, at the corner, hides and shows the side bar; with the side bar on the right, it is at the right end of the bottom. A click on the name of the syntax changes the syntax of the file. Right-click the text for the usual editing commands and, in tables and plain text, those for tables. Right-click a tab to close it or others, or to show its file in a second pane (Split View), as in Sublime Text; the empty part of a tab bar has the menu of View > Layout for its pane. Right-click a file or folder in the side bar for its menu. These choices are remembered in `session.ini`, not in `settings-user.ini`:

| Choice | Default | Commands |
| --- | --- | --- |
| Side bar | Shown. Without a folder it offers "Add Folder…" and recent folders. Files have icons by type, from the FileIcons package for Sublime Text. | `toggle_sidebar` (Ctrl+K Ctrl+B, or the button at the bottom), `sidebar_left`, `sidebar_right`, `sidebar_switch_side` |
| Marks in the side bar | An orange dot: unsaved changes. M: changed since the last commit. N: new to git. !: a conflict. A closed folder with such files has a dot in the colour of what is in it. Resting the pointer on a row says it in words. | |
| Side bar folder | The project folder. The buttons above the tree go up a folder, to the home folder and back to the project; a folder's right-click menu can browse into it. Browsing changes neither the project nor its index. The file being edited is selected (`follow_file`); if you turn that off, `reveal_in_sidebar` selects it on request. | `reveal_in_sidebar` |
| Files of no folder | Listed above the folders, under the number of their pane, with a dot for unsaved changes. A click shows the tab, a middle click closes it and a right click has the tab's menu. They take at most two fifths of the side bar. | |
| Project folders | "Project: Add Folder to Project…" or the + above the folders puts more of them in the side bar, as in Sublime Text; dropping a folder on the window does the same. Go to File and Find in Files cover all of them, and their files are listed under the folder's name. Right-click an added folder to take it out, which leaves the disk as it is. "File: Open Folder…" starts over with one folder. | `add_folder`, `open_folder`, `close_folder` |
| Processor, memory and disk use | Shown at the foot of the side bar for the whole computer, read every two seconds. The disk is the one with the project, or the home folder without one: used and total space, read every half minute. The bars turn orange at 80% and red at 95%. | `toggle_monitor` |
| Terminal | Hidden. Below the editors, in tabs, with the shell that `$SHELL` names and the last 10,000 lines of each. The tabs are remembered with the session or project, with their folders and names. | `show_terminal` (Ctrl+T or Ctrl+\`), `new_terminal`, `open_terminal_here`, `name_terminal`, `close_terminals`; the button beside the gear |
| Messages | Hidden. In the terminal's place, or at its right while it is open: the last 1,000 messages of this window, until it closes. | `show_messages`, or a click on a message at the bottom |
| Hidden files in the side bar | Shown. When off, files and folders whose name starts with a dot are left out of the side bar. Go to File and Find in Files are not affected. | `toggle_hidden_files`; also in View and in the side bar's right-click menu |
| Minimap | Shown, or not, for each tab, beside the text of each pane at least 420 pixels wide, as a bar in its syntax colour for each run of text. It marks the selection, find highlights or the occurrences of a double-clicked word, and errors, warnings and notes at the left edge with an underline. Click or drag it to scroll; the wheel scrolls the text. The scrollbar is right of it. Find Results and tabs that run Python have one too; large files have none. | `toggle_minimap` |
| Panes | One. Up to eight, as in Sublime's Origami package: a new pane splits the focused one in half on the chosen side and starts with an empty tab, and the focus stays. Going to, moving or cloning a file to a side with no pane makes one. Closing a pane moves its tabs into its neighbour. A pane left without tabs is still empty after a restart. The dividers' positions are remembered. | `create_pane_left`/`right`/`up`/`down` (Ctrl+K Ctrl+arrow), `travel_to_pane_*` (Ctrl+K arrow), `carry_file_to_pane_*` (Ctrl+K Shift+arrow), `clone_file_to_pane_*` (Ctrl+K Alt+arrow), `create_pane_with_file_*` (Ctrl+K Ctrl+Alt+arrow), `destroy_pane_*` (Ctrl+K Ctrl+Shift+arrow), `close_group`, `zoom_pane`, `unzoom_pane`. The presets `layout_single` … `layout_grid` remain on Alt+Shift+1–5, 8 and 9 and in the palette. |

Typing or pasting into a pane that has no tabs starts a new untitled file there, as in Sublime Text. The + at the right of each tab bar, or a double click on its empty part, opens a new tab in that pane.

Drop files from a file manager on a pane's text or tab bar to open them there, even when another pane already shows them. On a tab bar they go where the tabs slide apart. A folder joins the project. The files are never moved or changed by the drop.

The bottom of the window shows, from the right of the syntax: what the language tools say, the lines, words and characters of the file, the caret's line and column, the git branch with the number of files that have changes, the number of misspelled words, the indentation and the encoding. What the last command says takes the place of the counts for some seconds, and a click on it lists the messages before it. A word is what has white space around it, and characters include spaces and the ends of lines. Files over 256 KiB are counted when typing pauses. A click on the misspelled words goes to the next one, and a click on the branch runs `click_command`. The branch is that of the repository of the file being edited; it is read again after a save, when files in the side bar change and when you come back to the window.

## Themes

A theme is a file of names and colours in `~/.config/stc/themes/`, called `NAME.ini`. STC puts its own there, with a comment on what each colour is for: `Mariana`, `Solarized Light`, `Solarized Dark`, `Catppuccin Mocha`, `Catppuccin Macchiato`, `Catppuccin Frappe`, `Catppuccin Latte`, `Dracula`, `Gruvbox Dark`, `Gruvbox Light`, `Monokai`, `Nord`, `One Dark`, `One Light`, `Tokyo Night` and `Tokyo Night Light`.

- "UI: Select Theme", also under Preferences, lists them. The window shows the selected one; Enter keeps it and Escape goes back.
- "UI: Edit Theme" opens the file of the theme in use. What you save shows at once in every window, and a line that is not a colour is underlined.
- "UI: Switch between Dark and Light Theme" goes to the light or dark relative of the theme in use, such as from Gruvbox Dark to Gruvbox Light. Without one it goes to Mariana or Solarized Light.
- For a theme of your own, copy a file under another name. It may have only the colours you want to change: the others are as in Mariana, or as in Solarized Light when `background` under `[page]` is light.

```ini
[page]
background=#101820

[code]
keyword=#ff9f80
same_name=#7ee06b
```

`[interface]` is the window around the text, `[signs]` problems and changed lines, `[page]` and `[code]` the text of most files, `[table]` the columns of a table, and `[markdown]` the page of Markdown and `.txt` files, which is light in the dark themes too: copy the colours of `[page]` there for a dark one. A new version of STC brings its files up to date unless you changed them. Delete one to have the original again.

## Spelling

Misspelled words are underlined once typing pauses. What is checked depends on the file:

| File | Checked |
| --- | --- |
| Plain text (`.txt` and similar, files such as `README`, and new files) | All of it |
| LaTeX | The prose, without commands, maths, comments, citation keys and code environments |
| Markdown | The prose, without code, links' addresses and HTML |
| reStructuredText | The prose, without code, directives, roles, targets and comments |
| Python | Comments and docstrings, without the names that the code uses |

Acronyms, words with digits or inner capitals, addresses and paths are skipped everywhere. A right click on a word, or Ctrl+., lists suggestions, "Add … to Dictionary" and "Ignore …", which keep the word in your settings, for every dictionary and window. Take it out of `added_words` or `ignored_words` there to have it marked again. Ctrl+F6 and Ctrl+Shift+F6 go to the next and the previous misspelled word. "Spelling: Toggle Spell Check" turns it off until STC closes, `spell_check=false` for good.

English (`en_US`) and Spanish (`es_ES`) come with STC and are used together. Other dictionaries are pairs of files in Hunspell's format, as in Sublime Text: `NAME.dic` with the words and `NAME.aff` with the rules. To add one:

- "Spelling: Add Dictionary…" takes a `.dic` file, copies it and its `.aff` into `~/.config/stc/dictionaries/` and starts to use it. The files of [LibreOffice](https://github.com/LibreOffice/dictionaries) and of the [Sublime Text dictionaries](https://github.com/titoBouzout/Dictionaries) both work.
- Put the files in that folder yourself, in folders of their own if you like, or install a package such as `hunspell-fr`. STC also finds the dictionaries of the system.

"Spelling: Choose Dictionaries…" lists all that were found and turns each on or off, which changes `dictionaries` in your settings. Under `[LaTeX]` or another language that line holds for that language only, and `% !TEX spellcheck = de_DE` in the first lines of a LaTeX file for that file. Spelling needs the Hunspell library, `libhunspell-1.7-0` on Ubuntu, which most desktops have.

## Find in Files

The Where field takes any number of these, separated by commas:

| Where | Searches |
| --- | --- |
| empty, `<open folders>` or `<project>` | The files of every project folder; the open files when no folder is open |
| `src/`, `/src` | That folder of the project |
| `~/data`, `/etc/fonts`, `~/notes.txt` | Any folder or file on the disk |
| `<open files>`, `<current file>` | Those files |
| `*.py`, `test_*` | Of the places above, only files whose name, or a folder on their path, matches |
| `-build/`, `-*.csv` | Leaves these out |

Places add up and patterns narrow them: `src/, ~/data, *.py, -old/` searches the Python files of both folders, except those in folders named `old`. Folders outside the project follow the same `exclude_patterns`, `binary_patterns` and `gitignore` settings as the project. A folder that does not exist is reported instead of searched. The "…" button adds folders, files and patterns, or clears the field. The ≡ button shows two lines around each match, which is off at first.

## Key bindings

A line under `[keys]` in `settings-user.ini` says what keys a command has, in place of its default ones. `settings-default.ini` lists those, except the ones that every program has, such as Ctrl+S, Ctrl+Z, Ctrl+F or Alt+1 to 9; the table below has them all. If your keys are also the default of another command, yours win. For example:

```ini
[keys]
# Two alternatives; the second is a sequence of two chords.
save=ctrl+s, ctrl+k ctrl+s
# This command has no keys.
toggle_wrap=
```

Modifiers are `ctrl`, `shift`, `alt` and `super`. Keys are letters, digits, punctuation (`ctrl+/`, `ctrl+]`, `ctrl+=`), `f1`–`f12`, `enter`, `escape`, `tab`, `space`, `backspace`, `delete`, `insert`, `home`, `end`, `page_up`, `page_down`, the arrows (`up`, `down`, `left`, `right`), `plus`, `minus`, `comma`, `period`, `kp_add`, `kp_subtract`, `break` and `pause`, or any GDK key name. Where a sign takes Shift on your keyboard, leave it out: `ctrl++` is Ctrl and whatever types `+`. The command palette shows each command's current keys.

Lines that conflict are underlined in orange, and saving them says what happens:

- **Keys that another command has by default.** Your line wins and the other command loses those keys. To have no warning, give the other command other keys, or none with `command=`. If your keys are the start of a sequence, such as `ctrl+k`, every command whose keys start with them loses them.
- **Two of your lines with the same keys**, or one with the start of the other's. Only one of the commands can run, and the message says which one and on what line it is.

The defaults follow the Sublime Text setup STC was designed around: F4 and Ctrl+F4 open a Python prompt, F5 and Ctrl+F5 run the file, F6 and Shift+F6 step through results, F8 and Shift+F8 list and step through problems, Ctrl+Shift+B inserts `breakpoint()`, Ctrl+4 and Ctrl+Shift+4 comment, and Super+Shift+W wraps. Up to 0.6.8 some of these needed "Preferences: Apply Personal Preset…", which is gone. Keys already in your `[keys]` section stay as they are.

### Commands

Commands without keys run from the palette (Ctrl+Shift+P) or after you give them keys.

<!-- commands: generated by python3 tests/docs.py --write -->
| Command | Palette title | Default keys |
| --- | --- | --- |
| `new_file` | File: New File | `ctrl+n` |
| `open_file` | File: Open… | `ctrl+o` |
| `save` | File: Save | `ctrl+s` |
| `save_as` | File: Save As… | `ctrl+shift+s` |
| `save_all` | File: Save All |  |
| `revert` | File: Revert to Disk Version |  |
| `compare_with_disk` | File: Compare With Disk Version |  |
| `close_tab` | File: Close Tab | `ctrl+w` |
| `close_all` | File: Close All Tabs |  |
| `close_other_tabs` | File: Close Other Tabs |  |
| `close_to_right` | File: Close Tabs to the Right |  |
| `close_unmodified` | File: Close Unmodified Tabs |  |
| `close_unmodified_to_right` | File: Close Unmodified Tabs to the Right |  |
| `close_deleted_files` | File: Close Tabs with Deleted Files |  |
| `copy_path` | File: Copy Path |  |
| `reopen_closed` | File: Reopen Closed Tab | `ctrl+shift+t` |
| `open_folder` | File: Open Folder… |  |
| `add_folder` | Project: Add Folder to Project… |  |
| `open_recent_folder` | File: Open Recent Folder… |  |
| `close_folder` | File: Close Folder |  |
| `new_project` | Project: New Project |  |
| `open_project` | Project: Open Project… |  |
| `open_recent_project` | Project: Open Recent Project… |  |
| `save_project` | Project: Save Project |  |
| `save_project_as` | Project: Save Project As… |  |
| `close_project` | Project: Close Project |  |
| `quit` | File: Quit | `ctrl+q` |
| `restart` | STC: Restart |  |
| `about` | STC: About |  |
| `next_tab` | Tabs: Next | `ctrl+tab`, `ctrl+page_down` |
| `previous_tab` | Tabs: Previous | `ctrl+shift+tab`, `ctrl+page_up` |
| `move_tab_left` | Tabs: Move Left | `ctrl+shift+page_up` |
| `move_tab_right` | Tabs: Move Right | `ctrl+shift+page_down` |
| `show_next_beside` | Tabs: Show Next Tab Side by Side |  |
| `show_previous_beside` | Tabs: Show Previous Tab Side by Side |  |
| `show_alone` | Tabs: Show Only This Tab |  |
| `layout_single` | Layout: Single | `alt+shift+1` |
| `layout_columns` | Layout: Columns: 2 | `alt+shift+2` |
| `layout_columns_3` | Layout: Columns: 3 | `alt+shift+3` |
| `layout_columns_4` | Layout: Columns: 4 | `alt+shift+4` |
| `layout_rows` | Layout: Rows: 2 | `alt+shift+8` |
| `layout_rows_3` | Layout: Rows: 3 | `alt+shift+9` |
| `layout_grid` | Layout: Grid: 4 | `alt+shift+5` |
| `create_pane_left` | Layout: New Pane Left | `ctrl+k ctrl+left` |
| `create_pane_right` | Layout: New Pane Right | `ctrl+k ctrl+right` |
| `create_pane_up` | Layout: New Pane Above | `ctrl+k ctrl+up` |
| `create_pane_down` | Layout: New Pane Below | `ctrl+k ctrl+down` |
| `create_pane_with_file_left` | Layout: Move File to New Pane Left | `ctrl+k ctrl+alt+left` |
| `create_pane_with_file_right` | Layout: Move File to New Pane Right | `ctrl+k ctrl+alt+right` |
| `create_pane_with_file_up` | Layout: Move File to New Pane Above | `ctrl+k ctrl+alt+up` |
| `create_pane_with_file_down` | Layout: Move File to New Pane Below | `ctrl+k ctrl+alt+down` |
| `travel_to_pane_left` | Layout: Go to Pane Left | `ctrl+k left` |
| `travel_to_pane_right` | Layout: Go to Pane Right | `ctrl+k right` |
| `travel_to_pane_up` | Layout: Go to Pane Above | `ctrl+k up` |
| `travel_to_pane_down` | Layout: Go to Pane Below | `ctrl+k down` |
| `carry_file_to_pane_left` | Layout: Move File to Pane Left | `ctrl+k shift+left` |
| `carry_file_to_pane_right` | Layout: Move File to Pane Right | `ctrl+k shift+right` |
| `carry_file_to_pane_up` | Layout: Move File to Pane Above | `ctrl+k shift+up` |
| `carry_file_to_pane_down` | Layout: Move File to Pane Below | `ctrl+k shift+down` |
| `clone_file_to_pane_left` | Layout: Clone File to Pane Left | `ctrl+k alt+left` |
| `clone_file_to_pane_right` | Layout: Clone File to Pane Right | `ctrl+k alt+right` |
| `clone_file_to_pane_up` | Layout: Clone File to Pane Above | `ctrl+k alt+up` |
| `clone_file_to_pane_down` | Layout: Clone File to Pane Below | `ctrl+k alt+down` |
| `destroy_pane_left` | Layout: Remove Pane to the Left | `ctrl+k ctrl+shift+left` |
| `destroy_pane_right` | Layout: Remove Pane to the Right | `ctrl+k ctrl+shift+right` |
| `destroy_pane_up` | Layout: Remove Pane Above | `ctrl+k ctrl+shift+up` |
| `destroy_pane_down` | Layout: Remove Pane Below | `ctrl+k ctrl+shift+down` |
| `zoom_pane` | Layout: Zoom Pane |  |
| `unzoom_pane` | Layout: Even Out Panes |  |
| `close_group` | Layout: Close Pane |  |
| `focus_group_1` | Layout: Go to Pane 1 | `ctrl+1` |
| `focus_group_2` | Layout: Go to Pane 2 | `ctrl+2` |
| `focus_group_3` | Layout: Go to Pane 3 | `ctrl+3` |
| `focus_group_4` | Layout: Go to Pane 4 |  |
| `move_to_group_1` | Layout: Move File to Pane 1 | `ctrl+shift+1` |
| `move_to_group_2` | Layout: Move File to Pane 2 | `ctrl+shift+2` |
| `move_to_group_3` | Layout: Move File to Pane 3 | `ctrl+shift+3` |
| `move_to_group_4` | Layout: Move File to Pane 4 |  |
| `clone_view` | Layout: New View into File (Other Pane) |  |
| `jump_back` | Go: Back | `alt+-` |
| `jump_forward` | Go: Forward | `alt+shift+-` |
| `toggle_bookmark` | Bookmarks: Toggle Bookmark | `ctrl+f2` |
| `next_bookmark` | Bookmarks: Next Bookmark | `f2` |
| `previous_bookmark` | Bookmarks: Previous Bookmark | `shift+f2` |
| `select_bookmarks` | Bookmarks: Carets at All Bookmarks | `alt+shift+f2` |
| `clear_bookmarks` | Bookmarks: Clear Bookmarks | `ctrl+shift+f2` |
| `undo` | Edit: Undo | `ctrl+z` |
| `redo` | Edit: Redo | `ctrl+shift+z`, `ctrl+y` |
| `cut` | Edit: Cut |  |
| `copy` | Edit: Copy |  |
| `paste` | Edit: Paste |  |
| `paste_and_indent` | Edit: Paste and Indent | `ctrl+shift+v` |
| `paste_from_history` | Edit: Paste from History… | `ctrl+k ctrl+v` |
| `expand_selection` | Selection: Expand Selection | `ctrl+shift+a` |
| `shrink_selection` | Selection: Shrink Selection | `ctrl+alt+shift+a` |
| `fold` | View: Fold | `ctrl+shift+[`, `ctrl+k ctrl+h` |
| `unfold` | View: Unfold | `ctrl+shift+]`, `ctrl+k ctrl+e` |
| `fold_all` | View: Fold All | `ctrl+k ctrl+1` |
| `unfold_all` | View: Unfold All | `ctrl+k ctrl+j`, `ctrl+k ctrl+0` |
| `select_all` | Selection: Select All |  |
| `escape` | Edit: Single Selection / Close Panel | `escape` |
| `newline` | Edit: Insert Newline | `enter` |
| `insert_line_after` | Edit: Insert Line After | `ctrl+enter` |
| `insert_line_before` | Edit: Insert Line Before | `ctrl+shift+enter` |
| `undo_selection` | Selection: Undo Selection | `ctrl+u` |
| `select_next` | Selection: Add Next Occurrence | `ctrl+d` |
| `skip_next` | Selection: Skip to Next Occurrence | `ctrl+k ctrl+d` |
| `select_all_matches` | Selection: Select All Occurrences | `alt+f3` |
| `split_selection` | Selection: Split into Lines | `ctrl+shift+l` |
| `add_caret_above` | Selection: Add Caret Above | `ctrl+alt+up`, `alt+shift+up` |
| `add_caret_below` | Selection: Add Caret Below | `ctrl+alt+down`, `alt+shift+down` |
| `select_line` | Selection: Expand to Line | `ctrl+l` |
| `toggle_comment` | Edit: Toggle Comment | `ctrl+/`, `ctrl+4` |
| `toggle_block_comment` | Edit: Toggle Block Comment | `ctrl+shift+/`, `ctrl+shift+4` |
| `duplicate` | Edit: Duplicate Line or Selection | `ctrl+shift+d` |
| `delete_line` | Edit: Delete Line | `ctrl+shift+k` |
| `move_line_up` | Edit: Move Line Up | `ctrl+shift+up` |
| `move_line_down` | Edit: Move Line Down | `ctrl+shift+down` |
| `join_lines` | Edit: Join Lines | `ctrl+j` |
| `indent` | Edit: Indent | `ctrl+]` |
| `unindent` | Edit: Unindent | `ctrl+[` |
| `upper_case` | Edit: Convert to Upper Case | `ctrl+k ctrl+u` |
| `lower_case` | Edit: Convert to Lower Case | `ctrl+k ctrl+l` |
| `insert_breakpoint` | Python: Insert breakpoint() | `ctrl+shift+b` |
| `trim_whitespace` | Edit: Trim Trailing White Space |  |
| `toggle_hard_wrap` | Edit: Toggle Hard Wrap |  |
| `apply_hard_wrap` | Edit: Apply Hard Wrap to Selection | `alt+q` |
| `find` | Find: Find… | `ctrl+f` |
| `replace` | Find: Replace… | `ctrl+h` |
| `find_next` | Find: Next | `f3` |
| `find_previous` | Find: Previous | `shift+f3` |
| `find_under` | Find: Find Selected Text | `ctrl+f3` |
| `find_all` | Find: Select All Matches |  |
| `find_in_selection` | Find: Only in Selection |  |
| `replace_all` | Find: Replace All |  |
| `goto_line` | Go to Line… | `ctrl+g` |
| `goto_anything` | Go to File… | `ctrl+p` |
| `goto_symbol` | Go to Symbol… | `ctrl+r` |
| `goto_project_symbol` | Go to Symbol in Project… | `ctrl+shift+r` |
| `find_in_files` | Find: Find in Files… | `ctrl+shift+f` |
| `cancel_search` | Find: Cancel Find in Files |  |
| `next_result` | Find: Next Result | `f6` |
| `previous_result` | Find: Previous Result | `shift+f6` |
| `command_palette` | Command Palette | `ctrl+shift+p` |
| `toggle_sidebar` | View: Toggle Side Bar | `ctrl+k ctrl+b` |
| `sidebar_left` | View: Side Bar on the Left |  |
| `sidebar_right` | View: Side Bar on the Right |  |
| `sidebar_switch_side` | View: Move Side Bar to the Other Side |  |
| `focus_sidebar` | View: Focus Side Bar |  |
| `toggle_hidden_files` | View: Toggle Hidden Files |  |
| `toggle_monitor` | View: Toggle CPU, Memory and Disk |  |
| `toggle_minimap` | View: Toggle Minimap |  |
| `select_theme` | UI: Select Theme |  |
| `edit_theme` | UI: Edit Theme |  |
| `toggle_theme` | UI: Switch between Dark and Light Theme |  |
| `show_terminal` | View: Show Terminal | `ctrl+t`, `ctrl+``, `ctrl+dead_grave` |
| `new_terminal` | View: New Terminal |  |
| `open_terminal_here` | File: Open Terminal Here |  |
| `toggle_terminal_tabs` | Terminal: Stack Tabs Vertically |  |
| `name_terminal` | Terminal: Change Name… |  |
| `close_terminals` | Terminal: Close All Tabs |  |
| `forget_terminal_commands` | Terminal: Forget Remembered Commands |  |
| `show_messages` | View: Show Messages |  |
| `open_menu` | View: Open Menu | `f10` |
| `reveal_in_sidebar` | File: Reveal in Side Bar |  |
| `refresh_folders` | Project: Refresh Folders |  |
| `toggle_wrap` | View: Toggle Word Wrap | `alt+z`, `super+shift+w` |
| `zoom_in` | View: Zoom In | `ctrl++`, `ctrl+=`, `ctrl+kp_add` |
| `zoom_out` | View: Zoom Out | `ctrl+minus`, `ctrl+kp_subtract` |
| `zoom_reset` | View: Reset Zoom | `ctrl+0` |
| `indent_spaces` | Indentation: Indent Using Spaces |  |
| `indent_tabs` | Indentation: Indent Using Tabs |  |
| `tab_width_2` | Indentation: Tab Width 2 |  |
| `tab_width_4` | Indentation: Tab Width 4 |  |
| `tab_width_8` | Indentation: Tab Width 8 |  |
| `encoding_utf_8` | Save with Encoding: UTF-8 |  |
| `encoding_utf_8_bom` | Save with Encoding: UTF-8 with BOM |  |
| `encoding_utf_16_le` | Save with Encoding: UTF-16 LE |  |
| `encoding_utf_16_be` | Save with Encoding: UTF-16 BE |  |
| `encoding_windows_1252` | Save with Encoding: Windows-1252 |  |
| `encoding_iso_8859_1` | Save with Encoding: ISO-8859-1 |  |
| `encoding_iso_8859_15` | Save with Encoding: ISO-8859-15 |  |
| `line_endings_lf` | Line Endings: Unix (LF) |  |
| `line_endings_crlf` | Line Endings: Windows (CRLF) |  |
| `python_run` | Python: Run File | `f5`, `ctrl+f5` |
| `python_repl` | Python: New Prompt | `f4`, `ctrl+f4` |
| `python_interrupt` | Python: Interrupt (Ctrl+C) |  |
| `python_kill` | Python: End Process |  |
| `repl_clear` | Python: Clear Output |  |
| `traceback_location` | Python: Go to Traceback Location |  |
| `complete` | Complete | `ctrl+space` |
| `show_signature` | Python: Show Arguments of the Call | `ctrl+shift+space` |
| `run_cell` | Python: Run Selection or Cell | `f9` |
| `run_cell_advance` | Python: Run Cell and Go to Next | `shift+f9` |
| `show_hover` | Show Type and Documentation, or Preview | `ctrl+k ctrl+i` |
| `goto_definition` | Go to Definition | `f12` |
| `find_references` | Find References | `shift+f12` |
| `show_problems` | Show Problems in File | `f8` |
| `next_problem` | Next Problem in File | `shift+f8` |
| `previous_problem` | Previous Problem in File |  |
| `quick_fix` | Quick Fix or Spelling Suggestions | `ctrl+.` |
| `organize_imports` | Python: Organize Imports |  |
| `format_file` | Format File | `ctrl+k ctrl+f` |
| `select_interpreter` | Python: Select Interpreter |  |
| `choose_type_checker` | Python: Choose Type Checker |  |
| `install_python_tools` | Python: Install ty and Ruff… |  |
| `restart_language_servers` | Restart Language Servers |  |
| `language_server_log` | Show Language Server Log |  |
| `copilot` | Copilot… |  |
| `copilot_suggest` | Copilot: Suggest Now | `alt+enter` |
| `set_up_servers` | Set Up Language Servers… |  |
| `csv_separator` | CSV: Choose Separator… |  |
| `csv_selected_separator` | CSV: Use Selected Text as Separator |  |
| `csv_align` | CSV: Align Columns |  |
| `csv_shrink` | CSV: Shrink Columns |  |
| `csv_check` | CSV: Find Errors |  |
| `csv_query` | CSV: Query with SQL… |  |
| `build` | LaTeX: Build | `ctrl+b`, `f7` |
| `cancel_build` | LaTeX: Cancel Build | `ctrl+break`, `ctrl+pause`, `ctrl+alt+c` |
| `toggle_build_output` | LaTeX: Show or Hide Build Output |  |
| `next_build_problem` | LaTeX: Next Build Problem |  |
| `previous_build_problem` | LaTeX: Previous Build Problem |  |
| `forward_search` | LaTeX: Show in PDF (SyncTeX) | `ctrl+alt+j` |
| `view_pdf` | LaTeX: Open PDF |  |
| `add_citation` | LaTeX: Add Citation from DOI, arXiv or ADS… | `ctrl+k ctrl+c` |
| `inverse_search_setup` | LaTeX: Set Up Inverse Search (PDF to Source) |  |
| `set_main_document` | LaTeX: Set Main Document |  |
| `choose_engine` | LaTeX: Choose Engine |  |
| `trust_latex_project` | LaTeX: Trust Project Build Configuration |  |
| `open_build_log` | LaTeX: Open TeX Log |  |
| `spelling_toggle` | Spelling: Toggle Spell Check |  |
| `next_misspelled` | Spelling: Next Misspelled Word | `ctrl+f6` |
| `previous_misspelled` | Spelling: Previous Misspelled Word | `ctrl+shift+f6` |
| `spelling_suggestions` | Spelling: Suggestions |  |
| `spelling_dictionaries` | Spelling: Choose Dictionaries… |  |
| `add_dictionary` | Spelling: Add Dictionary… |  |
| `toggle_inline_diff` | Changes: Show or Hide the Old Text | `ctrl+k ctrl+/` |
| `revert_hunk` | Changes: Revert Change | `ctrl+k ctrl+z` |
| `local_history` | File: Local History… |  |
| `forget_local_history` | File: Delete Local History of This File |  |
| `blame_line` | Git: Who Changed This Line | `ctrl+k ctrl+g` |
| `open_git_program` | Git: Open Repository in Program |  |
| `open_settings` | Preferences: Settings |  |
| `open_keymap` | Preferences: Key Bindings |  |
| `select_tab_1` | (not in the palette) Tab 1 | `alt+1` |
| `select_tab_2` | (not in the palette) Tab 2 | `alt+2` |
| `select_tab_3` | (not in the palette) Tab 3 | `alt+3` |
| `select_tab_4` | (not in the palette) Tab 4 | `alt+4` |
| `select_tab_5` | (not in the palette) Tab 5 | `alt+5` |
| `select_tab_6` | (not in the palette) Tab 6 | `alt+6` |
| `select_tab_7` | (not in the palette) Tab 7 | `alt+7` |
| `select_tab_8` | (not in the palette) Tab 8 | `alt+8` |
| `select_tab_9` | (not in the palette) Last tab | `alt+9` |
<!-- /commands -->

## Environment variables

| Variable | Effect |
| --- | --- |
| `STC_CONFIG_DIR`, `STC_STATE_DIR` | Replace `~/.config/stc` and `~/.local/state/stc`. |
| `STC_TRACE=1` | Print timing and event traces to stderr, as the tests and benchmarks use. |
| `STC_PLAIN=1`, `STC_WRAP=1` | Turn off highlighting, or turn on wrap, for every file. Used by the benchmarks to isolate costs. |
| `STC_CITATION_SERVER` | An address that stands for doi.org, arXiv and ADS, for the tests. |
| `STC_COPILOT_SERVER` | An address that stands for registry.npmjs.org when Copilot's server is downloaded, for the tests. |
| `VIRTUAL_ENV` | An active virtual environment is offered first in "Python: Select Interpreter". |
