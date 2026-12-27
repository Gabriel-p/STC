# Running the Linux baseline

[Results](BASELINE.md) · [Performance protocol](../docs/PERFORMANCE.md) · [Separate Python language server test](README.md)

Run from the STC directory on the reference desktop. The benchmark uses a private X server, temporary home and disposable copies. It can run alongside an existing Sublime session. Keep other CPU and I/O activity low. Allow about 400 MiB for the fixtures and several minutes for the repeated large-file opens. The benchmark never clears the system's disk cache.

## Dependencies

Use system Python 3.12 with Pillow, Linux procfs and pidfds, libX11, libXtst, xauth, xprop, xrandr, Xvfb, DejaVu Sans Mono, and the standalone Sublime executable at `/opt/sublime_text/sublime_text`. Loaded trials additionally require ty, latexmk, pdfLaTeX and BibTeX. Set `TY` to an absolute executable path if it is outside PATH.

On this machine Xvfb was extracted locally from the Ubuntu package. If Xvfb is already on PATH the script uses that binary. Otherwise, with the X server dependencies installed, prepare it with

```sh
mkdir -p bench/.tools
(cd bench/.tools && apt-get download xvfb && dpkg-deb -x xvfb_*.deb .)
```

## Generate and run

```sh
python3 bench/fixtures.py
python3 bench/baseline.py idle
python3 bench/baseline.py launch
python3 bench/baseline.py editing
python3 bench/baseline.py search
python3 bench/baseline.py open
python3 bench/baseline.py loaded
python3 bench/fixtures.py --check
```

Run one task at a time. The generator verifies an existing tree in place and refuses mismatched data. To regenerate, move the previous fixtures directory aside first. Each manifest row records relative path, bytes, lines and SHA-256. The restore scenario in `restore/session.json` describes the intended unsaved edits and missing tab for later recovery tests.

Each task prints its timestamped JSONL output path. Save those paths and pass the six files to `python3 bench/report.py` as separate arguments. Pass only complete logs from one run. For a smoke test, append `--quick` to an individual task. Quick trials are excluded from reports. The idle task always needs its complete observation window. STC inserts and undoes one character before the 30-second settle period to exercise its frame timer. Interrupted and failed trials stay on disk. A handled failure also saves the private screen for diagnosis.

## How to interpret the data

- Each suite launches its own authenticated, TCP-disabled Xvfb session at 1280×800, 96 dpi and scale 1. No host display socket, Wayland session or desktop D-Bus address is used. The settings and environment metadata appear on the first line of the log. Test inputs go through XTest. Screen reads use XGetImage.
- A matching window title locates the editor. Its PID, executable and temporary home are checked before the harness takes ownership. Only the verified editor process is signaled through its pidfd during cleanup. App startup includes window detection, focus and these checks.
- Each application needs its own reference images. For Sublime the harness learns the exact top two text rows before and after inserting an x. It requires unique reference states and exact pixel matches. It measures with a monotonic clock and polls after a 0.5 ms sleep. Each event stores the longest sampling gap during the final wait. Capture-only timings estimate the read cost. Keep these costs in both editors' numbers.
- Negative trial numbers are warmups. Each language gets 50 fresh launches and 50 existing-process opens. File order alternates. The reused-process test issues a CLI open, checks the requested text and an edit, undoes it, closes the tab and requires the original buffer to reappear. Each 10 MiB workload has hundreds of thousands of short lines.
- Editing alternates insert and backspace with ten operations per burst. The next input waits for the previous visible change. Each language gets four sessions of 250 measured edits. Tab switching uses Ctrl+Tab between two loaded documents. These tests measure response latency, not saturation throughput.
- Quick open alternates between `probeq` and `probez` from the prefix `probe`. Each has 20 matching fixture names. The test matches the visible result rows, then opens and checks each expected first hit. The window cannot display all 20 rows together.
- Loaded editing runs repeated standalone ty checks on eight copies of the small Python fixture or repeated clean latexmk builds of the paper. Each session finishes its last job and records successful job durations. This isolates CPU and I/O contention from LSP transport and editor integrations.
- The editor is deliberately isolated from user plugins, real projects and custom settings. For STC, reuse the same display, source fixtures, input schedule and endpoints. Adapt window identification, app launch, CLI open and reference regions. Measure native Wayland presentation separately.

