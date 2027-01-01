# Using STC

How each part of STC behaves. [CONFIGURATION.md](CONFIGURATION.md) lists every setting, command and file location.

## Opening and saving

```sh
./stc examples/orbit.py examples/orbit.tex
./stc notes.tex:40:3        # Open at line 40, column 3. A missing file opens as a new one.
./stc ~/paper               # Open a folder in the side bar.
./stc ~/paper ~/paper/main.tex
./stc ~/paper/paper.project.stc   # Open a project in its own window.
./stc --new-instance a.py   # A separate process with no session.
./stc --no-project          # The window without a project.
./stc --in-project a.py     # In the open project that has the file's folder.
./stc --settings            # The settings beside their defaults.
```

A file opened while STC runs, from a terminal or the file manager, goes to the window you used last, in its selected pane, whether that is a [project's](#projects) or not. If STC is closed, the project shown last opens with the file in it. A folder goes to the plain window. "File: Open Folder…" replaces the folders of a window while its tabs stay open. Saving replaces the file in place: STC writes a temporary file beside it, flushes it, then renames it over the original, so a crash leaves either the old or the new contents. It keeps permissions and the owner, saves through symbolic links to their target, and asks first if the file changed on disk, can no longer be read, or has other hard links. It writes the text as it was when you asked, whatever you type before it is done. If you use Save As over a file that is open in another tab, that tab goes, or shows the saved text if it is in another pane. If it has unsaved changes, nothing is saved, and STC shows you that tab. What you type there while the file is being replaced stays in an untitled tab. If another program moved or renamed an open file, its tab takes the new name when you open the file by it, and keeps your changes.

If another program deletes or moves the file of a tab, the tab gets a red line and a red dot in place of its ×, as in Sublime Text. Ctrl+S writes the file again, and closing the tab asks first, because no other copy of the text may be left. The tab also comes back after a restart. If the file returns, the tab shows it, unless you have changes of your own. STC sees it at once in the folders that are open in the side bar, and elsewhere when you go back to its window. F5, Ctrl+B and "Save All" do not write such files again unless you changed their text, and "Save All" says which ones it left out. "File: Close Tabs with Deleted Files" closes the tabs without a question, except those with your changes.

Unsaved text is journaled to `~/.local/state/stc/recovery/` within a second of typing. Closing the window keeps unsaved buffers without asking (`hot_exit`), and the next launch restores tabs, layout, carets and those buffers. After a crash the next launch recovers the journaled text. If the file changed on disk in the meantime, STC opens the disk version beside the recovered text and asks before overwriting. It also asks if the last edits could not be recovered, as the disk itself may have damaged them. If the text cannot be read at all, the file stays as it is: save again to retry, or close the tab to use the file. If that folder cannot be used, STC says so when it starts, and closing the window asks what to do with unsaved text. "Unsaved text not kept" at the bottom means that unsaved text is not protected at the moment, because of that or of a full disk or lack of memory. Point at it to see why. It goes away once the text is kept.

## The window

The gear button at the bottom left, or F10, opens the menu, which lists the commands by topic with their keys. The button before it, or at the right end when the side bar is on the right, hides and shows the side bar. A new pane splits the focused one in half on the side you choose and starts with an empty tab, as the Origami package does in Sublime; the panes that are not selected have darker tabs and another shade of page, as in Sublime. View > Layout lists the pane commands, and so does a right click on the empty part of a pane's tab bar. A right click on a tab has Sublime's menu for tabs. The + at the right of each tab bar, or a double click on the bar's empty part, opens a new tab in that pane. Drag a tab along its bar to reorder it, or onto another pane's tab bar or text to move it there; the tabs slide apart where it would land. Ctrl+click on a tab shows it [beside the current one](#tabs-side-by-side). Files dropped from a file manager open in the pane they are dropped on, and a folder joins the project. The colours are Mariana, Sublime's default scheme, Solarized Light or a [theme of your own](CONFIGURATION.md#themes): "UI: Select Theme" shows each one while you choose, and changes them in every open window. The selected tab is teal in the pane with the focus and lighter than the rest in the others, and a tab with unsaved changes is underlined in orange. The side bar is shown from the start; without a folder it offers "Add Folder…" and recent folders. Its foot shows the processor, memory and disk use of the whole computer; View > CPU, Memory and Disk in Side Bar hides it. Each pane shows a minimap beside its text, drawn as coloured bars rather than tiny letters, with the selection, find highlights, occurrences of a double-clicked word and diagnostics marked: click or drag it to scroll. The scrollbar sits right of the minimap, at the window's edge. Panes narrower than 420 pixels and large files show none. Typing or pasting into a pane without tabs starts a new file there. The side bar's visibility and side, the minimap and the layout are remembered with the session. DejaVu Sans Mono comes with STC as the editor font; `font_face` picks another. See [CONFIGURATION.md](CONFIGURATION.md#the-window).

### Tabs side by side

Ctrl+click on a tab shows it beside the current one, as in Sublime Text, and Ctrl+click on one that is shown takes it away. Up to eight fit in a pane, in the order of their tabs, and each can be scrolled and edited. A click in a text goes to it, and so do Ctrl+Tab and Alt+1…9 to a tab that is shown. A plain click on a tab shows that one alone, and so does opening another file. If you close one, the others stay. They come back after a restart. In Go to File (Ctrl+P), Shift+Enter or Shift+click opens a file beside the ones that are shown.

The palette has "Tabs: Show Next Tab Side by Side", "Tabs: Show Previous Tab Side by Side" and "Tabs: Show Only This Tab". They have no keys of their own, because Sublime's begin with Ctrl+J, which joins lines in STC. You can [give them some](#settings-and-keys).

## Terminal

Ctrl+T or Ctrl+\`, the button beside the gear, "View: Show Terminal" or the View menu shows a terminal below the editors, with your own shell. The first one starts in the project's folder that has the file being edited; without a project it starts in the file's folder, and without a file in the home folder. "Open Terminal Here" starts one in the folder of a file: it is in the right-click menu of files and folders in the side bar, of tabs and of the text. If a terminal is already waiting in that folder, it is shown instead. The + opens another one beside it, and each tab names the folder its shell is in and the program it runs. Drag a tab to move it: when you hold it, it lights up and the pointer becomes a closed hand. A right click on the bar with the tabs can put them in a column at the left, and on a tab "Duplicate" opens another terminal in the same folder, "Change Name…" gives the tab a name of your own and "Close All Tabs" closes all the terminals. An empty name brings back the folder and program.

While you type in it, the terminal gets every key, also Ctrl+P, Ctrl+W and Escape, except the ones that lead out: Ctrl+T or Ctrl+\` hides it, as from the text, Ctrl+1…3 go to a pane, Ctrl+Shift+P opens the palette, and the zoom keys work. Ctrl+Shift+C and Ctrl+Shift+V copy and paste. A middle click pastes what is selected, also in a file, and the keyboard goes to the terminal. Shift with the arrows, Home and End selects from the cursor, and Ctrl+Shift+Left and Right select by word. Home and End go to the ends of the command being typed, and Shift+Up goes on into the output above it. Within the command, typing or pasting replaces what is selected, Backspace and Delete delete it, Left and Right go to its ends and Escape leaves it. Output can only be copied. Programs that read the keys themselves, such as vim, and the fish shell get these keys as before. A hidden terminal keeps running. STC asks before it quits or closes a tab where a program runs. The terminals of a project come back with it, and those of the plain window with its session: the tabs with their folders and names, whether they were shown, and the height of the panel. What ran in them and what they printed do not, and each shell starts when its tab is first in front. The colours and the font are those of the editor.

While you type a command, the rest of the last one that began the same way shows in faint letters. Right or End takes it, Ctrl+Right takes one word, and any other key goes on as if it were not there. Commands typed in the same folder come first, then those from other folders and from the history of your shell, which STC only reads (bash and zsh). STC keeps its own list, the last few thousand commands with their folders, in `~/.local/state/stc/terminal-commands`, which only you can read. Lines that begin with a space, commands of several lines, passwords, and what you type into a program or over `ssh` are not kept. "Terminal: Forget Remembered Commands" deletes the list, and `suggest_commands=false` turns all of this off. If your shell suggests by itself, as fish does, its suggestion is the one that shows.

## Messages

Messages at the bottom of the window go away after some seconds. "View: Show Messages", or a click on one while it is there, lists them all with their time, together with what the language servers and LaTeX builds did: when they started, stopped or failed, and the command that builds. Problems are red. "Copy All" puts the list on the clipboard, and Escape in the text or the list hides it. The list takes the place below the editors, or the right half of it while a terminal is open there; drag the line between them to divide it otherwise. If both are open when STC closes, both are there at the next start, divided the same way. The list has file names and paths in it, stays in memory and ends with the window. "Show Language Server Log" has more about those servers.

## Projects

"Project: New Project" opens an empty window to set one up in, and "Project: Save Project As…" turns a window into a project. Everything it shows goes into one file, `NAME.project.stc`, with the name and the place you choose: the folders, tabs with their carets, panes, terminals with their folders and names, side bar, minimap and recent files. From then on STC keeps the file up to date by itself, a moment after each change and when the window closes, and the title bar shows the project's name. The plain window, which `stc` without a project opens, starts empty the next time.

Each project has a window and a process of its own. Any number of them can be open together, beside the plain window. To open one, give the file to `stc`, double-click it in the file manager or the side bar, drop it on STC, or use "Project: Open Project…" or "Project: Open Recent Project…". Without a folder the side bar lists other projects under "Open a recent project" too. Opening a project that is already open shows its window. "Open as Text" in the side bar's menu shows the file itself.

- **Files.** `stc file.py` opens in the window used last, or in the project shown last if no window is open. With `--no-project` it opens in the plain window, and with `--in-project`, in the open project that has the file's folder, else also in the plain window. "File: Open Folder…" in a project shows that folder in the plain window, since a project keeps its folders; "Project: Add Folder to Project…" adds one.
- **Unsaved text** is not in the file. STC keeps it in its state folder, for each project apart. If a project file is deleted, its unsaved text comes up in the plain window at its next start.
- **Moving and sharing.** Paths below the project file's folder are stored relative to it, so the folder can be moved, synchronized or put in git with its project; other paths are stored whole. A project file moved on its own still finds its folders. A copy is a project of its own. Folders that cannot be found, such as on a drive that is not connected, stay in the project.
- **Changes from outside.** If another program changes, moves or deletes the file of an open project, STC says so and stops saving it. "Project: Save Project" then writes this window's version; closing the window and opening the project again loads the other. A project file made read-only is never changed.
- **The next start.** `stc`, with files or without, opens the project shown last again. "Project: Close Project" goes back to the plain window. If you close a plain window with files or a folder in it last, the next start shows that one.
- **A project file that is not found**, at the start, in a list of projects or given to `stc`, gives an empty window like "Project: New Project", with a message that names the file. What the plain window had stays as it was, for when you open that one.
- **Quit and Restart** act on one window. The settings and keys are shared.

### Folders

"Project: Add Folder to Project…", the + above the folders, "File: Open Folder…" or a folder on the command line opens it in the side bar. Adding more folders lists them below the first; Go to File, Find in Files and the language tools cover all of them, and the right-click menu of an added folder takes it out again. Open files that are in none of the folders, and tabs without a file, are listed above them under the number of their pane, such as PANE 1. Files have an icon by type. Its tree reads folders as they are expanded and follows changes on disk, re-reading a changed folder on a background thread. Clicking or arrowing to a file previews it in an italic tab that the next preview replaces. Right-clicking a file or folder opens a menu instead: open, new file or folder, rename (open tabs follow), move to the trash (its tabs close; STC asks first if they have unsaved changes), copy the path, open in the file manager, find in the folder, and for folders browse into it or make it the project. The buttons above the tree go up a folder, to the home folder and back to the project, so the side bar can show any folder on the disk; browsing does not change the project or its index. "Hide Hidden Files" in that menu, or View > Hidden Files in Side Bar, leaves out names that start with a dot. Editing it, double-clicking the tab or pressing Enter keeps it. A background index lists the project's files for Go to File. Go to File answers from the folders read so far while the scan runs and keeps the old list during a rescan. It favors open and recent files and previews the selected result. Escape returns to the file you started from. The index skips version-control folders, caches, generated TeX output and anything `.gitignore` or `.git/info/exclude` ignores. Images, PDFs and other binary formats stay in the tree but are left out of Go to File and Find in Files. The index lists a file reached through symlinked folders once and skips symlink loops. Go to Symbol lists Python classes and functions, LaTeX sections and labels, and BibTeX keys.

## Find in Files

Ctrl+Shift+F opens a panel laid out as Sublime's, with Find, Where and Replace fields. The toggles at its left are for regular expressions, case, whole words and two lines of context around each match. While a search runs, its Find button reads Stop. Where works as in Sublime. Empty, it means the project. It takes folders of the project by their name (`src/`, which is every folder called so, however deep), or by their place (`./src/`, or the full path, which is only that one, and `./` for the first folder of the project), any other folder (`~/data`, `/etc`), globs (`*.py`), things to leave out (`-tests/`), `<open files>`, `<current file>` and `<open folders>`, separated by commas: `~/papers, src/, *.tex` searches the `.tex` files of both folders. The "…" button next to it adds these for you, and "Find in Folder…" in the side bar's menu fills in that folder. Results stream into a Find Results tab while the search runs. A new search or "Find: Cancel Find in Files" stops the current one. Unsaved buffers are searched as edited, not as saved, also those that came back with the session and were not shown yet. Enter or a double-click on a result opens it with the match selected, and F6 steps through results from anywhere. Replace writes what you type as it is. With regular expressions on, `\1` or `\g<name>` puts in a group, `\n` a new line, `\t` a tab, `\u`, `\l`, `\U` and `\L` change the case of what follows, and `\\` is a backslash, so a LaTeX command needs two: `\\section`. First it lists the files with a check box each, and below them the lines of the chosen file before (−) and after (+). Space marks or unmarks the selected files, Ctrl or Shift with a click or the arrows selects several, Alt+A is for all of them, and Alt+R replaces in the marked ones. If you cancel, the marks are kept until the next search. It then looks again in files that changed since the search, applies each file's changes as one undo step and leaves the files unsaved. What no longer matches is reported and skipped. A match without letters, as `^` finds, is not listed in Find in Files, and the summary says so; the find bar counts and replaces those too. If a pattern is too hard for one of the files, the summary names it and nothing is replaced.

Lines that differ from the version in git's index have a mark left of their number: green for added, orange for modified, and a red wedge where lines were removed. They last through saves, until you commit or `git add` the file. For files git does not know, the comparison is with the file as you opened it, so their marks also stay after saving. They go when you open the file again, or when STC reads it anew because another program changed it. `mini_diff=false` turns the marks off.

Double-click a word, or select it whole, and its other occurrences are outlined in the text and marked on the minimap; Ctrl+D selects one after the other, Ctrl+U takes the last one back, and Alt+F3 selects all at once. As in Sublime Text, what they select depends on how you begin: from a caret in a word, that word wherever it is a whole one, and from selected text, that text everywhere, also inside longer words. They ignore case unless `Aa` is on in the find bar. While a search is highlighted, its matches are shown instead, and Ctrl+D and Alt+F3 put their text into the find bar. In Python code it is enough to leave the caret on a name: every place where it is used is underlined, if there is more than one. With ty those are the uses of that variable, function or class, and not of another one with the same name; without a type checker they are the same word outside comments and strings.

In the find bar, Enter and Shift+Enter step through matches. One out of view comes to the middle of the window, and the bottom bar says "Unable to find …" if there is none. All matches have a green line around them, and those selected are filled in gold. The minimap and the scrollbar mark them too, the scrollbar for the whole file at once. In another tab or pane the bar counts and marks the matches there. Up and Down in a field go through the last 20 searches, and the arrow in it lists them. The find bar and Find in Files share them, and the replacements and Where have lists of their own. A search is remembered with Enter or a button, and in the find bar also once you stop typing for a moment. The × at the right, or Escape, closes the bar. Files over 64 MB are searched, but their matches are not marked or counted. Alt+Enter selects all of them that have letters (STC asks first if there are more than 20,000, and takes up to 50,000), Tab moves to the replace field, and Ctrl+Alt+Enter replaces all as one undo step. Its `.*` button turns on regular expressions, the same as in Find in Files (PCRE): a match may cross lines, and the replacement takes the codes named above. The `Selection` button, or Alt+L, keeps all this to the text that you selected before: one or several pieces, whole lines or parts of them. That text has a light background, and STC keeps to it while you step, replace and undo. If you select whole lines, up to the start of the next one, that next line is not included. Press Alt+L again, or close the bar, for the whole file. To look in other lines, select them and press Ctrl+F or Ctrl+H. "Pattern too slow" means that STC gave up, after two seconds or a quarter of one while you type; Enter tries again for longer. The status line shows the language, the number of lines, words and characters, the caret's line and column, the indentation and the encoding. Click the syntax to choose another one; the palette sets it too, and the indentation and line endings. View > Line Endings marks the ones the file has.

Alt+- goes back to where the caret was before it jumped somewhere else, in the same file or another one, also when that file was closed. Alt+Shift+- goes forward again. Going to a definition, a search result, a line or a click far away are jumps; moving line by line and passing by quickly are not.

Ctrl+F2 puts a bookmark on the line of the caret, or takes it off, and its sign is beside the line number. With several carets it is for all of their lines. F2 goes to the next bookmark of the file and Shift+F2 to the previous one; after the last comes the first. Alt+Shift+F2 puts a caret on each line that has one, to edit them all at once. Ctrl+Shift+F2 clears them all. A bookmark stays with its line when you edit above it, move the line, format the file, or when the file is read again because another program changed it. It goes when you delete the line, and Undo brings it back. Files keep their bookmarks after a restart, for as long as their tabs are open.

## Python

Opening a Python file starts [ty](https://docs.astral.sh/ty/) for types, completion and navigation and [Ruff](https://docs.astral.sh/ruff/) for lint, quick fixes, import sorting and formatting. They start after the first frame and run one pair per project root, the open folder or else the nearest folder with `pyproject.toml`, `.git` or `.venv`. The interpreter is the one chosen with "Python: Select Interpreter" for the project, otherwise the environment named by `python_venv_path` in the settings, otherwise the nearest `.venv` in the file's folder or any folder above it, otherwise `python3` on PATH. The picker lists the project's environments, `VIRTUAL_ENV`, `~/.virtualenvs`, conda environments, uv-managed Pythons and the interpreters on PATH. The same interpreter resolves imports and runs files, and the status bar shows it with the servers' state and the error and warning counts. Click it to switch. "Python: Choose Type Checker" picks Pyright instead of ty for one project, or neither. A missing tool turns off only its own features, and its tooltip says how to install it. The servers read their settings again when `pyproject.toml`, `ruff.toml`, `.ruff.toml`, `ty.toml` or `pyrightconfig.json` changes, appears or goes, in the folders of the open Python files, the folders above them or `~/.config/ruff` and `~/.config/ty`; there is no need to restart them. A server that crashes restarts with backoff and gives up after five crashes in three minutes. Editing, saving and running never wait for a server.

Problems are underlined and marked in the margin, and the marks update when typing pauses. Rest the pointer on a name where it is used and a card shows its problem with the fixes for it, such as "Organize imports", its definition with the arguments, and its documentation. Click a fix to make it, or the definition or "Go to Definition" to go there, or "Find References". Without a type checker, the card and F12 look the name up in the file, the open files and the project's Python files, and list every definition when several share it. Completion opens as you type and after a dot. A letter before each name tells its kind, such as `f` for a function, and a card beside the list shows the type and documentation of the selected one and the import it would add. While ty is starting, when it is missing and in files not saved yet, the list has the words of the open Python files, nearest first, with keywords and built-in names. Typing `(` after a function shows its arguments, with the one being typed highlighted. Escape puts that card away for the call, Ctrl+Shift+Space brings it back, and `show_signatures=false` turns it off. Ruff sorts the imports and formats before each save; `sort_imports_on_save=false` or `format_on_save=false` turns that off. If it takes longer than `format_timeout_ms`, the text is saved as it was and the message about the save says so, as it does when Ruff is missing or the file has a syntax error. "Python: Install ty and Ruff…" installs both for your user with uv or pipx, after asking. ty, Ruff and Pyright copies inside the project folder, such as `.venv/bin/ruff`, run only after you allow them for that project, because a cloned project could ship anything under those names. The status bar then says "Ruff: allow…"; click it and pick "Use this project's tools", or choose an interpreter. `venv_tools=always` in the settings allows them everywhere. Until then Pyright is not given the project's interpreter either, since it runs it.

## Copilot

[GitHub Copilot](https://github.com/features/copilot) can suggest how to go on while you type, in every kind of file. It needs a GitHub account with Copilot, which has a free plan with a monthly limit.

"Copilot…" in the Tools menu turns it on. It says what is sent, downloads GitHub's own server for it (about 150 MB, from npmjs.org, with its checksum verified) and shows a code to enter on GitHub's page in your browser. STC does not see your password or keep the sign-in: the server does, where other editors with the same server find it, so you may be signed in already.

When typing pauses, the suggestion is shown in grey, with its further lines below the caret's. A long line is shown in several rows, but goes into the file as one. The file does not change until you take it.

| Key | |
| --- | --- |
| Tab | Take all of it. Undo takes it back in one step. |
| Ctrl+Right | Take the next word |
| Escape, or typing something else | Hide it. Typing what it says goes on with it. |
| Alt+Enter | Ask now; again, show the next suggestion if there are several |

If the list of names is open too, Tab takes the suggestion and Enter the name. Once you move in the list with the arrows, Tab is for the list. On an empty line, Tab indents as long as the suggestion starts further in.

**What is sent.** Each time STC asks, the server gets the text of the file, and sends GitHub the code around the caret and maybe parts of related files: the other files you asked in, and the project's folder, which it may read. Files that you only open are not given to it, and of a file outside any project it may not read the folder. Files that usually hold passwords or keys are never given to it, going by their names: `.env`, `.netrc`, `credentials.json`, `*.pem`, `*.key` and the like, those in `~/.ssh`, `~/.gnupg` and `~/.aws`, and STC's settings. STC tells it to send no statistics about its use. [GitHub's pages](https://docs.github.com/en/copilot) say what it does with the code. Copilot is off in every project until you turn it on, and nothing runs or is sent before. "Turn off in this project", in the same list, keeps it out of one project.

**At the bottom**, "Copilot" is shown for the files it is for, with dots, "Copilot…", while it is thinking or starting: "Copilot: sign in" when it has no account, "off here" in a project without it, and "!" when it complains, such as of a limit that was reached; rest the pointer on it for the words. A click opens the list, where you can also have it suggest only when asked, update its server, sign out, or turn it off and remove the server.

Its server starts with the first letter you type in a file, not with STC, and takes some 350 MB of memory while STC runs. Files over 1 MiB, files without a name and tabs that run Python have no suggestions.

## Running Python

Runs and prompts open in tabs, as in the pythonREPL package for Sublime. F5 saves every changed file and runs the current one with `python -u` in its folder, in a tab named Python. If another program changed an open file, its tab shows the new text first. What you type after F5 is not part of that run. F4 or Ctrl+F4, or F5 in a tab without a file, opens a prompt in a tab named `Python >>`, and saves every changed file first too. With `save_all_on_run=false`, F5 saves only the file that it runs, and F4 saves nothing. Each run gets a new tab, in the next pane if there is one; `open_repl_in_group` changes that. The first line says which Python runs and why it was chosen. Python gets the environment of a bash login shell, so what `~/.profile` sets is there even when STC starts from the desktop.

The output in the tab cannot be edited. Type after it and press Enter to answer `input()`, pdb at a `breakpoint()`, or the prompt. Up and Down recall earlier lines that start like the one being typed, Escape clears the input, and Ctrl+L clears the output. Ctrl+C with nothing selected, or "Python: Interrupt (Ctrl+C)", raises `KeyboardInterrupt`, which stops what runs and leaves a prompt with its variables, and "Python: End Process" ends Python itself; with text selected, Ctrl+C copies it. Both commands are in the tab's right-click menu. When the process ends the tab says so and stays readable, or closes with `view_auto_close=true`. Closing the tab ends the process. Double-click a `File "…", line N` or pdb `> file(N)` line to open it, or use "Python: Go to Traceback Location" for the innermost frame outside the standard library. Python is on pipes rather than a terminal, so programs that draw on a terminal, such as curses, do not work there. The view follows the output while its end is in sight. Scroll up to read and it stays there; scroll back to the end and it follows again.

These tabs come back with their text (the last 2 MiB) when STC starts again, a prompt also with what you had typed and not sent. Nothing runs again by itself: the tab of a file that was still running says that it was stopped, and a prompt gets a new Python in the same folder, below the old text and without its variables, when its tab is first shown or F9 needs it. The texts are in `~/.local/state/stc/python`, and closing a tab deletes its text.

**Cells.** F9 runs part of a file in a prompt that stays open with its variables, as a notebook does: the selected text, or else the cell with the caret, which goes from one line that begins with `# %%` to the next. In a file without cells it runs the statement at the caret, such as a whole function, and goes on to the next one. Shift+F9 runs a cell and goes to the one after it. The code goes to the prompt you used last, or to a new one beside the file, and the focus stays in the editor. The file need not be saved. If the last line is an expression its value is shown, and the lines in a traceback are those of the file.

## LaTeX

Ctrl+B builds the main document with latexmk. STC finds the main document from a "LaTeX: Set Main Document" choice, a `% !TEX root = ../main.tex` comment, the file's own `\documentclass`, or the document in the same or a parent folder that includes the file. When several documents include it, Ctrl+B asks once. Before building, STC saves the open files that take part, also packages and classes (`.sty`, `.cls`) in the main document's folder, and checks for latexmk, the engine, Biber and BibTeX. Pressing Ctrl+B during a build saves at once and runs one more build afterwards, and Ctrl+Break or Ctrl+Alt+C cancels it. Errors and warnings from the TeX and bibliography logs are underlined in the text and listed in a build panel below the editors. The panel opens without taking the keyboard when a build fails. Double-click a problem or press F6 to go to it. The status bar shows the main document, the build result and "PDF stale" once the text changes. `pdflatex` is the default engine. A `% !TEX program = xelatex` comment, "LaTeX: Choose Engine" or `engine` in settings picks XeLaTeX or LuaLaTeX. Builds run with `-no-shell-escape`, and a project's `latexmkrc` is used only after "LaTeX: Trust Project Build Configuration".

After a successful Ctrl+B, and with Ctrl+Alt+J, the PDF viewer shows the caret's line without taking the focus. STC uses Okular, either installed natively or as a Flatpak, or zathura, or a `viewer_command` such as `sioyek --forward-search-file {tex} --forward-search-line {line} {pdf}`. Without them it opens the PDF with the desktop's default application, without SyncTeX. For the way back, run "LaTeX: Set Up Inverse Search". It copies the command to paste into Okular's editor setting, and a Shift+click in the PDF then opens the source line in STC. STC never changes other programs' settings.

Typing `\cite{` lists the bibliography's keys with author, year and title, `\ref{` lists the labels with their file and line, and `\begin{` lists environments that insert their body and `\end`. Ctrl+Space after a backslash lists common commands. Tab and Shift+Tab move between a snippet's fields. The [spelling](#spelling) check skips commands, maths, comments, citation keys and code environments.

**Adding a citation.** Copy a DOI, an arXiv number, an ADS code or the address of one of their pages, and press Ctrl+K Ctrl+C. STC fetches the entry, adds it to the document's `.bib` file and writes `\cite{…}` at the caret, with the command that the document uses most. Inside a `\cite{…}` it adds the key to it. A paper that the file already has is only cited. Entries come from doi.org and arXiv, which are asked only then and learn nothing but the identifier. For ADS codes, make a token on [its page](https://ui.adsabs.harvard.edu/user/settings/token) and set it as `ads_token` under `[LaTeX]`; ADS then also gives the entries of DOIs and arXiv numbers that it knows. It needs `python3`.

**Previews.** Rest the pointer on a formula or an `\includegraphics`, or press Ctrl+K Ctrl+I at the caret, and a card shows it as it will look. Formulas are typeset with your document's macros, first in a plain document and, if that fails, with its own preamble; a formula with an error shows the error. They need `pdftocairo`, from the package `poppler-utils`, as PDF figures do. Figures in Markdown and reStructuredText files show too. `show_previews=false` under `[LaTeX]` leaves only the key.

## JSON, YAML and web files

JSON, YAML, JavaScript, TypeScript, HTML and CSS are highlighted by their ending, and a click on the language at the bottom chooses another one. Scripts and style sheets inside an HTML page have their own colours.

In JSON and YAML, errors are underlined once typing pauses. Their number is at the bottom, where a click lists them, as F8 does. Rest the pointer on one to read what it is.

- **JSON:** all errors at once, such as commas that are missing or too many, brackets that are never closed, text without double quotes, and `NaN`, which Python writes but JSON does not have. A repeated key is a warning. Comments, and a comma after the last value, are right in `.jsonc` files and in some others that usually have them, such as `tsconfig.json` and the settings in `.vscode`. `.json5` files are not checked.
- **YAML:** the first error, as those after it often come from it, repeated keys, and `*names` that nothing above defines. Templates that are YAML only once filled in, with `{{ }}` or `{% %}`, show no errors.

This tells whether a file can be read, not whether a program knows its options. For that, set up the [language server](#language-servers) of the format, which then does the checking. The one for YAML usually downloads its rules from the internet. JavaScript, TypeScript, HTML and CSS are checked by theirs only.

`check_errors=false` under `[JSON]` or `[YAML]` in the settings turns the checks off.

## Language servers

A language server is a separate program that knows one language. ty and Ruff are the ones of Python; other kinds of files can have theirs too. "Set Up Language Servers…", in Tools > Language Servers, lists the most used: texlab for LaTeX, clangd for C and C++, fortls for Fortran, and those for shell scripts, Markdown, YAML, JSON, HTML, CSS, TOML, Rust, Go, JavaScript and Lua. Choosing one that is installed writes its section in your settings and starts it for the files that are open. For one that is not, STC shows how to install it, and does not do it for you. [Any other server](CONFIGURATION.md#language-servers) takes a few lines in the settings.

A file with a server has, as far as the server offers them:

- its problems underlined, with a dot beside the line, in "Show Problems in File" and with F8;
- a list of names while you type, or with Ctrl+Space;
- what is under the pointer explained, with links to its definition and references, and corrections of a problem there;
- the arguments of a call after its bracket;
- F12, Shift+F12, Ctrl+. for corrections, and "Format File". Only Python files are formatted when you save.

The name of the server is at the bottom, with its problems counted. Click it to restart the server or read its log. In LaTeX, STC's own lists, definitions, previews and build problems come first, and the server adds the rest, such as the names of commands and packages. Kinds of files that STC does not colour stay in one colour.

A server is a program that you installed and STC runs, in the folder of the project. Some, such as rust-analyzer, run code of the project to understand it: do not open projects you do not trust with those.

## Spelling

Misspelled words are underlined once typing pauses, in plain text, LaTeX, Markdown, reStructuredText and the comments and docstrings of Python, and the bottom of the window shows how many there are. A click on that number, or Ctrl+F6, goes to the next one. A right click on a word lists suggestions, and so does Ctrl+.; "Add … to Dictionary" and "Ignore …" keep the word in your settings. English and Spanish are checked together: a word is right in either. "Spelling: Choose Dictionaries…" turns others on, and "Spelling: Add Dictionary…" brings in any Hunspell dictionary, such as those made for Sublime Text. `% !TEX spellcheck = es_ES` in the first lines of a LaTeX file sets its language. See [CONFIGURATION.md](CONFIGURATION.md#spelling).

## Git and changes

In a git repository, the bottom of the window shows the branch of the file being edited and how many files have changes that are not committed. A click does nothing until you name a program in the settings, under `[git]`: `click_command=smerge {repo}` opens Sublime Merge there. "Git: Open Repository in Program" in the palette does the same. In the side bar, M marks the files that changed since the last commit and N those that are new; an orange dot marks unsaved changes. A closed folder has a dot when it holds such files. Changed lines are marked beside the line numbers.

**Changes.** Click the mark of a changed line, or press Ctrl+K Ctrl+/ on it, to see its old text in red above the new one, with the letters that differ standing out. The same again hides it. The old lines are only shown: they are never saved or copied. "Changes: Revert Change", Ctrl+K Ctrl+Z, brings back the old text of the change at the caret, or of every change in the selection, as one step of Undo. In a repository, changes are those not yet added with `git add`; in other files, those made since you opened the file, saved or not.

"Git: Who Changed This Line", Ctrl+K Ctrl+G, shows the author, the date and the message of the last commit that touched the caret's line, also when the file has changes. All of these are in the right-click menu of the text.

## Local history

STC keeps a copy of each file at every save, and one of what the save replaced if STC had not written that: how the file was before the first save, or what another program changed since. "File: Local History…" lists them, the newest first, with how many lines changed since (in files of up to 2 MiB). Choose one, then "Open Beside" to read it and copy from it, or "Restore" to put its text into the tab, which Undo takes back.

The copies are compressed files in `~/.local/state/stc/history`, which only you can read. They are deleted 30 days after they were made (`local_history_days`), and the oldest go sooner if a file has more than 200 or all of them take more than 500 MB. Files over 10 MiB are not kept, nor are STC's settings. If a copy cannot be written, as on a full disk, STC says so once. "File: Delete Local History of This File" removes those of one file, and `local_history=false` under `[files]` stops keeping them.

## Settings and keys

Preferences in the gear button's menu has the settings and the key bindings, and so do "Preferences: Settings" and "Preferences: Key Bindings" in the palette. As in Sublime Text they open in a window with two files: every setting with its default and explanation on the left, which is for reference, and your own `~/.config/stc/settings-user.ini` on the right, which needs only the lines you want different. It is applied when saved. Errors are underlined as you type, and a file with errors is not saved: a window says which lines are wrong and why. Keys that another command has are underlined too, but are saved: a message says which command loses them. The settings window closes with the last window of the editor. When another program left errors in the file, STC says so when it starts. The `settings.ini` of earlier versions gets the new name at the first start. `[Python]`, `[LaTeX]`, `[BibTeX]`, `[INI]`, `[Markdown]`, `[reStructuredText]`, `[CSV]` and `[Plain text]` sections hold settings for one kind of file only, over those of `[editor]`: `word_wrap=true` under `[LaTeX]` wraps long lines in LaTeX files and no others. `[Python]` also sets the type checker, Ruff, format on save and the tool paths. `[LaTeX]` also sets the engine, the latexmk path, the PDF viewer, when the build panel opens and completion. In `[files]`, `exclude_patterns` hides more paths, `binary_patterns` keeps more paths out of Go to File and Find in Files, and `gitignore=false` stops STC from reading ignore files. Pattern lists are separated by semicolons and use `.gitignore` syntax. A line in `[keys]` such as `save=ctrl+s, ctrl+k ctrl+s` replaces that command's keys, and `save=` takes them away. Indentation is detected from the file unless `detect_indentation=false`.

## The bar at the bottom

At the left, after the buttons for the side bar, the menu and the terminal, it only informs: the caret's place, how long the text is and the last message. What is at the right, in lighter text, lights up under the pointer and does something when you click it:

| Item | A click |
|---|---|
| Python and its tools, or the language servers | Chooses the interpreter, or lists the problems and the servers |
| The main document of LaTeX | Shows the output of the build |
| Copilot | Its options |
| Misspelled words | Goes to the next one |
| The git branch | Opens the program in `click_command`, if there is one |
| `Hard Wrap: 88` | Turns [hard wrap](#long-lines) off |
| `Spaces: 4` | Changes the indentation |
| `UTF-8` | Saves the file with another encoding |
| The syntax, in the corner | Chooses another |

Each is there only when it applies. A click on a message lists those before it.

## Brackets and quotes

Typing `(`, `[`, `{` or a quote adds its closing half when a space, the end of the line or another closing bracket follows. Typing the closing half steps over the one already there, Backspace between the two deletes both, and Enter between brackets puts the closing one on a line of its own. With text selected, the pair goes around it. Python has `"`, `'` and `"""`, also after a prefix such as `f`; LaTeX has `$`, and leaves `\{` alone; Markdown and reStructuredText have `"` and `` ` ``. The bracket beside the caret and its partner are underlined, or else the closest pair around the caret. In Python and LaTeX, brackets in comments and strings only match each other. `auto_match_enabled=false` and `match_brackets=false` turn these off, for every file or in one language's section.

## Folding

Functions, classes and other blocks of Python, docstrings, the sections and environments of LaTeX, and the parts under each title of Markdown and reStructuredText can be folded into one line. Arrows appear beside what can be folded when the pointer is at the line numbers; click one to fold, and again, or on the "…" after the line, to open it. Ctrl+Shift+[ and Ctrl+Shift+] do it at the caret; so do Ctrl+K Ctrl+H and Ctrl+K Ctrl+E, for keyboards where the brackets are hard to reach. "View: Fold All" (Ctrl+K Ctrl+1) leaves an outline, in which classes show their methods, and "View: Unfold All" (Ctrl+K Ctrl+J) opens everything.

Folding only hides lines. Searches find text in them, and going to a match or a line opens what it is in. Tabs keep their folds, also after a restart. `fold_buttons=false` leaves out the arrows.

## Long lines

**Word wrap** only shows a long line in several rows; the file stays as it is. Alt+Z, or View > Word Wrap, turns it on or off for one tab. `word_wrap=true` in the settings is for all files, or for one kind of file only: write it under `[LaTeX]`, `[Markdown]` and so on instead of `[editor]`. [Most settings of the editor](CONFIGURATION.md#settings) can be set that way.

**Hard wrap** breaks the lines in the file, at the [ruler](CONFIGURATION.md#settings). Edit > Hard Wrap turns it on for one tab, which keeps it until you turn it off, also when STC reopens it. If text is selected at that moment, its long lines are broken at once, and one undo brings them back. From then on, a line that you type past the ruler goes on in the next one, and the lines of text you paste are broken too. While it is on, the bar at the bottom shows `Hard Wrap: 88`, with the column; a click on it turns it off.

To break only some lines, select them and press Alt+Q, or choose "Apply Hard Wrap" in the menu of a right click or in Edit. That works whether hard wrap is on or off, and does not turn it on.

- Only lines past the ruler are broken, between two words. Every other line stays as it is, so a short one can remain below a broken one.
- In Python only comments and docstrings are broken, never code. Comments that tools read, such as `# noqa`, and examples with `>>>` stay whole.
- The new line keeps the indentation, and repeats the `#` or `%` of a comment and the `>` of a quotation. Below a list item it is indented to the item's text.
- These stay whole: titles, code and tables in Markdown and reStructuredText, `verbatim` and the like in LaTeX, and anything but comments in INI files.
- Lines that were too long before are not broken until you type in them, be it a space. To break them at once, select them and press Alt+Q.

## Encodings and large files

Text is UTF-8 unless the file says otherwise. UTF-16 is known by its byte order mark. Anything else that is not valid UTF-8 is read as `fallback_encoding`, Windows-1252 by default, which covers most older files from Western Europe; set it to `ISO-8859-2` or `Windows-1251`, for instance, for others, and use "File: Revert to Disk Version" to read an open file again. The status bar shows the encoding. Saving writes the same one, with the same line endings and byte order mark, so what you did not edit keeps its bytes. If you type a character that it lacks, the file is saved as UTF-8 and the status bar says so; a LaTeX file then also needs its `inputenc` option changed. File > Save with Encoding converts a file. Files with NUL bytes that are not UTF-16 are binary and do not open.

Files up to 2 GiB open, if there is memory for them: loading takes about two and a half times the file's size for a moment, and a little over its size after that. Files over 10 MiB open without highlighting or wrap. A line over 256 KiB opens a read-only preview with lines clipped to 4 KiB.

## Tables

A `.csv` or `.tsv` file shows each column in its own colour, over again after the tenth. STC finds the separator (comma, semicolon, tab or bar) in the text, also for `.txt`, `.dat` and similar files whose lines all have the same number of fields. The status bar shows it, with the number and name of the field at the caret, and resting the pointer on a field names it too. Names come from the first line, or from a comment just above the data with as many fields. "CSV: Choose Separator…" sets another one, such as runs of spaces or the text you have selected, and it lasts as long as the tab. The commands are in the right-click menu of `.csv` files and their kin, and for any file in Tools > CSV. With commas and semicolons, `"a, b"` is one field.

| Command | What it does |
| --- | --- |
| CSV: Align Columns | Lines the columns up with spaces. This changes the text; Undo or Shrink takes it back. |
| CSV: Shrink Columns | Takes out the spaces around the fields. |
| CSV: Find Errors | Underlines and lists every line with another number of fields than the first, or with double quotes that do not match. The marks go as you correct them. |
| CSV: Query with SQL… | Runs an SQL query on the table and puts the result in a new tab. The file is not changed. |

A query is what SQLite takes, and `SELECT` and `FROM t` may be left out: `name, a3 where a3 < 0 order by a3`. Columns go by name, in double quotes if the name has other signs (`"B-V"`), or by place: `a1`, `a2`, and so on. `NR` is the number of the row, and `median`, `stdev`, `log10`, `sqrt` and `regexp` work besides SQLite's own functions. Queries need `python3` on PATH and stop after a minute. Tables over 10 MiB open without colours, like any large file, and these commands do not take them.

## Main shortcuts

| Shortcut | Action |
| --- | --- |
| Ctrl+Shift+P | Command palette: every command with its keys |
| Ctrl+P | Go to a project, open or recent file: `name:line`, `@symbol`, `:line`. Shift+Enter opens it beside the current one |
| Ctrl+R / Ctrl+Shift+R | Go to a symbol of the file / of the project |
| Ctrl+G | Go to line |
| Alt+- / Alt+Shift+- | Back to where the caret was / forward |
| Ctrl+F2, F2 / Shift+F2 | Bookmark the line or not, next / previous bookmark |
| Alt+Shift+F2 | A caret at every bookmark |
| Ctrl+Shift+F, F6 / Shift+F6 | Find in files, next / previous result |
| Ctrl+K Ctrl+B | Show or hide the side bar. View > Side Bar on the Right moves it. |
| Ctrl+N, Ctrl+O, Ctrl+S, Ctrl+Shift+S | New, open, save, save as |
| Ctrl+W / Ctrl+Shift+T | Close tab / reopen the last closed file |
| Ctrl+Tab, Alt+1…9 | Next tab, tab by number |
| Ctrl+click on a tab | Show it beside the current one, or take it away |
| Ctrl+K Ctrl+arrow | New pane on that side of this one, with an empty tab. The focus stays. |
| Ctrl+K arrow / Ctrl+K Shift+arrow / Ctrl+K Alt+arrow | Go to the pane on that side / move the file there / show it there too. Each makes the pane if there is none. |
| Ctrl+K Ctrl+Alt+arrow / Ctrl+K Ctrl+Shift+arrow | Move the file to a new pane on that side / remove the pane on that side |
| Ctrl+1…3 / Ctrl+Shift+1…3 | Focus a pane / move the tab to it |
| Ctrl+F, Ctrl+H, F3, Ctrl+F3 | Find, replace, next match, find the word under the caret |
| Alt+L in the find bar | Find and replace only in the selected text |
| Ctrl+D, Ctrl+K Ctrl+D, Ctrl+U, Alt+F3 | Add next match, skip it, take the last one back, select all matches. Copying several selections puts each on a line of its own; pasted at as many carets, each gets its own part. An empty line among them is a part too. |
| Ctrl+Shift+A / Ctrl+Alt+Shift+A | Expand the selection to what is around it / back |
| Ctrl+Shift+V / Ctrl+K Ctrl+V | Paste at the right indentation / paste one of the last copies |
| Ctrl+Shift+[ / Ctrl+Shift+] | Fold / unfold |
| Ctrl+K Ctrl+/ , Ctrl+K Ctrl+Z, Ctrl+K Ctrl+G | Show what a changed line was, bring it back, who changed it |
| Ctrl+Shift+L, Ctrl+Alt+Up/Down | Split the selection into lines, add a caret above or below |
| Ctrl+/ or Ctrl+4 | Toggle line comments (`#` or `%`) |
| Ctrl+Shift+D, Ctrl+Shift+K, Ctrl+Shift+Up/Down | Duplicate, delete or move lines |
| Ctrl+L, Ctrl+J, Ctrl+] / Ctrl+[ | Select line, join lines, indent / unindent |
| Ctrl+Shift+B | Insert `breakpoint()` in Python |
| F5 / F4 | Save all files and run the Python file / open a Python prompt, each in a new tab |
| F9 / Shift+F9 | Run the selection or cell in a prompt / and go to the next cell |
| Up, Down / Escape / Ctrl+L in a tab that runs Python | History / clear the input / clear the output |
| Ctrl+C in a tab that runs Python | Copy the selection, or interrupt Python when nothing is selected |
| Escape | Close the build panel |
| Ctrl+T or Ctrl+\` | Show the terminal and go to it, or hide it |
| Tab / Ctrl+Right / Escape on a suggestion of Copilot | Take it / take its next word / hide it |
| Alt+Enter | Ask Copilot now, or show its next suggestion |
| Ctrl+Space, Ctrl+K Ctrl+I | Complete, show the type and documentation, or the formula or figure |
| F12 / Shift+F12 | Go to definition, or a `\ref`/`\cite` key's label or entry / find references |
| F8 / Shift+F8 | List problems / go to the next one |
| Ctrl+. , Ctrl+K Ctrl+F | Quick fix or spelling suggestions, format the file with Ruff |
| Ctrl+B or F7 / Ctrl+Break or Ctrl+Alt+C | Save and build the LaTeX document / cancel the build |
| Ctrl+K Ctrl+C | Add a citation from a DOI, arXiv number or ADS code |
| Ctrl+Alt+J | Show the caret's line in the PDF (SyncTeX) |
| Alt+Z or Super+Shift+W | Toggle soft wrap |
| Ctrl+Q | Quit, keeping unsaved buffers |

The full list, with the command names used in `[keys]`, is in [CONFIGURATION.md](CONFIGURATION.md#commands).