## Optional local source comparison

The `local` task opens disposable copies of two existing sources in the same editor process as the 10 MiB test design. Choose files with distinct first lines and no sensitive content. It reads the supplied files, decompresses gzip input and records only the byte counts, checksums and timings. The originals are never passed to Sublime. Do not mix these rows with the fixed-size workloads.

```sh
STC_PY=/path/to/module.py STC_TEX=/path/to/article.tex python3 bench/baseline.py local
```

Pass this additional log to the report tool for the local comparison. The reference run used the ASteCA synthetic module and TeX Live's EuroTeX 2005 examplep article. No copy of either source is required for the standard tests.

## STC 0.2

From the project root start with `./build.sh` and generate or verify fixtures. The STC driver uses the same private X server, physical input events, file sizes, timing endpoints and repetitions. It adds a temporary D-Bus session without desktop service activation. GTK receives subsequent open requests over this bus.

The driver writes `~/.config/stc/settings-user.ini` (`settings.ini` too for builds before 0.7.4) in the private home with `hot_exit=false` and `remember_session=false`, matching the Sublime profile, and deletes `~/.local/state/stc` before each launch so no trial restores journals or tabs from the previous one. The reused-process open now follows the Sublime sequence exactly: open, edit, undo, close the tab with Ctrl+W and wait for the small Python file to reappear. The first editing session per language also records 50 Ctrl+Tab switches between the two small sources as `switch.<name>`.

```sh
build/stc-unit
python3 tests/editor.py
python3 tests/stress.py
python3 tests/wayland.py
python3 tests/frames.py
python3 tests/workflow.py
python3 bench/stc.py launch
python3 bench/stc.py open
python3 bench/stc.py editing
python3 bench/stc.py loaded
python3 bench/stc.py idle
```

Input checks require xclip and setxkbmap. The Wayland check uses the Weston files from `./tools-local.sh --wayland-test`. It runs GTK in a nested Wayland compositor, with XTest input sent through its X11 backend. No host desktop session is driven. Set `TY` for the loaded trial as above. The optional `local` task expects UTF-8, so convert legacy text only in a disposable copy.

`build/stc-unit` needs no display. It checks journal replay, indentation detection and every save outcome in a temporary folder under `TMPDIR`. The other tests save in place inside the private home, so each one writes its own copies of the fixtures first. `tests/editor.py` covers byte-exact round trips, multiple selections, clipboard, dead keys, previews, conflict and hard-link prompts, symlinks and permissions. `tests/workflow.py` covers the milestone 2 workflows. Its `kill_during_save` case is the milestone exit test: it kills STC with SIGKILL at eight points of a 110 MiB save, requires the file to hold exactly the old or the new bytes, and requires the next launch to recover and save the unsaved text. Its output lists which outcome each kill produced. The workflow test runs with default settings, so hot exit and session restore are on there.

For external timing, pass the five standard uninstrumented STC JSONL logs and optionally the local source log to the report command described above. Keep trace runs separate. Repeat `editing` or `loaded` with `--trace` for internal timings. The driver stores the edit-to-GDK-after-paint times in microseconds in each session's `key_paint` record. Run `python3 bench/trace_report.py` with the two trace log paths to verify counts and compute percentiles. The observed callback time follows a Scintilla paint notification. It is not a physical presentation timestamp.

Use `--plain` and `--wrap` on the driver to vary styling and soft wrapping. The shorter frame test runs all four combinations on a wrapped-prose fixture. For a normal interactive launch use the equivalent environment flags `STC_PLAIN=1`, `STC_WRAP=1` or `STC_TRACE=1`. `STC_CONFIG_DIR` and `STC_STATE_DIR` move the settings and recovery folders. Milestone 1 logs were taken with the 0.1 driver, which reopened the small file instead of closing the tab and saved through the `STC_COPY_TO` test hook that 0.2 removes.

## STC 0.3

The `search` task matches the Sublime quick-open run. STC opens the 50,000-file fixture project with the small Python file, waits four seconds for the index, types `probe` into Go to File and then alternates `q` and `z` with Backspace, timing each refinement through the first matching pixels of the result rows. It finishes by opening the top hit for both queries and checking the window title. With `--trace` it also stores the key-to-after-paint time of every palette update in a `palette_paint` record.

```sh
python3 tests/project.py
python3 bench/stc.py search
python3 bench/stc.py search --trace
```

`tests/project.py` covers the milestone 3 workflows in a private home. `navigate_while_indexing` is the exit test. It sets `STC_SCAN_DELAY_US=40000`, so reading each of the fixture's 500 folders takes 40 ms and the scan lasts about five seconds. While the scan runs, it uses Go to File on the partial index, types in the editor, opens a folder in the side bar from the keyboard and previews two files. After the index completes it checks the top hits, Escape, `name:line`, ignored files and Go to Symbol. `find_and_cancel` sets `STC_SEARCH_DELAY_US=800` to slow each searched file. It supersedes one search with another, types in a file while the second runs, cancels it from the command palette and checks that only part of the project was searched. It then runs a full search, steps to the first result with F6 and checks that unsaved text is searched. `ignore_rules_and_tree` covers a negated `.gitignore` rule in a subfolder, the built-in excludes, a PDF kept out of Go to File, a symlink loop and a symlinked duplicate folder, a file created outside STC reaching the tree and the index, and opening a folder and a `file:line` in the running instance. `search_folders`, added in 0.6.6, searches folders outside the project, several at once, with globs, `<open folders>` and `<current file>`, checks that a missing folder is reported, and reads the results with context lines. `build/stc-unit` checks glob and ignore matching, `.git/info/exclude`, the `[files]` pattern lists, the index's symlink handling, ranking and search. `replace_with_recheck` edits one match after a search and checks that Replace skips it. The two delay variables are test hooks only.

With `STC_TRACE=1`, each latency line on stderr (`edit`, `palette`, `paint`) has two times in microseconds. `us=` runs from the input event to GDK's after-paint signal of the frame that shows the change. `frame=` runs from that frame's before-paint signal to its after-paint signal. Their difference is time spent waiting for a frame: on Wayland GTK waits for the compositor's frame callback, while on the private X server, which has no compositing window manager, it draws at once. The idle record stores `pss_kib` and `private_kib`. PSS includes a share of the Mesa and LLVM pages other desktop processes map, so compare idle memory between builds by private memory. Set `STC_APP` to a binary path to run the driver against another STC build, such as an earlier milestone's. `STC_NO_SHAPED_CACHE=1` turns off the Scintilla shaped-text cache from `patches/`, for comparing frame times or rendering. `tests/editor.py` compares the pixels of both settings.

## STC 0.4

```sh
python3 tests/python.py                     # Or name tests: python3 tests/python.py slow_server
export TY=/path/to/ty RUFF=/path/to/ruff
python3 bench/stc.py launch --python-tools
python3 bench/stc.py editing --python-tools
python3 bench/stc.py idle --python-tools
```

`tests/servers.py`, added in 0.8.7, has the same fake server in files that are not Python: `general` as its argument makes it ask for its settings, complete keys with a colon in lists that go on, and find definitions and references, and `checker` makes it only find problems, at a save. `other_files` goes through all of it in a kind of file STC does not know, with a server that is killed; `two_servers` has two in one file and one that is not installed; `beside_latex` checks that STC's own lists come first; `set_up` goes through the list of known servers, and `changed_settings` changes the sections while files are open.

`tests/safety.py`, added in 0.8.8, makes things fail around unsaved text: Undo and typing during a save, a save that is refused, a recovery folder or log that cannot be written, a log that cannot be read or is damaged, a file there is no memory for, and files named like STC's temporary ones. The unit checks make each step of taking over the text of a dead instance fail.

`expressions` in `tests/window.py`, added in 0.8.9, goes through the find bar's regular expressions: replacements, steps over empty matches, lines of a million letters and patterns that would take hours. The unit checks compare several thousand random patterns with GLib's engine.

`tests/copilot.py`, added in 0.8.8, never talks to GitHub: `tests/fake_copilot.py` stands for its server, with an account that is a file, and a small web server for the download. It checks what is shown, what each key takes, what the server is told and when, the way from the question to the first suggestion and back, and that nothing starts or is sent before Copilot is turned on. `KEEP_SHOTS=FOLDER` keeps its pictures.

`tests/python.py` runs in a private home like the other tests. Most cases use `tests/fake_lsp.py`, a fake language server that keeps its own copy of each document from STC's changes, writes it to `FAKE_LSP_DUMP`, publishes a warning for each `TODO` and answers hover, completion, formatting and an organize-imports action. It uses UTF-16 positions unless `FAKE_LSP_ENCODING=utf-8`, and `FAKE_LSP_DELAY_MS` sends every message that much later. `sync_and_offsets` edits around an emoji, an accent and tabs in both encodings and requires the server's copy to match the file byte for byte, then checks hover positions, completion, formatting and a versioned edit. `slow_server` delays the servers by 1.5 s. It types an emoji before a diagnostic and checks that only the newest diagnostics are shown. It checks that format on save times out to an unformatted save, that a late reply changes nothing, that text typed during a save stays unsaved, and that an edit computed for older text is refused. Its typing check looks for stalls and STC's own frame time, because the private X server adds 16–19 ms to every key. The benchmarks judge the 20 ms budget. `server_crash` starts a server that always fails, `tools_absent` runs with neither tool on PATH, and `project_trust` checks that a project's own `.venv/bin/ruff` runs only after its interpreter is chosen, or with `venv_tools=always`. `hover_card`, added in 0.6.6, runs without a type checker: it rests the pointer on two names, moves onto the card and off it, clicks "Go to Definition" into another file, and uses F12. `hover_fixes`, from 0.7.6, clicks the fixes in the card over a problem, undoes one, checks that a slow server does not hold the card, and sorts imports with Ruff when `RUFF` names it.

`python_scenario` is the milestone exit test, the DESIGN.md scenario with the real tools. It finds ty and Ruff through `TY` and `RUFF`, PATH or uv's cache, and is skipped without them. It builds a project with two environments that each hold one package and switches between them, checking which import ty reports as unresolved. It then formats with Ruff, inserts `breakpoint()` and runs with F5. In pdb it calls a function that writes the object to inspect to a file and lets the program end. At a prompt it imports the file, interrupts a busy loop from the palette, follows a traceback with "Python: Go to Traceback Location", and SIGKILLs ty. It checks that editing, saving and the prompt still work and that ty comes back. It finishes by double-clicking a traceback line in a REPL tab. Every test that starts STC through `tests/workflow.py` now fails if GTK printed a critical warning.

`--python-tools` gives the benchmark driver's STC the `TY` and `RUFF` executables, so Python files start both servers as they would on a configured desktop. It also turns off automatic completion, because the list would cover the pixels the driver compares. Without the option, neither tool is on the private PATH and the Python features stay off. `--env NAME=VALUE`, which can be repeated, sets a variable for STC, such as `STC_NO_SHAPED_CACHE=1`. Comparisons between builds are only fair in alternating runs on the same desktop at the same time: run the other build with `STC_APP`. Launch times on the reference laptop moved by about 10 ms between sessions with background load.

## STC 0.5

```sh
python3 tests/latex.py                      # Or name tests: python3 tests/latex.py latex_scenario
python3 bench/stc.py launch
python3 bench/stc.py editing
python3 bench/stc.py idle --latex           # Observe small.tex, with the spelling dictionary loaded
```

`tests/latex.py` needs TeX Live's latexmk, pdfLaTeX and BibTeX, the `synctex` command and the Hunspell library. It runs in a private home like the other tests. `latex_scenario` is the milestone exit test with the real tools: it starts in `source files/chapter 01.tex`, finds the main document from its includes, fixes a misspelling with Ctrl+., completes a citation, builds, fixes an undefined command by double-clicking its line in the build panel after resting the pointer on its mark to see the message, builds again, and checks the forward search sent to a stand-in `flatpak` that records its arguments. A real `synctex view` confirms the line maps into the PDF. It then runs the inverse-search command that STC gives for Flatpak Okular, as Okular would, and checks that STC opens the line. Typing marks the PDF stale. With a latexmk wrapper that waits, it starts a rebuild, types, cancels, and checks that the wrapper's process is gone. `missing_tools` runs without latexmk, without the engine a `% !TEX program` asks for, and with biblatex but no Biber. `ambiguous_roots` asks once between two documents that include one chapter and reports a cycle of `% !TEX root` comments. It also finds a `\documentclass` placed after 100 KiB of comments, since only the start of a file is read first, and the main document of a long chapter from its root comment. `failed_bibliography` breaks a `.bib` entry after a good build and checks the BibTeX error, the note that the PDF came from a failed build, and F6 into the `.bib` file. `snippets_and_navigation` fills a figure snippet with Tab, follows F12 from a citation and adds a word to the personal dictionary.

`idle --latex` observes STC with `small.tex` open instead of `small.py`, so the spelling dictionary is in memory. Logs get a `-latex` suffix.

## STC 0.6

```sh
python3 tests/beta.py                       # Or name tests: python3 tests/beta.py crash_guard
python3 tests/docs.py                       # CONFIGURATION.md against the code; --write regenerates the command table
python3 bench/stc.py editing --load cpu     # Any task under a background load: cpu, tools or io
python3 bench/stc.py editing --load terminal --load cpu
python3 bench/baseline.py editing --load cpu
```

`tests/beta.py` runs in a private home and installs into a private prefix. It never touches `~/.local`. `update_keeps_text` installs the 0.5 reference binary from `.local/ref/`, quits with unsaved text, installs this build, checks the text survives, kills STC with SIGKILL, rolls back to 0.5 with the installed `install.sh` and checks that 0.5 recovers the text. It then rolls forward, saves, uninstalls and checks the state folder is kept. `restart_into_update` installs a second build while the first runs, opens a file with the `stc` command and checks the notice, then runs "STC: Restart" and checks the process keeps its PID, runs the new executable and keeps the unsaved text. `crash_guard` sends SIGSEGV during a session restore of a 100 MB file and checks the crash report, the next start's notice and skipped session, the symbolized report, and that a second interrupted start keeps the journals for the start after it. `newer_journal` keeps recovery data marked `format=2`. `corrupt_state` fills every settings and state file with garbage and checks that STC starts, says so and saves. `full_disk` runs STC under `prlimit --fsize`, so journal writes and a save fail; it checks the unprotected-text message, the save error, that the file is unchanged, and that Ctrl+Q asks before quitting. `tests/latex.py queued_build` presses Ctrl+B during a slow build, keeps typing and checks that the file holds the text from the moment of the key press, not later typing.

`--load` runs a load for the whole task, and can be repeated to combine loads. `cpu` runs one busy process per logical CPU. `tools` loops ty over eight copies of `small.py` and latexmk over the paper. `io` rewrites 64 MiB with `fsync` while another process streams the 10 MiB fixtures past the page cache. The STC driver adds four loads inside the editor, for `editing` and `loaded` only:

- `terminal` runs a Python program with F5 that writes to stderr without pause. From 0.6.5 its REPL tab streams into the right of two columns; before, it was the terminal panel.
- `build` presses Ctrl+B every ten keys in `small.tex`, with the viewer and build panel turned off.
- `scan` opens a hard-linked copy of the 50,000-file project and changes a file at its top every half second, so the index rescans continuously.
- `search` opens the project in two columns and reruns Find in Files for `value` every ten keys. Its 50,000 matches stream into the right column.

With a project open, builds before 0.6.1 hide the side bar, so the compared pixels stay in place. From 0.6.1 the side bar and the menu bar are shown in every run, so `bench/stc.py` reads the build's version and compares a box 241 pixels further right and 25 lower, 180 pixels wide so it stays inside the left of two columns. Go to File rows move down by the menu bar's 25 pixels. With `--trace`, the log counts the completed scans and searches. Under load, the editing log also records the peak PSS of STC's whole process tree, sampled every 250 ms, and `report.py` prints it. Logs get a `-load-<kind>` suffix. With `--trace`, STC's own trace for each session is kept beside the log as `.trace`. A failed run also keeps the screen at the moment of the failure as `.png`, the trace as `.failed-trace` and any crash reports in a `.crashes` folder. `tools` needs `TY`, as for `loaded`.

## STC 0.7

```sh
python3 tests/brackets.py                   # Or name tests: python3 tests/brackets.py python latex
python3 tests/hardwrap.py
python3 tests/blocks.py
python3 tests/changes.py
python3 tests/papers.py
python3 tests/encodings.py
python3 tests/tables.py
python3 tests/settings.py
python3 tests/projects.py
TY=/path/to/ty python3 tests/assist.py
python3 tests/spelling.py
python3 tests/branch.py
```

`tests/brackets.py` types brackets and quotes in Python, LaTeX, Markdown and plain text, with selections, two carets, undo, paste, Backspace and Enter, and compares what is saved. `highlight` checks which pair is underlined. `tests/hardwrap.py` turns Hard Wrap on with and without a selection, types past the ruler at the end and inside lines, with two carets, undo and after a restart, and compares what is saved. `tests/encodings.py` edits files in Windows-1252, ISO-8859-2 and UTF-16 and compares their bytes, saves a character that the encoding lacks, recovers unsaved text after SIGKILL, searches a project of mixed encodings and edits a 165 MiB file. In `tests/python.py`, `hover_paint` keeps the definition card open while diagnostics arrive, which crashed 0.6.9.

`tests/blocks.py`, `tests/changes.py` and `tests/papers.py`, from 0.8.3, cover folding, selections, pasting and the symbols of a project; the old text of a change, reverting it, git blame and the local history; and citations and previews. Citations come from a server inside the test, so nothing is sent out. The previews need `pdflatex` and `pdftocairo`. Python cells are in `tests/repl.py`.

`tests/tables.py` opens CSV and other tables, checks the colours of the columns on the screen and the names of the fields, lines columns up and back, runs SQL queries, and finds errors from the right-click menu. It needs `python3` with `sqlite3`.

`tests/settings.py`, from 0.7.2, checks that the long file of 0.7.1 is reduced to its changes and works the same, that `keymap.ini` moves into it, that the settings open in one window of their own with the read-only defaults on the left (`side_by_side`), which a second request brings forward and which asks about unsaved changes, that what is saved there holds in the other windows (`outside`), that a file with errors is not saved, that errors written by another program are told at the start and while STC runs, and, in `renamed`, that `settings.ini` becomes `settings-user.ini`, also in the session. From 0.7.6 `closing` checks when the settings close with the other windows, and `conflicts` that keys two commands want are pointed out, saved and settled. `tests/assist.py` checks the arguments of a call, the card of a completion and completion without a server against `tests/fake_lsp.py`, and with ty when `TY` names it. In `tests/window.py`, `jump_back` goes back and forward across edits, files and closed tabs, `syntax_click` chooses a syntax from the status bar and `zoom_keys` types Ctrl++ with Shift.

`tests/projects.py`, from 0.7.3, runs several windows at once. `save_and_reopen` makes a project of a window with panes, folders and unsaved text and compares what comes back. `side_by_side` has two projects and the plain window open, sends files to them from the command line, ends one with SIGKILL and checks that only its own window recovers its text. `other_ways_in` opens two projects with one command and sends jumps from a PDF viewer to them. `moved`, `outside_changes`, `damaged` and `save_as_again` move, copy, delete, change, damage, protect and replace project files. `new_project`, from 0.7.4, opens an empty window from the menu's command and saves it as a project. `opened_last`, from 0.7.5, starts STC without files after a project was closed or crashed, after "Close Project", after the plain window was used and with the project's file gone. `project_type` in `tests/beta.py` installs STC and opens a project through the desktop's file type.

`tests/spelling.py`, from 0.7.4, needs the Hunspell library. `marks` counts the misspelled words of Python, Markdown, LaTeX, plain text and a language that is not checked, fixes one with a suggestion, ignores one and turns the check off. `dictionaries` turns one on from the list, adds one from a file, and has one missing. `large` types into 2 MB of text with a mistake in every line while it is checked. `tests/branch.py`, from 0.7.4, has another program commit and change branches, checks the click with and without a program, the marks in the side bar (`marked`, from 0.7.5: unsaved, changed and new files, in closed folders too, and none after a commit), and types while a `git` that takes 1.5 seconds answers.

## STC 0.6.1 to 0.6.8

```sh
python3 tests/window.py                     # Or name tests: python3 tests/window.py panes
```

`tests/window.py` covers the window changes in a private home. `defaults` starts with no settings and checks that the bundled font is added and is the family Pango picks for the editor, that the side bar on the left and a 110-pixel minimap are shown, and that every menu item names a real command once the trace reports `menus filled`. It then clicks low in the minimap, drags the shade back up and turns the wheel over it, and checks how far the editor scrolled each time. Since 0.6.3 it also checks that the scrollbar is right of the minimap and that clicks near its ends scroll to the end and back. `empty_group` waits for the minimap's first document, closes the only tab, types and checks that the text went into a new untitled tab. `panes`, which replaced `layouts` in 0.6.3, makes a pane to the right with Ctrl+K Ctrl+Right and checks the tree the trace prints, that the new pane got an empty tab and that the focus stayed. It goes to the pane and back with Ctrl+K and an arrow, makes a pane below, removes it with Ctrl+K Ctrl+Shift+Down, closes a pane from the palette, moves a file to a new pane from the tab's right-click menu, and checks after Ctrl+Q and a new start that the tree returns and the pane left without files gets an untitled tab. `presets` checks that groups added by Ctrl+3 and by Alt+Shift+3 start with an empty tab too. `tab_bar` clicks the + button, double-clicks the empty tab bar and a tab, and uses the + of a second pane. From 0.6.4, `tab_drag` drags a tab before another in its bar, then to a second pane's bar and onto its text, and checks where each lands and that no text was inserted. From 0.6.6, `tab_slot` holds a tab over another pane's bar, its text and the side bar and checks that the slot opens where the tab would land, follows it and closes, and that a tab dropped nowhere stays. `quick_quit` ends STC at 14 moments up to 300 ms after its first frame and requires a clean exit. `dirty_tab` looks for the orange line under an edited tab, selected and not, and not under a clean one. `escape_panel` runs a build that fails and closes its panel with Escape, from the editor, where extra carets go first, and from the panel. `ibus_click`, skipped without `ibus-daemon`, starts a private ibus daemon, makes three panes at a time and clicks across them; 0.6.3 crashes on the first round. `folder_tree` right-clicks a file and a folder and checks that a menu opened and nothing was previewed, renames the open file through the menu and its prompt, makes a file in a folder, goes up to the home folder and back, and checks that the browsed folder returns after a restart and that Reveal in Side Bar finds the file there. `about` opens the About dialog from the palette and the gear menu and checks its light pixels in the middle of the window. `menu_contrast` opens the gear menu with the default theme and, when it is installed, `io.elementary.stylesheet.blueberry`, and checks that the labels have many light pixels, most of the menu is dark and no row is a light separator line; 0.6.2 fails it under elementary. It also opens View > Layout and checks that the submenu has no light boxes behind its rows, which 0.6.3 had. `sidebar_and_menu` hides and shows the side bar, moves it to the right, hides the minimap, opens the gear menu with a click and with F10, uses the side bar's button on both sides, and checks after a restart that all of it was remembered. `messages`, from 0.7.5, checks that messages at the bottom go after some seconds, also that of "New Project" in the window it opens. `marks`, added in 0.6.2, starts a fake language server that warns on every TODO and reads pixel rows of the minimap. It checks that a warning puts a square at the left edge of its line and not of the next, that a selection fills the gaps between its lines' bars and is cleared when the caret moves, and that find highlights cover the matching lines and go when the find bar closes. From 0.7.7 `open_files` checks the list of files above the folders, `close_commands` those of the tab's menu, and `themes` the colours of the window in both themes, switched from the palette and from the file, and after a restart.

From 0.6.7, `file_drop` runs `tests/dragsource.py`, a small window that offers files as a file manager does, and drops them on the text and the bar of either pane and a folder on the text; it checks the pane, that nothing was inserted and that the source is never asked to delete. `scroll_end` turns the horizontal wheel past the widest line, compares the screen after a tab switch and a restart, and deletes the line. `word_marks` double-clicks a word and reads the pixels of the minimap and the text before, during and after a search. `tree_rows` checks the lit row and the hidden files choice across a restart. `tests/wayland.py` also compares the screen before and after the palette and the hover card, whose shadows used to stay.

From 0.6.9, `find_field` reads the pixels of selected text in both find fields under the elementary theme, `results_overview` checks the minimap of Find Results, `follow_file` the side bar row for files inside and outside the project, `sidebar_font` the rows' heights as the setting changes, `problem_list` where the text goes with the arrows, Escape and Return, and `markdown_page` the light page.

From 0.6.8, `added_folders` adds three folders with the file dialog and checks the tree, Go to File, Find in Files, a file made later, a restart and taking the first folder out. `changes` makes a git repository and reads the pixels of the change margin through edits, saves, `git add` and `mini_diff=false`. `side_bar_icons` reads the icons' colours and the monitor. In `tests/beta.py`, `icon_shows` writes a stale icon cache before installing and asks GTK for the icon; in `tests/python.py`, `format_on_save` saves with Ruff missing, starting, slow, and installed by a stand-in for uv, and with the real Ruff named by `RUFF`, which also sorts a block of imports. `tests/wayland.py` also checks the app_id.

```sh
python3 tests/repl.py                       # Or name tests: python3 tests/repl.py prompt
```

`tests/repl.py`, added in 0.6.5, covers REPL tabs. It reads a tab by selecting all of it and copying. `run_file` changes two files, presses F5 and checks that both were saved, the exact text of the tab, that the ended tab cannot be changed and closes without a question, and that a traceback opens its line. `prompt` types at a prompt and checks editing at the start of the input, that the output cannot be changed, history, output that arrives while typing, Ctrl+L, the interrupt, Kill from the right-click menu, and that closing the tab and quitting end the process. `discovery` runs a file with each interpreter source and checks the variables from a login shell's `~/.profile`. `panes` covers `open_repl_in_group`, and `options` covers `view_auto_close` and `history_arrows`. `output` runs a progress bar with colours in a hidden tab, answers `input()`, and kills a program that has printed without pause for four seconds, checking STC's response time and memory. The unit checks cover the pipes and the escape sequence filter. These tests and `tests/python.py` keep their homes in `/tmp`, so a `.venv` above the repository is not found.
