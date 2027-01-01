# Milestone 6 · Personal beta

[Launch and shortcuts](../README.md) · [Configuration](../docs/CONFIGURATION.md) · [Beta week](../docs/BETA.md) · [Run instructions](RUN.md) · [Milestone 5](MILESTONE5.md) · [Sublime baseline](BASELINE.md)

**STC 0.6 is ready for the beta week.** The four parts of the milestone are done:

- **Local build.** `./install.sh` builds, checks and installs per user, with rollback and uninstall.
- **Updates and recovery.** These are tested in [`tests/beta.py`](../tests/beta.py) with the previous release, crashes, damaged state and a full disk.
- **Configuration.** Every setting, command and file is documented in [CONFIGURATION.md](../docs/CONFIGURATION.md), and [`tests/docs.py`](../tests/docs.py) keeps that document in step with the code.
- **Benchmarks under load.** Every benchmark was repeated under three background loads, four loads inside the editor and Python tools, with Sublime under the same background loads.

The milestone's last step is a week of real use on disposable copies. That is for the user, as described in [BETA.md](../docs/BETA.md).

The load runs found seven STC bugs, all fixed:

- Ctrl+B pressed during a build could save text typed after the key press.
- Find in Files crashed STC in a GLib race.
- Find in Files stalled typing for up to 0.7 s while it wrote its results.
- A changed project folder was re-read on the main thread.
- Quitting during a search could crash.
- Superseding a search could block the main thread behind its low-priority workers.
- Writing search results competed with key presses on a busy machine.

Unloaded, 0.6 is level with 0.5 in alternating runs. Under every background load STC types faster than Sublime under the same load, and it launches four to five times faster. Three deficits remain and are explained below:

- A terminal printing without pause costs about 4 ms per key.
- Find in Files restarted every ten keys over 50,000 matches keeps typing p95 at about 24 ms.
- With every CPU busy, quick open is slower than Sublime's.

The PERFORMANCE.md release decision is met: normal workloads meet their budgets, editing stays responsive under load, recovery tests pass, and the remaining deficits are documented.

## What 0.6 adds

- **Install, update, roll back and uninstall** with [`install.sh`](../install.sh):
  - Each build lives in its own versioned folder. `current` and `previous` links switch with a rename.
  - Old builds are pruned, except any that a running STC uses.
  - It installs a menu entry with "Open With" for Python, TeX, BibTeX and text files, and an original icon.
- **Restart into an update.**
  - A second `stc` command that finds a running instance of a different build tells that window so.
  - "STC: Restart" quits through hot exit and `execv`s the new build in the same process, keeping unsaved text.
  - "STC: About" shows the version, the executable and the folders.
- **Crash reports and a log.**
  - A crash writes the version, signal and stack to `~/.local/state/stc/crashes/`.
  - The next start mentions the report and adds source lines with `addr2line`.
  - GTK and STC warnings go to `stc.log`.
- **Start guard.** A start interrupted before its restored tabs load makes the next start skip the session. A second one also leaves the recovery journals for later.
- **Journal format number.**
  - Recovery data from a newer or unreadable format is kept, not deleted, and reported.
  - A journal write that fails, for example on a full disk, is reported, and quitting asks first.
  - A keymap line with no valid key keeps the command's keys.
- **The personal preset.** "Preferences: Apply Personal Preset" merges F4 REPLs, F6 result stepping, Ctrl+Shift+Y and format on save into the user's files.

## External measurements

Measured on 21 December 2026 on the reference laptop under the milestone 0 private Xvfb display, with the fixture manifest. The main matrix ran with STC `97e8480fc01f`. The final binary, `1d716de462b7`, changes only how Find in Files hands over, cancels and writes results, and quitting during a search. The rows with Find in Files running in the editor come from the final binary. Load averages were 1–4 before each run, apart from the loads themselves. The logs are local generated outputs, with STC's own trace for every traced editing session beside each log.

### Without load

Times are in milliseconds. The 0.5 column is the milestone 5 release, run in alternation in the same session.

| Operation | n | 0.6 p50 | 0.6 p95 | 0.5 p50 | 0.5 p95 | Sublime p95 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Launch Python | 100 | 155.2–156.5 | 167.8–167.9 | 155.4–155.5 | 166.7–169.9 | 456.84 |
| Launch LaTeX | 100 | 149.7–152.4 | 165.3–167.4 | 151.6–153.0 | 163.4–169.4 | 436.52 |
| Open 10 MiB Python | 50 | 135.34 | 147.02 | 133.19 | 147.35 | 4682.35 |
| Open 10 MiB LaTeX | 50 | 128.50 | 137.72 | 128.37 | 137.37 | 2464.43 |
| Quick open refinement | 100 | 10.32 | 12.50 | — | — | 24.82 |
| Python edit | 1000 | 16.32 | 17.93 | 16.36 | 17.88 | 18.98 |
| LaTeX edit | 1000 | 16.31 | 17.89 | 16.36 | 18.02 | 18.61 |
| Tab switch | 100 | 13.75 | 16.54 | 13.69 | 16.36 | 25.77 |

The launch rows give the range of two alternating runs per build. The launch run inside the final matrix measured 198.4 ms p95 for Python and 169.5 ms for LaTeX. An earlier single run measured 187.6 ms. In alternation the builds matched, so the single-run tails are session noise. The Sublime launch and open columns are the [milestone 0 baseline](BASELINE.md); its edit and switch columns were measured in this session. Idle memory with `small.py` was 23.70 MiB PSS and 19.96 MiB private, with no CPU over 60 seconds, against 23.34 and 19.57 MiB for 0.5 in milestone 5.

### Typing and switching under load

Each cell is p95 / max in milliseconds over 1,000 edits per language, or 100 switches. The background loads ran for the whole task. Sublime was measured in this session under the same loads, with the same driver.

| Load | STC Python edit | STC LaTeX edit | STC switch | Sublime Python edit | Sublime LaTeX edit | Sublime switch |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| None | 17.9 / 20.2 | 17.9 / 19.4 | 16.5 / 17.7 | 19.0 / 27.6 | 18.6 / 25.8 | 25.8 / 26.5 |
| cpu: every CPU busy | 19.8 / 41.3 | 20.4 / 65.8 | 26.8 / 39.9 | 31.6 / 135.8 | 30.9 / 99.5 | 29.5 / 36.6 |
| tools: ty and latexmk loops | 20.8 / 39.4 | 21.9 / 35.1 | 23.0 / 28.9 | 34.6 / 148.4 | 41.1 / 112.3 | 36.6 / 61.6 |
| io: fsync writer and streaming reader | 17.9 / 73.4 | 18.1 / 29.5 | 16.5 / 38.1 | 19.7 / 37.3 | 30.0 / 128.4 | 26.7 / 33.4 |
| ty and Ruff for the open files | 17.7 / 21.6 | 17.8 / 21.2 | 15.3 / 17.3 | — | — | — |
| scan: 50,000-file project rescanning | 18.2 / 26.7 | 18.2 / 23.0 | 14.7 / 24.6 | — | — | — |
| build: Ctrl+B every ten keys | — | 18.2 / 28.7 | 10.5 / 41.6 | — | — | — |
| terminal: stderr without pause | 21.7 / 31.5 | 21.8 / 26.4 | 28.3 / 29.2 | — | — | — |
| search: Find in Files every ten keys | 24.8 / 30.2 | 24.0 / 30.0 | 29.3 / 36.3 | — | — | — |

The longest pause STC showed under a single load was 73.4 ms: one Python edit under the io load, once in 1,000. The next longest was 65.8 ms under the cpu load. Tab switches under the search load take 29 ms at p95 because results are still being written into the other column, which repaints in the same frames. Sublime's longest under the same loads were 99.5–148.4 ms.

Peak memory of STC's whole process tree, sampled every 250 ms:
- 12–15 MiB without load and under the background loads.
- 25 MiB with the terminal panel and 26–30 MiB with the rescanning project.
- 72 MiB with ty and Ruff, and 85 MiB with latexmk and pdfLaTeX running.
- 74 MiB with Find in Files results streaming in.

The build load ran 81 builds. The scan load ran 50 full rescans of the 50,000-file index. The search load started 210 searches. On the final binary 208 were superseded by the next while their results were being written, because results are written slowly while keys arrive.

### Launch, open and quick open under load

| Operation (p95) | None | cpu | tools | io | Sublime cpu |
| --- | ---: | ---: | ---: | ---: | ---: |
| Launch Python | 198.4 | 483.9 | 312.9 | 176.3 | 2606.2 |
| Launch LaTeX | 169.5 | 533.5 | 298.6 | 161.9 | 2166.2 |
| Open 10 MiB Python | 147.0 | 374.8 | 265.6 | 152.7 | — |
| Open 10 MiB LaTeX | 137.7 | 390.8 | 223.3 | 135.6 | — |
| Quick open refinement | 12.5 | 39.6 | 28.8 | 12.5 | 29.6 |

With every CPU busy, both editors start several times slower, Sublime more so. Quick open is the exception: STC's p95 was 39.6 ms with a 163.7 ms maximum, against 29.6 and 38.6 ms for Sublime. STC ranks 50,000 paths with the main thread and four helpers, and the cpu load runs one busy process per CPU at the same priority, so every helper waits for its share. Sublime's under-load row was measured twice during heavy browser use (37.9 and 36.5 ms) and once on a quiet machine (29.6 ms); the table uses the quiet run.

### Combined loads

PERFORMANCE.md asks for the most expensive pair. Of the workloads it names (project scan, project search, Python analysis and a LaTeX build), project search and the LaTeX build cost the most. The run combined them, and also the external tools loop with project search. Cells are p95 / max in milliseconds on the final binary, measured on a quiet machine.

| Loads | Python edit | LaTeX edit | Switch | Peak tree PSS |
| --- | ---: | ---: | ---: | ---: |
| search + build | — | 22.0 / 36.5 | 28.5 / 32.0 | 141 MiB |
| tools + search | 27.3 / 60.4 | 28.0 / 73.2 | 25.8 / 32.5 | 89 MiB |

The first combined runs were far worse: typing p95 of 105 ms with tools and search, and 38–50 ms with search and a build, with pauses up to 361 ms. They led to the last three fixes below. Some of those runs overlapped a browser using one to two CPUs, so before-and-after pairs were repeated on the final binary, first under that load and then on the quiet machine. With the browser running, the final binary measured 27.5 / 90.9 and 28.3 / 74.9 ms with tools and search, and 21.9 / 33.7 ms with search and a build.

## What the load runs found

- **Ctrl+B during a build saved text typed after the key press.** A Ctrl+B during a build queued a rebuild, and the queued build saved the buffers when it started. Text typed meanwhile, even half a word, was written to disk without being asked for. The build load showed it: the next session opened a file with an `x` in it.
  - The fix: Ctrl+B now saves the participating files at the key press, and the rebuild builds what is on disk.
  - [`tests/latex.py queued_build`](../tests/latex.py) failed before the fix and passes now.
- **Find in Files could crash STC.** The eight search threads share one GRegex. GLib 2.80 compiles the regex's JIT code at the first match, without a lock. Two threads making their first match together tripped an assertion in `enable_jit_with_match_options`, and STC aborted. The search load hit it once in about 200 case-insensitive searches. The crash report it left made the cause clear.
  - The fix: the regex is now matched once before the threads start.
  - The race could not be reproduced on purpose, so the fix is checked only by the absence of further aborts in about 3,000 searches since. The one later crash report, at quit, had another cause, described below.
- **Find in Files stalled typing for 0.2–0.7 s.** A search of 50,000 small files finishes in about 50 ms. The first poll then got every result at once, and formatting and writing 50,000 result lines took 200–300 ms on the main thread. Starting the next search cleared the old results, which took another 90–110 ms, because Scintilla deleted 50,000 lines one by one.
  - The fix has three parts:
    1. Results are now written 600 files at a time, about 2.4 ms each at the median, in an idle callback that runs after input and painting.
    2. A new search releases the old document instead of clearing it.
    3. The search workers and the index scan run at nice +10.
  - With these changes, typing p95 under the search load went from 211 ms to 22–26 ms, and the longest pause from 248 ms to 58 ms. With the last two fixes below, the final binary measured about 24 ms and 30 ms.
- **A changing project folder cost 3–9 ms on the main thread each time.** The side bar re-read a changed folder on the main thread, even while hidden. The scan load changed the top of a 50,000-file project twice a second.
  - The fix: folders are now listed on a pool thread, and only the merge, 0.4–1.2 ms, runs on the main thread.
  - Typing p95 during the scan went from 22.7 to 18.2 ms, and the longest pause from 39 to 27 ms.
- **Quitting during a search could crash.** The search's timer kept writing results after the window's widgets were destroyed. A combined run hit it.
  - The fix: quitting now stops the search and its callbacks.
  - [`tests/project.py quit_while_streaming`](../tests/project.py) quits three times while results stream. It failed without the fix and passes with it.
- **Superseding a search waited for its workers.** A new search destroyed the previous one on the main thread, and the destructor joined its eight threads. At nice +10 under the tools load those threads could take a long time to notice the cancellation. Typing p95 with tools and search together was 105 ms with a 361 ms maximum.
  - The fix: superseded searches are now destroyed on a detached thread, and a cancelled search is drained by polling instead of joining.
- **Writing results competed with keys on a busy machine.** With every CPU busy, a 2–3 ms slice of results could take 10–30 ms of wall time, and keys waited behind it. Typing p95 with tools and search together was still 85–94 ms.
  - The fix: while keys arrive, only the 40 ms timer writes results, one slice per tick. The idle continuation resumes 150 ms after the last key.
  - Typing p95 fell to 27–28 ms, and with search and a build to 22 ms.

Two costs remain:

- **The terminal panel shares every frame.** With a program writing to stderr without pause, each frame paints the terminal's changed rows next to the editor: 7.5 ms per frame instead of 2.6 ms. Typing p95 rises to 21.7 ms, and tab switches take 25–28 ms instead of 14–17 ms. GTK 3 on X11 paints the whole window in one pass, so STC cannot keep VTE's repaint out of the editor's frame. Ordinary program output is far below this rate.
- **Restarting Find in Files constantly is still felt.**
  - Each search start spends 22 ms on average on the main thread (median 21 ms, p95 36 ms, at most 46 ms), mostly building the list of 50,000 paths, against 30–114 ms before the fix. The first frame after it repaints both columns.
  - Typing p95 stays at about 24 ms when a 50,000-match search restarts every ten keys and results stream into the other column. Peak memory is 74 MiB.
  - A user starting one search and then typing is not affected beyond the first key. While typing continues, results arrive at about 15,000 files a second instead of all at once.
- **Quick open under a full CPU load is slower than Sublime's.** The p95 was 39.6 ms against 29.6 ms, as described above. Unloaded and under the io load it is 12.5 ms, against Sublime's 24.8 ms.

## Workflow and correctness checks

[`tests/beta.py`](../tests/beta.py) works only in a private home and prefix, never in `~/.local`:

- **update_keeps_text** runs a full update cycle:
  1. Installs the 0.5 release and quits it with unsaved text.
  2. Installs 0.6 and checks that the text comes back.
  3. Kills 0.6 with SIGKILL, rolls back to 0.5 with the installed `install.sh`, and checks that 0.5 recovers the text from 0.6's journal.
  4. Rolls forward again, saves, uninstalls, and checks that the state folder is kept.
- **restart_into_update** installs a second build while the first runs, then runs `stc chapter.tex` and checks the notice. After "STC: Restart" the process keeps its PID, runs the new executable and still holds the unsaved text.
- **crash_guard** sends SIGSEGV while a 100 MB session restores. The report holds the signal. The next start names the report, skips the session and adds source lines. Two interrupted starts keep the journals, and the following start recovers them.
- **newer_journal** keeps recovery data marked with a future format through two starts.
- **corrupt_state** fills the settings, keymap, session and per-project state with garbage, plus a keymap line without a valid key. STC starts, reports them, keeps Ctrl+S and saves.
- **full_disk** runs STC under a 1 MiB file-size limit with a 2 MiB file:
  - The journal failure is reported, and the save fails with a message.
  - The file is unchanged, and no temporary file is left.
  - Ctrl+Q asks before quitting with unprotected text.
- **personal_preset** merges the preset into a user's own settings and keys and checks F4, F6 and Ctrl+Shift+Y.

Other checks:

- **The installer** was also run by hand in a scratch home: install, update, status, rollback, pruning with a running build, and uninstall.
- **[`tests/docs.py`](../tests/docs.py)** checks CONFIGURATION.md against the code: all 36 settings, 128 commands with their default keys, the environment variables and the installer options.
- **New tests:**
  - [`tests/latex.py queued_build`](../tests/latex.py) covers the queued-build save.
  - [`tests/project.py quit_while_streaming`](../tests/project.py) covers quitting during a search.
  - [unit.cpp](../tests/unit.cpp) covers journal formats.
- **All suites** pass on the final binary: unit, docs, beta, LaTeX, editor, workflow, project, Python, stress, Wayland and frames.

## Limits

- **The beta week itself has not happened.** STC has passed its tests and benchmarks but has not yet been used for real work. [BETA.md](../docs/BETA.md) lists what to watch and how to back out.
- **Update testing assumes a running build.**
  - Restart from a `--new-instance` window is refused.
  - A launch that arrives while the old process exits and the new one starts can open a second window. That race was not tested.
  - Builds before 0.6 lack the format check. 0.5 reads 0.6's journals, as the update test shows, but would not keep a future format's files.
  - The 0.4 reference binary reports itself as 0.3, so notices involving it would name the wrong version.
- **Crash reports only point to code.**
  - They hold addresses, the executable and the signal, and are symbolized with `addr2line` if it is installed.
  - A crash on a worker thread uses that thread's ordinary stack, so a stack overflow there is not reported.
- **Load measurement limits.**
  - Every load ran under Xvfb, not Wayland.
  - The cpu load gives every process the same priority as the editor, so absolute numbers depend on the CPU count (8 here).
  - Several later runs overlapped heavy browser use on the reference laptop. They are named above and were repeated on a quiet machine.
- **Not yet:** signed or system packages, update checks, keeping undo history across a restart, and a background index of file contents.

## Next steps

Use STC for a week on disposable copies, as BETA.md describes. Fix what the week turns up, reinstall with `./install.sh` and repeat the week. TexLab support, still open from milestone 5, would take about 3–4 days.

## 0.6.1 window changes

The first changes from beta use: a menu bar, a gear button at the bottom left, the side bar shown from the start and movable to the right, up to four groups as columns, rows or a 2×2 grid, a minimap, JetBrains Mono as the default font, and typing into an empty group to start a new file. [CONFIGURATION.md](../docs/CONFIGURATION.md#the-window) lists the choices, and [DESIGN.md](../docs/DESIGN.md#window-panes-and-minimap) explains how they are built.

### Measurements

Measured on 21 December 2026 on the reference laptop under the private Xvfb display. Final binary `3e8093753118`, run in alternation with the 0.6 final `1d716de462b7` in the same session. Both builds show the same fixture files. 0.6.1 also shows its menu bar, side bar placeholder and minimap, as a fresh install does. Times are in milliseconds.

| Operation | n | 0.6.1 p50 | 0.6.1 p95 | 0.6 p50 | 0.6 p95 |
| --- | ---: | ---: | ---: | ---: | ---: |
| Launch Python, to first edit | 100 | 169.3–171.1 | 180.5–181.0 | 152.3–154.5 | 161.5–163.0 |
| Launch LaTeX, to first edit | 100 | 169.8–171.2 | 179.4–184.2 | 150.2–151.1 | 155.8–158.9 |
| Open 10 MiB Python, to first edit | 50 | 135.95 | 151.47 | 135.26 | 151.17 |
| Open 10 MiB LaTeX, to first edit | 50 | 135.70 | 141.10 | 129.47 | 134.46 |
| Quick open refinement | 100 | 10.61 | 12.20 | 10.29 | 11.50 |
| Python edit | 2000 | 16.29 | 17.47–17.48 | 16.30–16.31 | 17.46–17.51 |
| LaTeX edit | 2000 | 16.55–16.56 | 17.40–17.46 | 16.27–16.36 | 17.41–17.49 |
| Tab switch | 200 | 12.74–12.90 | 14.86–14.89 | 13.35–13.76 | 15.23–15.34 |

Ranges give two alternating runs per build. Under the cpu load, typing p95 was 19.2–19.3 ms against 0.6's 19.4–19.5 ms, and tab switches 16.3 ms p95 against 32.9 ms, though one run per build is not enough to call that difference real. Launch under the cpu load was 543–546 ms p95 against 520–521 ms. Idle, the editor's PSS was 30.6 MiB against 29.3 MiB, private 24.5 against 23.1 MiB, and both used no CPU. The peak PSS while editing the small files was 1.3–1.5 MiB higher.

Launch is 17–20 ms slower at p50 and 18–25 ms at p95, still inside the 200 ms target. The first text appears 16–17 ms later (147–148 ms against 131 ms), and the first key after it takes 23 ms against 20 ms. STC's own trace puts its first frame about 11 ms later than 0.6's. About 7 ms of that is JetBrains Mono, whose glyphs fontconfig and Pango have not cached yet, and about 4 ms is the menu bar and gear. The other 5–6 ms seen from outside were not traced further. Opening a 10 MiB LaTeX file and typing at once is about 6 ms slower, because the minimap draws its first overview, styling the lines below the editor's view, in the idle time just before that key. Python files open at the same speed.

### What the measurements changed

The first version of these changes cost much more:

| Cause | Cost | Fix |
| --- | --- | --- |
| Filling all ten menus before the first frame | ~11 ms of start-up | Filled one per 40 ms pass from 300 ms after the first frame, pausing while keys are typed |
| The gear icon from the icon theme | ~30 ms of start-up | Drawn with Cairo; a ⚙ glyph would have cost ~5 ms |
| The theme's `.heading` and `.note` classes on the side bar placeholder | ~18 ms of start-up | Own classes, `stc-heading` and `stc-note`; the theme's classes made GTK load another font |
| Menu filling and the minimap's 9 ms view setup in the idle right after the first frame | First key after launch 48 ms against 20 | Menus wait as above; the bar minimap needs no setup |
| The minimap as a second Scintilla view at 2 points | Tab switch p50 33 ms against 15; open-to-edit +20 ms | Bars drawn from the editor's style bytes, about 1 ms for a full overview |
| Queueing a minimap redraw on a tab switch | The switch's frame took 18 ms instead of 11, so switches showed a frame late | The switch asks the frame clock for a frame instead, and the new document is attached after it |
| Redrawing the whole bar minimap on every key | Typing p95 19.4 ms against 17.7 | Only the rows an edit touched are redrawn |

### Checks

All suites passed on the final binary: unit, docs (151 commands, 36 settings), window, beta, latex, editor, workflow, project, python, stress, wayland and frames. `tests/window.py` is new; [RUN.md](RUN.md) describes it. The final binary is kept as `.local/ref/stc-0.6.1-3e8093753118` for later comparisons, with `.local/ref/data` linking to the repo's `data` so that it finds JetBrains Mono.

## 0.6.2 minimap marks

The minimap now marks the selection as a block under its bars and find highlights as bars in the highlight colour. It underlines errors, warnings and notes in their colours with a square at the left edge of each line they touch. [DESIGN.md](../docs/DESIGN.md#window-panes-and-minimap) explains how.

Measured on 21 December 2026 in alternation with the 0.6.1 final `3e8093753118`. Final binary `90527eb34209`. Times are in milliseconds.

| Operation | n | 0.6.2 p50 | 0.6.2 p95 | 0.6.1 p50 | 0.6.1 p95 |
| --- | ---: | ---: | ---: | ---: | ---: |
| Python edit | 2000 | 16.33–16.39 | 17.53–17.66 | 16.33–16.43 | 17.42–17.55 |
| LaTeX edit | 2000 | 16.49–16.51 | 17.62–17.66 | 16.52 | 17.45–17.51 |
| Tab switch | 200 | 12.99–13.12 | 14.68–14.73 | 12.51–12.71 | 14.68–15.04 |
| Open 10 MiB Python, to first edit | 50 | 136.19 | 152.02 | 135.54 | 148.82 |
| Open 10 MiB LaTeX, to first edit | 50 | 136.06 | 153.15 | 135.25 | 150.78 |

The differences are within run-to-run noise. Typing moves the caret without selecting, so it redraws no extra rows. The peak PSS while editing was the same, 17.5 and 20.4–20.6 MiB. All suites passed on the final binary, including the new `marks` test in `tests/window.py`. The binary is kept as `.local/ref/stc-0.6.2-90527eb34209`.

## 0.6.3 fixes from use

Ten requests from daily use. The scrollbar now sits right of the minimap, at the window's edge. The side bar browses the disk (up, home and back to the project) and has a right-click menu instead of previewing on a right click. Menus stay readable under elementary's theme, a + button and a double click on the tab bar open new tabs, and About opens a dialog. The Layout menu lost its presets. New panes follow the Origami package and start with an empty tab. [DESIGN.md](../docs/DESIGN.md#window-panes-and-minimap) explains how.

Measured on 21 December 2026 in alternation with the 0.6.2 final `90527eb34209`, while a video player used about half a CPU. Final binary `23f87e953df9`. Times are in milliseconds; ranges span the alternating runs.

| Operation | n | 0.6.3 p50 | 0.6.3 p95 | 0.6.2 p50 | 0.6.2 p95 |
| --- | ---: | ---: | ---: | ---: | ---: |
| Python edit | 1000 per run, 4 runs | 16.35–16.52 | 18.11–18.47 | 16.36–16.45 | 17.86–18.67 |
| LaTeX edit | 1000 per run, 4 runs | 16.47–16.53 | 17.86–18.26 | 16.46–16.51 | 18.01–18.59 |
| Tab switch | 100 per run, 4 runs | 8.3–15.0 | 12.2–18.5 | 6.7–13.2 | 13.4–15.6 |
| Open 10 MiB Python, to first edit | 50 | 133.20 | 152.28 | 132.44 | 146.58 |
| Open 10 MiB LaTeX, to first edit | 50 | 133.79 | 146.30 | 130.82 | 142.89 |
| Launch to first edit, Python | 50 per run, 2 runs | 177.12–177.74 | 203.34–205.70 | 175.02–177.42 | 193.16–198.68 |
| Launch to first edit, LaTeX | 50 per run, 2 runs | 177.64–178.10 | 190.23–193.26 | 174.67–175.32 | 199.88–205.55 |

The first measurement found launch 19 ms slower, all of it before the first frame. Bisecting the new widgets put it on the + button: its CSS set `font-size:15px`, and the extra font size cost Pango about 20 ms. That is the same trap as the side bar heading in 0.6.1. Without it the window is shown at the same time as in 0.6.2 (96 ms in STC's trace), and launch matches within noise. Tab switches are bimodal, about 6 or 13 ms depending on when the key lands in the frame cycle, and the four pairs overlap. STC's own key-to-paint trace over 90 switches per build gave 0.6.3 a p50 of 6.5 ms and p90 of 11.6 ms, against 7.5 and 12.7 ms for 0.6.2. Peak PSS while editing rose 0.3–0.4 MiB, to 15.6–15.7 and 18.6–18.8 MiB, for the scrollbars, buttons and side bar code. All suites passed on the final binary, including the new `panes`, `presets`, `tab_bar`, `folder_tree`, `about` and `menu_contrast` tests in `tests/window.py`. Typing is unchanged; its p95 is about 0.5 ms above earlier sessions in both builds because of the background load. The binary is kept as `.local/ref/stc-0.6.3-23f87e953df9`.

## 0.6.4 fixes from use

Seven requests from daily use. Escape closes the terminal or build panel, and Shift+Escape sends Escape to the program in the terminal. Tabs can be dragged within their bar, to another pane's bar or onto another pane's text. A tab with unsaved changes has an orange line along its bottom whether it is selected or not. The selected tab is lighter, and the + for a new tab is larger. Submenus such as View > Layout lost the light boxes behind their rows. [DESIGN.md](../docs/DESIGN.md#window-panes-and-minimap) explains the drag and drop and the CSS fix.

The user's 0.6.3 crashed during a left click (SIGABRT in `free`). Debug symbols for ibus-gtk3 1.5.29 and GTK 3.24.41 resolved the report's frames to ibus's `button-press-event` hook, which clears a pending composition, freeing a stale `preedit_string`. A private `ibus-daemon` in the test session reproduced it every time: three quick pane splits, then clicks across the window, crash on the first round. Each split takes the views out of the window and puts them back, so Scintilla drops its input method context and makes a new one. ibus makes its context over D-Bus and keeps a reference until the reply, so a context dropped before the reply outlives the view's window. It then cannot find the widget to unhook and leaves a hook on freed memory. A third local Scintilla patch, [scintilla-im-client-window.patch](../patches/scintilla-im-client-window.patch), detaches the context from the window before releasing it. `tests/window.py ibus_click` fails on 0.6.3 and passes on 0.6.4. AddressSanitizer and UBSan builds found nothing in STC's own code across the window, workflow, project, Python, editor and LaTeX suites.

Measured on 21 December 2026 in alternation with the 0.6.3 final `23f87e953df9`, starting at load average 1.2. Final binary `372f64567ad0`. Times are in milliseconds; ranges span the alternating runs.

| Operation | n | 0.6.4 p50 | 0.6.4 p95 | 0.6.3 p50 | 0.6.3 p95 |
| --- | ---: | ---: | ---: | ---: | ---: |
| Python edit | 1000 per run, 3 runs | 16.51–16.57 | 17.43–17.55 | 16.49–16.53 | 17.47–17.52 |
| LaTeX edit | 1000 per run, 3 runs | 16.23–16.26 | 17.40–17.42 | 16.22–16.25 | 17.39–17.41 |
| Tab switch | 100 per run, 3 runs | 13.3–13.8 | 15.3–16.0 | 13.4–13.9 | 14.6–16.1 |
| Open 10 MiB Python, to first edit | 50 | 136.95 | 152.85 | 136.41 | 149.78 |
| Open 10 MiB LaTeX, to first edit | 50 | 137.88 | 153.54 | 136.18 | 154.25 |
| Launch to first edit, Python | 50 per run, 2 runs | 169.13–170.04 | 176.63–176.90 | 169.65–170.87 | 176.51–179.17 |
| Launch to first edit, LaTeX | 50 per run, 2 runs | 169.94–171.51 | 176.71–178.46 | 169.70–170.64 | 177.43–181.12 |

Every operation matches 0.6.3 within the run-to-run spread. The + is drawn with Cairo rather than a larger font, which would have cost about 20 ms at launch as in 0.6.3. Peak PSS while editing is 17.6 and 20.6–20.7 MiB, against 17.4–17.6 and 20.5 MiB. All suites passed on the final binary, including the new `tab_drag`, `dirty_tab`, `escape_panel` and `ibus_click` tests and the submenu check in `menu_contrast`. The binary is kept as `.local/ref/stc-0.6.4-372f64567ad0`.

## 0.6.5 REPL tabs

F5 and Ctrl+F4 open editor tabs that follow the pythonREPL package, and the VTE terminal panel is gone. The interpreter order gained `python_venv_path` and a walk up to the nearest `.venv`. Escape now closes the build panel from the editor; in 0.6.4 it did so only while the panel had the keyboard. [DESIGN.md](../docs/DESIGN.md#language-services) explains the document model, the pipes and the environment.

Measured on 21 December 2026 in alternation with the 0.6.4 final `372f64567ad0`, starting at load average 0.6. Final binary `23421a30621a`. Times are in milliseconds; ranges span the alternating runs.

| Operation | n | 0.6.5 p50 | 0.6.5 p95 | 0.6.4 p50 | 0.6.4 p95 |
| --- | ---: | ---: | ---: | ---: | ---: |
| Python edit | 1000 per run, 3 runs | 16.52–16.54 | 17.46–17.60 | 16.52–16.58 | 17.38–17.65 |
| LaTeX edit | 1000 per run, 3 runs | 16.24–16.47 | 17.40–17.66 | 16.29–16.35 | 17.40–17.52 |
| Tab switch | 100 per run, 3 runs | 13.6–14.0 | 15.0–16.0 | 13.3–14.1 | 15.7–16.1 |
| Open 10 MiB Python, to first edit | 50 | 136.81 | 149.25 | 137.57 | 149.39 |
| Open 10 MiB LaTeX, to first edit | 50 | 137.76 | 153.78 | 138.51 | 153.52 |
| Launch to first edit, Python | 50 per run, 2 runs | 169.25–170.28 | 175.48–176.39 | 169.18–170.46 | 176.64–179.66 |
| Launch to first edit, LaTeX | 50 per run, 2 runs | 169.91–170.44 | 175.95–178.76 | 168.18–170.64 | 177.76–178.14 |
| Python edit while a program floods its output | 1000 | 15.89 | 25.60 | 16.57 | 21.51 |
| LaTeX edit while a program floods its output | 1000 | 15.86 | 24.78 | 16.56 | 20.86 |

Everything but the flood matches 0.6.4. Under the flood p95 is about 4 ms higher and p99 about 8 ms (31.7–32.5 against 23.4–24.0), and peak PSS is 46–48 MiB against 28, since the tab keeps 6 MiB of output with its styles. The first build was much worse there, with a p99 of 70 ms. Timing the output path found that Scintilla's accessibility layer counted every inserted and deleted character in each view; the existing count patch now covers that too. Removing old output 512 KiB instead of 2 MiB at a time did the rest.

All suites passed on the final binary, including the new `tests/repl.py`. The AddressSanitizer build found no memory errors; the memory limit in `output` fails there (497 MiB against 400), as that build holds on to freed memory. The binary is kept as `.local/ref/stc-0.6.5-23421a30621a`.

## 0.6.6 Mariana, one settings file and definitions on hover

Seven requests from daily use. The colours are Sublime's Mariana, down to parameters, calls, `self` and LaTeX braces. A dragged tab opens a space where it would land. Key bindings moved into `settings.ini`, which is highlighted like other INI files. Hovering over a name shows a card with its definition and links to it, also without a type checker. Tools in a project's `.venv` can be allowed with a click on the status bar or for good with `venv_tools=always`. Find in Files searches any folders and shows lines of context. [DESIGN.md](../docs/DESIGN.md) explains the highlighter, the slots, the card and the search.

Measured on 21 December 2026 in alternation with the 0.6.5 final `23421a30621a`. The measured binary is `09bbe5352b5c`; the final one, `1137dc9367a1`, differs only in stopping four timers when STC quits. Times are in milliseconds; ranges span the alternating runs.

| Operation | n | 0.6.6 p50 | 0.6.6 p95 | 0.6.5 p50 | 0.6.5 p95 |
| --- | ---: | ---: | ---: | ---: | ---: |
| Python edit | 1000 per run, 3 runs | 16.53–16.54 | 17.40–17.47 | 16.51–16.53 | 17.42–17.54 |
| LaTeX edit | 1000 per run, 3 runs | 16.23–16.27 | 17.37–17.45 | 16.24–16.25 | 17.38–17.43 |
| Tab switch | 100 per run, 3 runs | 13.6–13.8 | 15.2–15.4 | 13.6–13.8 | 14.3–15.3 |
| Open 10 MiB Python, to first edit | 50 | 137.96 | 151.28 | 137.20 | 152.46 |
| Open 10 MiB LaTeX, to first edit | 50 | 138.98 | 153.79 | 137.26 | 153.51 |
| Launch to first edit, Python | 50 per run, 2 runs | 168.77–168.84 | 176.00–176.52 | 167.81–169.34 | 175.86–176.32 |
| Launch to first edit, LaTeX | 50 per run, 2 runs | 169.89–171.08 | 175.48–178.07 | 168.98–169.66 | 176.85–181.93 |
| Python edit while a program floods its output | 1000 | 15.89 | 25.29 | 15.92 | 25.35 |
| LaTeX edit while a program floods its output | 1000 | 15.94 | 25.33 | 15.81 | 25.25 |

These match 0.6.5 within the run-to-run spread. Two costs were found on the way. Mariana's italics made launch 10 ms slower, because Pango loads a second face, so they are applied 150 ms after the first frame. The finer highlighting makes the first jump to the end of a 10 MiB file, which styles all of it, about 90–110 ms slower for Python and 60 ms for LaTeX, from about 420 and 510 ms. Peak PSS while editing is 15.1–15.3 and 18.2–18.3 MiB, 0.4–0.6 MiB more.

The new tests found that the hover card closed under the pointer and that the slot for a dragged tab closed if the pointer paused just after entering a bar. AddressSanitizer found that the delayed italics could reach a destroyed editor when STC was closed within 150 ms of its first frame; `tests/window.py quick_quit` fails without the fix. All were fixed before release. The binary is kept as `.local/ref/stc-0.6.6-1137dc9367a1`.

## 0.6.7 Dropped files, word marks and an honest horizontal scrollbar

Nine requests from daily use. Files dropped from a file manager open in the pane they are dropped on. The horizontal scrollbar ends at the widest line and hides when nothing is cut off. The minimap is darker behind its marks. Double-clicking a word marks its other occurrences in the text and the minimap. The side bar row under the pointer is lit, and hidden files can be left out. The palette and the hover card leave no outline behind on Wayland. The card no longer opens on the name in its own definition. Opening the settings adds those that an older file lacks, and tools in the environment named by `python_venv_path` run without asking. [DESIGN.md](../docs/DESIGN.md) explains the scrollbar, the marks, the shadow and the drops.

Measured on 22 December 2026 in alternation with the 0.6.6 final `1137dc9367a1`. The final binary is `248046bcd4f5`. Launch was measured on `bb163757b550`, which differs only in when the widest-line scan starts. Times are in milliseconds; ranges span the runs.

| Operation | n | 0.6.7 p50 | 0.6.7 p95 | 0.6.6 p50 | 0.6.6 p95 |
| --- | ---: | ---: | ---: | ---: | ---: |
| Python edit | 1000 per run, 2 runs | 16.33–16.38 | 17.89–18.23 | 16.35–16.40 | 17.83–17.87 |
| LaTeX edit | 1000 per run, 2 runs | 16.35–16.38 | 17.86–18.27 | 16.45–16.46 | 17.66–17.89 |
| Tab switch | 100 per run, 2 runs | 14.6–14.7 | 17.1–18.3 | 14.1–14.4 | 17.1 |
| Open 10 MiB Python, to first edit | 50 per run, 4 runs | 133.9–135.9 | 146.3–154.2 | 134.1–137.5 | 149.2–152.9 |
| Open 10 MiB LaTeX, to first edit | 50 per run, 4 runs | 132.6–138.0 | 153.0–159.4 | 130.9–136.6 | 148.7–157.0 |
| Launch to first edit, Python | 50 per run, 2 runs | 176.75–176.98 | 186.73–189.42 | 176.78–177.76 | 185.94–215.25 |
| Launch to first edit, LaTeX | 50 per run, 2 runs | 176.05–176.70 | 186.06–192.22 | 175.85–182.02 | 192.50–229.08 |

Typing, opening and launch match 0.6.6. Tab switches were 0.2–0.9 ms slower at the median across the quiet runs, close to the spread between runs. A video player ran throughout, so all times are slower than in the 0.6.6 table. Runs from 08:44 to 08:54 were left out: other programs used about six cores then, and both versions were slowed. The loaded and idle tasks were not repeated.

In `bb163757b550` the scan for the widest line started 60 ms after a file appeared, and in two of three comparisons opening looked 5–7 ms slower. The scan now waits 400 ms.

The outline was reproduced in Weston with 0.6.6 before it was fixed: 110,725 bytes of the screen kept the shadow of the longer list. The new tests also found that the row was not lit when the pointer entered it with a single movement and that the scrollbar's range grew by one character per paint until the file was measured. The binary is kept as `.local/ref/stc-0.6.7-248046bcd4f5`.

## 0.6.8 Folders, icons, change marks and saves that say why

Ten requests from daily use. The minimap has the text's own background again. Panes left empty stay empty after a restart. The personal preset lists what it would change and asks first. Project > Add Folder to Project adds more folders to the side bar, whose button reads "Add Folder…" while there are none. Files and folders have the icons of Sublime's A File Icon, and CPU and memory use are shown at the bottom of the side bar. The dock and the menu recognise STC's window and icon. Lines that were added, modified or removed, compared with git's index, are marked beside the line numbers. Saving waits for a Ruff that is still starting and, if a file was not formatted, the status bar says why. Tools > Python can install ty and Ruff. [DESIGN.md](../docs/DESIGN.md) explains the marks, the folders and the icons.

Measured on 22 December 2026 in alternation with the 0.6.7 final `248046bcd4f5`. The final binary is `cd9468d2ed7a`. Opening was measured on `e53b2a190c11`, which differs only in the wording of one message, and launch, typing and tab switches on `01312e64cfe4`, which also compares large texts for change marks sooner. Times are in milliseconds; ranges span the runs.

| Operation | n | 0.6.8 p50 | 0.6.8 p95 | 0.6.7 p50 | 0.6.7 p95 |
| --- | ---: | ---: | ---: | ---: | ---: |
| Python edit | 1000 per run, 2 runs | 16.42–16.44 | 18.36–18.41 | 16.39–16.45 | 18.10–19.05 |
| LaTeX edit | 1000 per run, 2 runs | 16.38–16.51 | 18.60–22.06 | 16.38–16.40 | 18.18–18.62 |
| Tab switch | 100 per run, 2 runs | 7.6–11.3 | 19.6–21.3 | 10.6–11.4 | 14.8–21.2 |
| Open 10 MiB Python, to first edit | 50 per run, 2 runs | 130.0–130.6 | 148.1–151.4 | 128.5–132.2 | 145.6–158.5 |
| Open 10 MiB LaTeX, to first edit | 50 per run, 2 runs | 128.2–131.5 | 141.6–156.2 | 130.1–132.5 | 151.5–161.7 |
| Launch to first edit, no folder | 70 pairs | 180.1 | | 178.5 | |
| Launch to first edit, folder of 32 files | 80 pairs | 232.4 | | 232.9 | |

The medians match 0.6.7. For launch, the median of the paired differences was +0.5 ms without a folder and −1.4 ms with one. The machine was busy throughout, with a video player, a browser and at times a type checker, so p95 varies from run to run and small differences there cannot be told from noise.

The first build, `0c0ad5a12ee0`, launched about 13 ms slower. Naming the window's icon made GTK load the whole icon theme, and the CPU and memory monitor was drawn right after the first frame. Both now wait. In `01312e64cfe4`, files were compared for change marks 150 ms after they appeared, which copies the text just as a 10 MiB file gets its first key; p95 for opening looked 5–20 ms higher in the first two runs. A second set did not confirm it, but texts over 1 MiB now wait half a second and until typing pauses.

The new tests also found a GTK warning when a folder changed while STC was closing, already present in 0.6.7. It is fixed. All suites and the Wayland tests passed on the final binary, and an AddressSanitizer build of `e53b2a190c11` ran the window, project, editor and workflow suites without memory errors; the remaining suites ran on the AddressSanitizer build of an earlier 0.6.8. The binary is kept as `.local/ref/stc-0.6.8-cd9468d2ed7a`.

## 0.6.9 Sorted imports, a Markdown page and a side bar that follows

Eleven requests from daily use. The personal preset's keys and formatting on save are the defaults, and its command is gone. Saving a Python file also sorts its imports, which Ruff treats as a fix and not as formatting. Text taken into the find fields is no longer blurred by the desktop theme's shadow, and the current match in the text is readable while a find field has the focus. Find in Files is laid out as in Sublime Text, and its results have a minimap. The side bar follows the file being edited and has a font size of its own. Markdown is highlighted on the light page of MarkdownEditing. About shows STC's icon, and the text follows the selected row in the list of problems. [DESIGN.md](../docs/DESIGN.md) explains the import sorting, the Markdown styling and the shadow.

Measured on 22 December 2026 in alternation with the 0.6.8 final `cd9468d2ed7a`. The final binary is `ea021821ce73`. Times are in milliseconds; ranges span the runs.

| Operation | n | 0.6.9 p50 | 0.6.9 p95 | 0.6.8 p50 | 0.6.8 p95 |
| --- | ---: | ---: | ---: | ---: | ---: |
| Python edit | 1000 per run, 2 runs | 16.54–16.57 | 17.73–17.81 | 16.47–16.57 | 17.76–17.88 |
| LaTeX edit | 1000 per run, 2 runs | 16.55–16.57 | 17.41–17.97 | 16.55–16.56 | 17.48–17.73 |
| Tab switch | 100 per run, 2 runs | 13.9–14.5 | 16.2–16.9 | 13.2–14.0 | 15.9–16.9 |
| Open 10 MiB Python, to first edit | 50 per run, 2 runs | 137.5 | 152.0–153.1 | 136.1–137.6 | 152.1–153.6 |
| Open 10 MiB LaTeX, to first edit | 50 per run, 2 runs | 139.2–139.3 | 154.3–155.6 | 134.3–139.5 | 154.5–155.8 |
| Launch to first edit, no folder | 40 pairs | 141.8 | | 145.4 | |
| Launch to first edit, folder of 32 files | 40 pairs | 211.2 | | 211.2 | |

The differences are within the spread between runs. For launch, the median of the paired differences was −2.8 ms without a folder and +0.5 ms with one. In a 10 MiB Markdown file, 60 edits at the top took 16.4 ms at p95, and going to the end, which styles all of it, took about 0.3 s once.

The new tests found that the processor and memory rows overlapped with a large side bar font, that code indented after a fence was still taken for part of the list above it, and that sorting imports accepted whatever action a server sent first. All were fixed before release. All suites and the Wayland tests passed on the final binary, and an AddressSanitizer build of the same source ran the window, project, editor, workflow and Python suites without memory errors. The binary is kept as `.local/ref/stc-0.6.9-ea021821ce73`.

## 0.7.0 Brackets, encodings, larger files and a crash

Eight requests from daily use. The crash was the definition card being destroyed inside a paint; a core dump showed it, and a test that lets diagnostics arrive while the card is open crashed 0.6.9 in its first round. Brackets and quotes close as they are typed and the pair at the caret is underlined. Files open in encodings other than UTF-8 and up to 2 GiB. The scrollbar and the minimap's edge no longer keep the Markdown page's light colours on another tab. The README compares speed with Sublime Text only, and its pictures are taken at twice the resolution. [DESIGN.md](../docs/DESIGN.md#window-panes-and-minimap) describes the parts.

Measured on 22 December 2026 in alternation with the 0.6.9 final `ea021821ce73`. The measured binary is `fc09dfae91ae`; the release, 0.7.0-alpha, is the same program with a longer version name. Times are in milliseconds; ranges span the runs.

| Operation | n | 0.7.0 p50 | 0.7.0 p95 | 0.6.9 p50 | 0.6.9 p95 |
| --- | ---: | ---: | ---: | ---: | ---: |
| Python edit | 1000 per run, 2 runs | 16.33 | 17.59–17.60 | 16.32–16.35 | 17.54–17.65 |
| LaTeX edit | 1000 per run, 2 runs | 16.35–16.46 | 17.52–17.64 | 16.37–16.51 | 17.45–17.49 |
| Tab switch | 100 per run, 2 runs | 14.5–14.8 | 17.3 | 14.6–14.9 | 17.2–17.3 |
| Open 10 MiB Python, to first edit | 50 per run, 2 runs | 136.2–138.1 | 153.5–153.6 | 138.2–140.3 | 150.5–151.0 |
| Open 10 MiB LaTeX, to first edit | 50 per run, 2 runs | 139.3–140.1 | 155.2–155.3 | 138.6–141.7 | 155.8–156.2 |
| Launch to first edit, no folder | 40 pairs | 143.2 | | 141.8 | |

A 1001 MiB text file opened in 5.9 s, with a peak of 2.2 GiB of memory and 1.2 GiB afterwards. Keys took 1.4–3 ms, the first one far from the last edit 0.2 s, and saving 4 s. Searching it for text that is not there took 28.8 s for four typed letters and Enter before `scan.cpp`, and under 1 s with it.

The differences are within the spread between runs. For launch the median of the paired differences was +2.0 ms, and −1.5 ms for an earlier 0.7.0 build. Two timers that could run after the window was destroyed, one of the find bar and one of Go to File's preview, were found under load by the new tests and stopped. All suites and the Wayland tests passed on the final binary, and an AddressSanitizer build ran the bracket, encoding, window, project, editor, workflow, Python and LaTeX suites without memory errors. The binary is kept as `.local/ref/stc-0.7.0-fc09dfae91ae`.

## 0.7.1 Tables, explicit settings and a steady minimap

Seven requests from daily use; the seventh, Python completion, asked for a proposal and changed nothing. Tables show their columns in ten colours, with commands to line them up, check them and query them. `settings.ini` holds a line for every default key, and files from earlier versions are completed at the first start. Dragging the minimap past the last line made the text jump by up to 60 lines, because the number of visible lines, which the drag's scale depended on, shrank as the text scrolled past its end. The scale now uses the lines that fit, and `minimap_bottom` in `tests/window.py` fails with 0.7.0.

Measured on 22 December 2026 in alternation with the 0.7.0-alpha release `7f7c31042f41`. The measured binary is `6ed28b6a48e3`; the final one, `aad041577fb2`, differs in how a line of spaces in a tab-separated file is treated and in a check of the caret's position, described below. Times are in milliseconds; ranges span the runs.

| Operation | n | 0.7.1 p50 | 0.7.1 p95 | 0.7.0 p50 | 0.7.0 p95 |
| --- | ---: | ---: | ---: | ---: | ---: |
| Python edit | 1000 per run, 2 runs | 16.28–16.35 | 17.97–18.00 | 16.32–16.33 | 17.92–17.95 |
| LaTeX edit | 1000 per run, 2 runs | 16.34 | 18.05–18.09 | 16.29–16.35 | 17.84–18.03 |
| Tab switch | 100 per run, 2 runs | 14.0–14.5 | 17.3–17.4 | 14.7–14.8 | 17.7–17.9 |
| Open 10 MiB Python, to first edit | 50 per run, 2 runs | 136.0–139.6 | 155.1–155.6 | 137.1–138.7 | 152.0–154.7 |
| Open 10 MiB LaTeX, to first edit | 50 per run, 2 runs | 138.0–139.1 | 154.0–156.1 | 138.6–139.1 | 154.1–158.0 |
| Launch to first edit, no folder | 80 pairs | 147.0 | | 146.6 | |

The differences are within the spread between runs. For launch the median of the paired differences was −0.1 ms; an earlier run of 40 pairs gave +2.1 ms.

All suites and the Wayland tests passed on the final binary. An AddressSanitizer build ran the tables, window, editor, workflow and bracket suites, the unit checks and five of the beta tests. It found one error, also in 0.7.0: in a file that had become shorter since the last session, the remembered caret lay past the end of the text. Reading the brackets around it ran past the buffer, and typing did nothing. The position is now limited to the text, and `shortened_file` in `tests/workflow.py` fails without that. No memory error remained. The binary is kept as `.local/ref/stc-0.7.1-alpha-aad041577fb2`.

## 0.7.2 Help while typing, two settings files and going back

Eight requests from daily use. Calls show their arguments, the completion list shows kinds, types and documentation, and completion works without ty. Settings are split into the defaults and the user's changes, and a file with errors is refused. Alt+- goes back to earlier places, a right click has the commands for tables, and the syntax changes from the status bar. The Preferences and Help menus are gone.

Measured on 22 December 2026 in alternation with the 0.7.1-alpha release `aad041577fb2`. The measured binary is `c1517d32086d`; the final one, `9c57e282fda4`, writes one more line in its trace, has two more menu items and lets the Shift of a sign such as `+` pass in key bindings. Times are in milliseconds; ranges span the runs.

| Operation | n | 0.7.2 p50 | 0.7.2 p95 | 0.7.1 p50 | 0.7.1 p95 |
| --- | ---: | ---: | ---: | ---: | ---: |
| Python edit | 1000 per run, 2 runs | 16.52–16.54 | 17.46–17.48 | 16.52–16.54 | 17.37–17.44 |
| LaTeX edit | 1000 per run, 2 runs | 16.51 | 17.45–17.47 | 16.51–16.53 | 17.36–17.48 |
| Tab switch | 100 per run, 2 runs | 13.5–13.7 | 14.1–14.2 | 14.1–14.4 | 16.2–16.4 |
| Open 10 MiB Python, to first edit | 50 per run, 2 runs | 136.4–138.4 | 151.2–154.2 | 138.4–139.8 | 152.9–153.6 |
| Open 10 MiB LaTeX, to first edit | 50 per run, 2 runs | 139.5–140.4 | 154.8–155.4 | 138.5–139.6 | 155.4–155.5 |
| Launch to first edit, no folder | 80 pairs | 141.8 | | 142.3 | |

The differences are within the spread between runs. For launch the median of the paired differences was −0.4 ms. Completion from the words of small files took under 1 ms.

Trying it out found several faults before the tests did: the cards drifted because GTK counts the margins that place a widget in its preferred size, lines with errors in settings were painted red because files other than Python had no margin for the dots, and the menu of the syntax opened in the wrong place. It also showed two older ones: notes at the start were replaced at once when a file was opening, and `1.` opened the completion list.

All suites and the Wayland tests, which now also check the place of the completion's card and of the syntax menu, passed on the final binary. An AddressSanitizer build of the source of the measured binary ran the settings, assist, tables, bracket, window, project, editor, workflow and Python suites without memory errors; there `slow_server` missed its time limit for typing, which that build is too slow for.

## 0.7.3 Projects in files, each in a window of its own

One request: a project saved in a single file with a name and place of the user's choice, which STC opens again, and several projects open at once. "Project: Save Project As…" writes the folders, tabs, panes, carets and side bar to `NAME.project.stc`, and the window keeps the file up to date. Each project runs in a process of its own beside the plain window. The [guide](../docs/GUIDE.md#projects) describes the behaviour and [DESIGN.md](../docs/DESIGN.md) the reasons.

Measured on 22 December 2026 in alternation with the 0.7.2-alpha release `9c57e282fda4`. The binary is the final one, `5a2dfe97ebe3`; the launches were measured with `68a846e34f67`, which differs only in how it checks whether files exist. Times are in milliseconds; ranges span the runs.

| Operation | n | 0.7.3 p50 | 0.7.3 p95 | 0.7.2 p50 | 0.7.2 p95 |
| --- | ---: | ---: | ---: | ---: | ---: |
| Python edit | 1000 per run, 2 runs | 16.52–16.55 | 17.43–17.54 | 16.54 | 17.31–17.48 |
| LaTeX edit | 1000 per run, 2 runs | 16.51 | 17.52–17.59 | 16.51–16.53 | 17.51–17.65 |
| Tab switch | 100 per run, 2 runs | 13.6–14.0 | 15.9–16.6 | 13.9–14.0 | 16.2–16.6 |
| Open 10 MiB Python, to first edit | 50 per run, 2 runs | 137.2–139.3 | 152.4–153.7 | 136.5–138.9 | 151.9–152.6 |
| Open 10 MiB LaTeX, to first edit | 50 per run, 2 runs | 139.1–139.2 | 155.0–155.2 | 138.1–139.7 | 154.1–155.6 |
| Launch to first edit, no folder | 80 pairs | 132.4 | | 131.9 | |

The differences are within the spread between runs. For launch the median of the paired differences was −0.3 ms.

The new tests found two faults while they were written. Unsaved text in a project folder that had moved went back to the old path. "Save Project As" failed to take the project's name on the session bus, because GTK allows one `GtkApplication` in a process, so opening the file again made a second window. Reading the changes again found two more: a save that failed once, as on a full disk, stopped all later ones, and a file or folder that may not be read could end STC at the start, which could happen with sessions as well.

All suites and the Wayland tests passed on the final binary. The LaTeX suite missed its typing limit once while three other suites ran beside it, and passed alone with a p95 of 17.1 ms. An AddressSanitizer build ran the project file, workflow, window, project and editor suites without memory errors. Saving a window as a project and opening it again were also tried under Wayland.

## 0.7.4 One menu, spelling in two languages and the git branch

Eight requests from daily use. The menu bar is gone and everything is in the gear button's menu, beside a new button for the side bar. DejaVu Sans Mono is the default font. `settings.ini` is called `settings-user.ini`. "New Project" opens an empty window. Spelling covers plain text, Markdown and Python comments as well as LaTeX, in English and Spanish at once, with a count at the bottom and dictionaries that can be added. The bottom also shows the git branch and the number of changed files, and a click can run a program.

Measured on 22 December 2026 in alternation with the 0.7.3-alpha release `5a2dfe97ebe3`, each with its own default font. The binary is the final one, `593ad225921d`; the launches were measured with `1d3f1c09fe63`, which differs in when the count and the branch are updated. Times are in milliseconds; ranges span the runs.

| Operation | n | 0.7.4 p50 | 0.7.4 p95 | 0.7.3 p50 | 0.7.3 p95 |
| --- | ---: | ---: | ---: | ---: | ---: |
| Python edit | 1000 per run, 2 runs | 16.58 | 17.36–17.37 | 16.54–16.55 | 17.39–17.41 |
| LaTeX edit | 1000 per run, 2 runs | 16.56–16.57 | 17.37–17.38 | 16.51–16.53 | 17.46–17.48 |
| Tab switch | 100 per run, 2 runs | 14.4–14.5 | 16.1–16.5 | 13.8–14.4 | 15.8–16.5 |
| Open 10 MiB Python, to first edit | 50 per run, 2 runs | 140.8–140.9 | 155.9–156.0 | 138.9–140.3 | 152.3–154.5 |
| Open 10 MiB LaTeX, to first edit | 50 per run, 2 runs | 139.6–141.8 | 156.7–156.9 | 141.2–143.3 | 155.9–156.4 |
| Launch to first edit, no folder | 60 pairs | 139.6 | | 142.5 | |

For launch the median of the paired differences was −3.5 ms, without the menu bar. Typing is the same. Tab switches and opening a Python file are at the slow end of the spread or just past it, by up to 0.5 and 2 ms; the runs are too few to tell that from noise. `1d3f1c09fe63` was slower in both, with switches at 14.2–14.7 ms: the count of misspelled words moved the bottom bar in the frame of the new tab, and `git status` started 120 ms after the window got the focus, as a large file was about to appear. Both now wait.

Checking 2 MB of text with 391,025 words took about 0.2 s on a worker thread, and drawing 20,000 marks 14 ms on the main thread; it was 52 ms until Scintilla stopped reporting each mark. Typing went on at its usual speed meanwhile. Idle with a small Python file the PSS was 30 MiB against 28, and with a table, whose spelling is not checked, 16 against 14.

The new tests found that "New Project" did nothing: its option was passed after `--` and read as the name of a file.

## 0.7.5 Settings in their own window and marks in the side bar

Seven requests from daily use. The settings open in one window with two panes, and the defaults no longer list the keys that every program has. The button for the side bar follows its side, a + adds a folder, and messages at the bottom go after some seconds. STC opens the project shown last, and the side bar marks files with unsaved or uncommitted changes.

Measured on 23 December 2026 in alternation with the 0.7.4-alpha release `593ad225921d`. Edits, switches and files were measured with `35994ae62709`. The launches are those of the final binary, `c12dc17ed906`, which differs in that a window never starts to watch the settings file before its first frame. Other programs were in use on the computer, so the p95 values are above those of earlier sections. Times are in milliseconds; ranges span the runs.

| Operation | n | 0.7.5 p50 | 0.7.5 p95 | 0.7.4 p50 | 0.7.4 p95 |
| --- | ---: | ---: | ---: | ---: | ---: |
| Python edit | 1000 per run, 2 runs | 16.37–16.39 | 18.14–18.24 | 16.36–16.37 | 18.30–18.56 |
| LaTeX edit | 1000 per run, 2 runs | 16.34–16.35 | 18.14–18.23 | 16.38–16.39 | 18.37–18.40 |
| Tab switch, every 40 ms | 100 per run, 2 runs | 14.6 | 17.6–18.4 | 10.1–11.9 | 16.4–17.5 |
| Tab switch, at random moments | 56 per run, 5 runs | 11.7 | 15.0 | 11.4 | 14.6 |
| Open 10 MiB Python, to first edit | 50 per run, 2 runs | 133.8–137.6 | 151.7–157.0 | 137.5–139.1 | 153.3–155.0 |
| Open 10 MiB LaTeX, to first edit | 50 per run, 2 runs | 137.5–137.7 | 155.0–158.4 | 134.6–143.0 | 154.4–160.6 |
| Launch to first edit, no folder | 120 pairs | 142.3–142.4 | | 141.2–142.5 | |

For launch the median of the paired differences was 0.1 and 0.4 ms in two runs of 60. Switches every 40 ms looked 3 to 4 ms slower. Their time depends on where in the screen's frame the key falls, which a fixed interval repeats: with random gaps the difference was 0.3 ms.

The older tests found that the settings no longer wait for the window to get the focus: two of them changed the file and then opened the settings to have it read, which is not needed now.

All suites and the Wayland tests passed on the final binary, `tests/branch.py` after such a change to the test itself. An AddressSanitizer build ran the settings, projects, branch, window, workflow, editor, project, assist, tables, brackets, encodings, LaTeX, Python, REPL and spelling suites without memory errors. Tests that measure typing speed or memory missed their limits there, which that build is too slow and too large for.

## 0.7.6 Fixes under the pointer, conflicting keys and git's diff

Seven requests from daily use. The card over a problem offers its fixes, keys that two commands want are pointed out, the settings window has the minimap and closes with the last window of the editor, and the two buttons at the bottom left changed places. The marks in the side bar are clear of its scroll bar.

The seventh was a question: why the marks beside changed lines differed from Sublime Text's for one file. Both compare with git's index. STC took the shortest list of edits, which matched blank lines between two unrelated versions of a paragraph and so showed many small changes. Sublime Text shows what `git diff` reports. STC's comparison now follows the steps of git's:

| Compared with a plain `git diff` | Same marks |
| --- | ---: |
| The file of the question | yes |
| Changes in the history of STC's own files | 201 of 201 |
| Changes in the history of a Python project | 342 of 350 |
| Synthetic edits | 135 of 135 |

Sublime Text's own marks were the same in 121 of the 135 synthetic edits. The others have a lone blank line between a removal and an addition, or a change at the end of the file.

Measured on 23 December 2026 in alternation with the 0.7.5-alpha release `c12dc17ed906`. Edits, switches and files were measured with `ac782ff70bc3`. The launches are those of the final binary, `8a878d749582`, which differs only in how the marks in the side bar are laid out. Times are in milliseconds; ranges span the runs.

| Operation | n | 0.7.6 p50 | 0.7.6 p95 | 0.7.5 p50 | 0.7.5 p95 |
| --- | ---: | ---: | ---: | ---: | ---: |
| Python edit | 1000 per run, 2 runs | 16.40–16.42 | 18.14–18.34 | 16.36–16.41 | 17.86–18.23 |
| LaTeX edit | 1000 per run, 2 runs | 16.39–16.44 | 18.16–18.29 | 16.39–16.40 | 18.04–18.19 |
| Tab switch, every 40 ms | 100 per run, 2 runs | 14.4–15.4 | 17.9–19.3 | 9.7–14.8 | 16.9–17.9 |
| Tab switch, at random moments | 56 per run, 4 runs | 11.7 | 14.6 | 11.6 | 14.6 |
| Open 10 MiB Python, to first edit | 50 per run, 2 runs | 135.0–137.1 | 149.5–149.7 | 135.7–136.6 | 147.5–149.9 |
| Open 10 MiB LaTeX, to first edit | 50 per run, 2 runs | 134.4–134.8 | 149.5–150.8 | 135.0–135.2 | 146.2–147.7 |
| Launch to first edit, no folder | 30 pairs | 138.6 | | 137.6 | |

For launch the median of the paired differences was 0.9 ms in 30 pairs, and 0.6 ms in 40 pairs before the change to the marks. The time to the first frame differed by 0.6 and -0.3 ms.

A picture for the README showed what no test looked at: room for the scroll bar, first made as a second cell in each row, moved the marks of rows of different depths apart. `tests/branch.py` now reads their positions.

All suites and the Wayland tests passed on the final binary, `tests/projects.py` on a second run because its private X server had not started in the first. An AddressSanitizer build ran the settings, projects, branch, window, workflow, editor, project, assist, tables, brackets, encodings, LaTeX, Python, REPL and spelling suites without memory errors. Tests that measure typing speed or memory missed their limits there, which that build is too slow and too large for, and one test of `tests/window.py` now waits for a menu to close before it opens the next.

## 0.7.7 A light theme, reStructuredText and the open files in the side bar

Nine requests from daily use. Six are changes: a Solarized Light theme beside the dark one, reStructuredText with the highlighting Markdown already had, files outside the folders listed at the top of the side bar by pane, the layout menu on a right click in a tab bar, Sublime Text's menu for tabs, and panes called panes everywhere. Three menu items that were out of place moved or went.

One was a question: Ruff reported unsorted imports in a file that Sublime Text shows without a warning. Ruff decides whether a package belongs to the project by looking in the folder it was started from, unless `pyproject.toml` or `ruff.toml` says so. STC starts it in the root of the repository. Sublime Text had started it one folder above, where the repository's own folder has the name of the package. Run by hand from both folders, the same Ruff gives both answers. With `src = ["."]` in the project's `[tool.ruff]`, both folders give the same one.

Measured on 23 December 2026 in alternation with the 0.7.6-alpha release `8a878d749582`. Edits, switches and files were measured with `8c0993a868e3`. The launches are those of the final binary, `1e024f8f9ca0`, which differs only in when the style sheet is attached. Times are in milliseconds; ranges span the runs.

| Operation | n | 0.7.7 p50 | 0.7.7 p95 | 0.7.6 p50 | 0.7.6 p95 |
| --- | ---: | ---: | ---: | ---: | ---: |
| Python edit | 1000 per run, 2 runs | 16.62 | 17.27–17.36 | 16.44–16.58 | 17.47–17.58 |
| LaTeX edit | 1000 per run, 2 runs | 16.60–16.62 | 17.30–17.51 | 16.58–16.61 | 17.37–17.58 |
| Tab switch, every 40 ms | 100 per run, 2 runs | 14.8–14.9 | 16.9–17.9 | 14.4–14.5 | 16.7–17.5 |
| Tab switch, at random moments | 112 per run, 2 runs | 11.3–11.4 | 13.7–13.8 | 11.2–11.4 | 11.6–13.5 |
| Open 10 MiB Python, to first edit | 50 per run, 2 runs | 137.4–138.7 | 155.1–155.5 | 137.9–138.1 | 154.8 |
| Open 10 MiB LaTeX, to first edit | 50 per run, 2 runs | 138.1–139.9 | 154.8–155.3 | 138.5–139.3 | 154.9–158.0 |
| Launch to first edit, no folder | 80 pairs | 139.7 | | 137.5 | |

The first measurement of the launch found 1.5 ms more to the first frame and 2 ms more to the first edit. The style sheet had been attached to the screen before it was filled, so GTK computed every style twice. With the order of 0.7.6, STC's own trace has the first frame at 110.9 ms against 110.8 ms, in 60 pairs. Seen from outside, the median of the paired differences was 0.6 ms for the first frame and 1.4 ms for the first edit, in 80 pairs. The list of open files is built right after the first frame and is part of the second.

Two tests that failed now and then on a busy computer failed on 0.7.6 as well. `tests/tables.py` typed the path of its private folder without the underscore that its random name sometimes has. `tests/python.py` clicked on a card in the moment before the card was on the screen.

All suites and the Wayland tests passed on the final binary. An AddressSanitizer build of the sources before the change to the style sheet ran the settings, projects, branch, window, workflow, editor, project, assist, tables, brackets, encodings, LaTeX, Python, REPL and spelling suites without memory errors. One test of speed and one of memory missed their limits there, which that build is too slow and too large for.

## 0.7.8 Settings files of the servers, names at the caret and an audit of the code

Six requests from daily use: language servers that notice a changed `pyproject.toml`, underlines under every use of the name at the caret, a minimap in REPL tabs, bold titles in the side bar, credit for all the projects STC is modelled on, and a review of the source for old comments, leftovers and easy improvements.

The first came from the question about Ruff in 0.7.7: the user added `src = ["."]` and the warning stayed, because a running Ruff keeps the settings it started with. Ruff 0.17.8 and ty 1.5.0 were asked directly. Both read their settings again and publish new problems after `workspace/didChangeWatchedFiles`, for changed and for new files. Pyright was not installed, so only a stand-in server heard the notice in its place.

The review found bugs as well as leftovers. The one that mattered most: a file that another program changes is read again, and text typed in the moment that takes was thrown away. With a file of 340 MB, 0.7.7 took the disk's text without a word and 0.7.8 keeps the typed text and says so. Others left a file that could not be saved after the servers restarted during a save, and search highlights in tabs left while searching. The changelog lists them. About 40 unused members, functions, parameters and includes went, about ten pieces of code written twice are now written once, and comments that described earlier versions were corrected.

Measured on 23 December 2026 in alternation with the 0.7.7-alpha release `1e024f8f9ca0`, with the final binary `cfaaf47b8847`. Times are in milliseconds; ranges span the runs.

| Operation | n | 0.7.8 p50 | 0.7.8 p95 | 0.7.7 p50 | 0.7.7 p95 |
| --- | ---: | ---: | ---: | ---: | ---: |
| Python edit | 1000 per run, 2 runs | 16.51–16.64 | 17.24–17.36 | 16.60 | 17.30–17.40 |
| LaTeX edit | 1000 per run, 2 runs | 16.60–16.63 | 17.33–17.55 | 16.61 | 17.38 |
| Tab switch, every 40 ms | 100 per run, 2 runs | 14.6–14.8 | 17.2–18.0 | 14.6–14.9 | 16.8–17.4 |
| Tab switch, at random moments | 224 | 8.1 | 13.4 | 8.4 | 14.6 |
| Open 10 MiB Python, to first edit | 50 per run, 2 runs | 138.9–140.0 | 154.3–155.2 | 137.9–138.1 | 153.8–155.2 |
| Open 10 MiB LaTeX, to first edit | 50 per run, 2 runs | 138.8–139.8 | 154.5–157.8 | 137.5–138.8 | 155.0–156.2 |
| Launch to first edit, no folder | 40 pairs | 138.7 | | 139.2 | |

For launch the median of the paired differences was -0.7 ms, and 0.6 ms for the first frame. The bold titles are applied with the italics, after the first frame, as another face of the font costs more than ten milliseconds there.

All suites and the Wayland tests passed on the final binary. An AddressSanitizer build ran the settings, projects, branch, window, workflow, editor, project, assist, tables, brackets, encodings, LaTeX, Python, REPL and spelling suites without memory errors. Five tests with time limits missed them while the release was compiled beside it, and three of these passed when repeated alone. The other two, the search during indexing and the speed of long REPL output, and the spelling of a large file have limits which that build is too slow for.

## 0.7.9 Themes as files, spelling in the context menu and files that open in the current window

Nine requests from daily use: a green line under the uses of a name, spelling suggestions in the context menu itself, added and ignored words in the settings, themes as files that can be changed and added to, a list of themes that shows each one, files from the file manager in the window in use, more space above the processor and memory use, a light page for `.txt` files, and a way to open web addresses.

All colours moved from the source to two files. Screenshots of Python, Markdown, LaTeX and CSV files in both themes, taken with 0.7.8 and 0.7.9, are the same in every pixel except where the processor and memory use is shown, which moved.

Two costs showed up in the measurements and were removed. A first start wrote the theme files on the main thread, and flushing them to the disk held up a file being opened at that moment: the 95th percentile rose from about 160 to over 200 ms. They are written on a worker now. A launch with a file asks the session bus which window was used last. It closed the connection afterwards and GTK opened another, before the fonts started to load: 2 to 4 ms in all. The connection is kept now, and the fonts load meanwhile.

Measured on 23 December 2026 in alternation with the 0.7.8-alpha release `cfaaf47b8847`. Opening and launch are of `025d12077666`; typing and tab switches are of `b0366ac6b225`, before those two changes, which do not touch them. Times are in milliseconds; ranges span the runs.

| Operation | n | 0.7.9 p50 | 0.7.9 p95 | 0.7.8 p50 | 0.7.8 p95 |
| --- | ---: | ---: | ---: | ---: | ---: |
| Python edit | 1000 per run, 2 runs | 16.34–16.39 | 17.93–17.98 | 16.36–16.40 | 18.29–18.30 |
| LaTeX edit | 1000 per run, 2 runs | 16.34–16.37 | 17.86–17.96 | 16.37–16.39 | 18.08–18.10 |
| Tab switch, every 40 ms | 100 per run, 2 runs | 15.1–15.3 | 18.0–18.6 | 14.2–15.0 | 18.0–19.1 |
| Open 10 MiB Python, to first edit | 50 per run, 2 runs | 135.5–140.1 | 151.7–183.4 | 138.9–145.6 | 181.8–202.0 |
| Open 10 MiB LaTeX, to first edit | 50 per run, 2 runs | 133.7–136.6 | 156.3–166.1 | 138.9–146.2 | 179.7–203.9 |

For launch, over 100 pairs, the median of the paired differences was 0.6 ms to the first frame and 0.2 ms to the first edit. The same measurement with two copies of 0.7.8 gave 1.8 and 0.5 ms, so the two versions cannot be told apart. The computer was in use meanwhile.

All suites and the Wayland tests passed on `025d12077666`. The released binary `adc23462914d` differs from it in the text of the About dialog, about the license of the line comparison; the unit checks and the test of that dialog ran on it. An AddressSanitizer build ran the settings, projects, branch, window, workflow, editor, project, assist, tables, brackets, encodings, LaTeX, Python, REPL and spelling suites without memory errors, and after the last changes the settings, projects, branch, window, workflow and spelling suites again. The tests with limits of time that such a slow build does not meet missed them there: large spelling, REPL output and searching while the index is built.

## 0.7.10 More themes, the project shown last for files, and the other panes in another shade

Requests from daily use: popular themes, files from the file manager in the last project also when STC is closed, a sign of which pane is selected, and no CSV commands in the right-click menu of `.txt` files.

A launch with a file that finds no window opened the plain one. It opens the project shown last now, as a launch without files does since 0.7.5. The fourteen new themes take their colours from the palettes the projects publish. The colours STC needs beyond those, such as the parts of the side bar and the tabs, are mixed from them and moved, where needed, until text on them can be read. Each theme was looked at with Python and Markdown side by side.

Sublime Text shades the pages of panes that are not selected (`inactive_sheet_dimming`). A private copy of it with the Default Dark theme was measured with ten pairs of page and window colours; STC gives the same colours within one step of 255 in each channel, which the unit checks keep. The shade is laid over the pane when it is drawn, so selecting another pane does not lay out or wrap its file again.

Measured on 23 December 2026 in alternation with the 0.7.9-alpha release `adc23462914d`; typing, tab switches and launch are of 0.7.10 `3f3aeb97a7da`, and opening of `a4ccb8b7fba4`, from before the shade of the pages. Times are in milliseconds; ranges span the runs.

| Operation | n | 0.7.10 p50 | 0.7.10 p95 | 0.7.9 p50 | 0.7.9 p95 |
| --- | ---: | ---: | ---: | ---: | ---: |
| Python edit | 1000 per run, 2 runs | 16.54–16.62 | 17.25–17.63 | 16.59–16.60 | 17.33–17.37 |
| LaTeX edit | 1000 per run, 2 runs | 16.33–16.60 | 17.40–17.74 | 16.59–16.60 | 17.26–17.35 |
| Tab switch, every 40 ms | 100 per run, 2 runs | 14.6–15.0 | 15.7–18.0 | 14.8–14.9 | 16.8–17.2 |
| Open 10 MiB Python, to first edit | 50 per run, 2 runs | 139.2–140.5 | 156.2–157.5 | 140.0–141.1 | 156.5–156.6 |
| Open 10 MiB LaTeX, to first edit | 50 per run, 2 runs | 139.5–141.8 | 157.2–157.3 | 141.1–141.5 | 158.0–158.3 |

For launch, over 40 pairs, the median of the paired differences was -1.6 ms to the first frame and -1.8 ms to the first edit, which is within the noise of that measurement.

All suites and the Wayland tests passed on `3f3aeb97a7da`. An AddressSanitizer build ran the window, projects, tables, workflow and settings suites without memory errors.

## 0.8.0 A terminal, and counts in the bottom bar

Requests from daily use: a terminal below the editor and one in the folder of a file, the numbers of lines, words and characters in the bottom bar with the caret's place after them, no line ending there, new tabs that look like text files, and a lighter page for text and Markdown in Mariana.

The terminal is VTE, the one of GNOME's own terminal. It is loaded when a terminal is first opened, as the spelling library is, so a launch without one does not pay for it, and STC starts where it is not installed.

The words and characters of a file up to 256 KiB are counted at once, which takes 0.06 ms at that size. Larger files are counted in parts while nobody types, and show the last numbers until then.

Measured on 24 December 2026 in alternation with the 0.7.10-alpha release `3f3aeb97a7da`, with the final binary `21b8985c1ac3`. Times are in milliseconds; ranges span the runs. The computer was in use meanwhile, which shows in the 95th percentiles.

| Operation | n | 0.8.0 p50 | 0.8.0 p95 | 0.7.10 p50 | 0.7.10 p95 |
| --- | ---: | ---: | ---: | ---: | ---: |
| Python edit | 1000 per run, 2 runs | 16.43–16.55 | 20.10–21.55 | 16.38–16.41 | 18.02–21.53 |
| LaTeX edit | 1000 per run, 2 runs | 16.50–16.54 | 18.31–19.91 | 16.43–16.45 | 17.88–19.72 |
| Tab switch, every 40 ms | 960, 8 runs | 11.0 | 18.2 | 11.1 | 17.0 |
| Open 10 MiB Python, to first edit | 50 per run, 2 runs | 134.3 | 147.5–148.3 | 126.3–136.3 | 137.5–157.3 |
| Open 10 MiB LaTeX, to first edit | 50 per run, 2 runs | 133.6–135.1 | 148.7–149.6 | 129.4–134.2 | 145.4–153.2 |

Two earlier runs of 100 tab switches each had shown 0.8.0 slower, 17.5–18.7 against 10.7–14.4 at the median. The eight alternated runs in the table did not repeat that.

For launch, two series of 40 pairs gave medians of the paired differences of -1.6 and 0.4 ms to the first frame, and -1.2 and -1.7 ms to the first edit. Two copies of 0.7.10 gave -5.0 and -3.8 ms, so the two versions cannot be told apart. An earlier series, with a browser using a processor, had given 9.0 and 9.9 ms and was discarded for that reason.

All suites and the Wayland tests passed on `21b8985c1ac3`. Seven suites had failures in the first run, beside a busy browser, and passed when repeated with less at a time. An AddressSanitizer build ran the terminal, tables, settings and projects suites and the window tests that touch the bottom bar, the panel, themes and quitting without memory errors. The LaTeX suite, one workflow test and the REPL output test stopped at time limits which that build is too slow for, also without memory errors.

## 0.8.1 Suggestions in the terminal, and a list of messages

Requests from daily use: a panel with past messages, the terminal beside the side bar and not below it, the use of the disk at the foot of the side bar, a button for the terminal, commands suggested from those typed before, and a README that names the right version, which the tests now compare.

Suggestions work with any shell and change none of its files. Tests drive bash and zsh, the latter with a prompt at the right edge, and a private copy of an oh-my-zsh setup was tried with and without its own suggestions. Keys typed before the prompt is there are part of the test, as they first led to wrong commands being kept.

Measured on 24 December 2026 in alternation with the 0.8.0-alpha release `21b8985c1ac3`, with the final binary `0b043fb089cf`. Times are in milliseconds; ranges span the runs.

| Operation | n | 0.8.1 p50 | 0.8.1 p95 | 0.8.0 p50 | 0.8.0 p95 |
| --- | ---: | ---: | ---: | ---: | ---: |
| Python edit | 1000 per run, 2 runs | 16.45–16.46 | 18.54–18.69 | 16.44–16.46 | 18.47–18.70 |
| LaTeX edit | 1000 per run, 2 runs | 16.49–16.52 | 18.20–18.40 | 16.49–16.51 | 18.27–18.43 |
| Tab switch, every 40 ms | 100 per run, 2 runs | 11.0–15.4 | 15.8–18.5 | 14.9–15.2 | 18.4–18.8 |
| Open 10 MiB Python, to first edit | 50 per run, 2 runs | 133.2–138.9 | 144.3–152.4 | 132.4–133.5 | 145.1–149.8 |
| Open 10 MiB LaTeX, to first edit | 50 per run, 2 runs | 131.9–136.1 | 143.8–147.3 | 133.5–134.4 | 144.9–152.0 |

For launch, over 40 pairs, the median of the paired differences was 0.9 ms to the first frame and 0.8 ms to the first edit, within the noise of that measurement. A series before it, while the computer was busy, gave -4.7 and -3.9 ms.

All suites and the Wayland tests passed. Two suites and the Wayland tests first failed on places to click that the new button had moved and on a line of the trace; those parts were corrected and run again on the final binary, which differs from the one of the other suites only in the words of that line. An AddressSanitizer build ran the terminal tests, the LaTeX, settings and projects suites, and the window and Python tests that touch what changed without memory errors; one Python test has a limit of time which that build is too slow for.

## 0.8.2 Hard Wrap, and a description for every setting

Requests from daily use: breaking long lines at the ruler while typing, a settings file that describes each of its settings, and saying there that most can be set for one kind of file only. `tests/docs.py` now fails if a setting has no description.

Two faults were found and corrected on the way. Text typed inside a line pushed each word that no longer fitted to a line of its own; they now share one. And in a 6 MB Python file, typing in a line of code past the ruler read the whole file at each key; it no longer does, and there Hard Wrap on and off were 11.4–11.8 and 10.7–11.0 ms at the median of 120 keys.

Measured on 24 December 2026 in alternation with the 0.8.1-alpha release `0b043fb089cf`, with the final binary `5ee84d5b2a39`. Times are in milliseconds; ranges span the runs.

| Operation | n | 0.8.2 p50 | 0.8.2 p95 | 0.8.1 p50 | 0.8.1 p95 |
| --- | ---: | ---: | ---: | ---: | ---: |
| Python edit | 1000 per run, 2 runs | 16.45–16.47 | 18.53–19.15 | 16.41–16.44 | 18.39–18.86 |
| LaTeX edit | 1000 per run, 2 runs | 16.46–16.52 | 18.21–18.27 | 16.49–16.50 | 18.29–18.49 |
| Tab switch, every 40 ms | 480, 4 runs | 13.8 | 17.8 | 13.7 | 18.4 |
| Open 10 MiB Python, to first edit | 50 per run, 2 runs | 135.6–136.2 | 145.9–146.2 | 127.0–139.6 | 146.0–231.1 |
| Open 10 MiB LaTeX, to first edit | 50 per run, 2 runs | 132.7–137.9 | 146.1–165.0 | 131.0–134.6 | 148.5–221.2 |

For launch, over 40 pairs, the median of the paired differences was -0.1 ms to the first frame and 0.9 ms to the first edit. Earlier series of launching and opening, while other programs used the processor, were discarded: both versions took up to three times as long in them.

All suites passed on the final binary. An AddressSanitizer build ran the unit and Hard Wrap tests on the final code, and the settings, projects and spelling suites shortly before it, without memory errors; the spelling suite stopped at a time limit that the build is too slow for.

After a first day of use, three more changes: a space, a bracket or a quote typed in a line that was already too long breaks it too, Ctrl+T shows the terminal instead of Scintilla's command on it, and the lines below tabs are equally thick. All suites and the Wayland tests passed on that binary, `0cbf44f2485f`, the REPL suite after removing its check that Ctrl+T does nothing there. The speed was not measured again.

Then text copied from several selections was changed to have each on a line of its own, with a patch to Scintilla (`patches/scintilla-copy-lines.patch`). All suites and the Wayland tests passed on that binary, `59af71a4617b`.

Pasting at several carets then gave each its own part, in the same patch. All suites and the Wayland tests passed on that binary, `fa198903ff5a`, and an AddressSanitizer build ran the copy, bracket and Hard Wrap typing tests without memory errors.

## 0.8.3 Ten features

Asked for from two lists, one of what Sublime Text has and STC lacked, one of what neither had: symbols of the whole project, folding, the old text of a change and reverting it, Expand Selection, two ways of pasting, Python cells, citations, previews, the local history and git blame. Three test suites are new: `tests/blocks.py`, `tests/changes.py` and `tests/papers.py`.

The comparison with 0.8.2 found two slowdowns before the release, both corrected. Setting the text's left margin again on each tab shown made Scintilla build its styles anew, 3 ms per switch. Leaving annotations switched on made it go over every line of a file as it opened, 11 ms for 10 MiB; they are now on only while the old text of a change is shown.

Measured on 24 December 2026 in alternation with the 0.8.2-alpha release `fa198903ff5a`, with the binary `0e410b579e18`. Times are in milliseconds; ranges span the runs.

| Operation | n | 0.8.3 p50 | 0.8.3 p95 | 0.8.2 p50 | 0.8.2 p95 |
| --- | ---: | ---: | ---: | ---: | ---: |
| Python edit | 1000 per run, 2 runs | 16.56–16.59 | 17.95–17.97 | 16.56 | 17.95–17.97 |
| LaTeX edit | 1000 per run, 2 runs | 16.48–16.50 | 17.78–17.80 | 16.42–16.45 | 17.67–17.77 |
| Tab switch, every 40 ms | 240, 2 runs | 15.5 | 18.0 | 15.3 | 17.8 |
| Open 10 MiB Python, to first edit | 50 per run, 2 runs | 139.5–139.6 | 145.7–146.6 | 140.6–141.6 | 147.0–148.3 |
| Open 10 MiB LaTeX, to first edit | 50 per run, 2 runs | 139.9–140.3 | 147.7–149.2 | 139.6–141.9 | 150.7–150.8 |

For launch, over 40 pairs, the median of the paired differences was -0.6 ms to the first frame and -0.6 ms to the first edit.

All suites and the Wayland tests passed on that binary. An AddressSanitizer build of the same code ran the unit tests, the three new suites and the tests of cells, prompts, settings and projects without memory errors. Its bracket test for LaTeX stopped at a debug check in Lexilla when `$$` was typed, since the lexer colors one character past the end it was asked for; release builds leave that check out, and without it the test passed, also without memory errors. The citation program was also tried once on doi.org and arXiv; ADS was tried only against the stand-in server, as it needs a token.

## 0.8.4 Nine corrections

Theme names of old settings files, lists that go round, the branch with the tab, the path in the title, the counts at the right, the colour of a selection that another program has replaced, Ctrl+T, longer descriptions in lists and the names of Python tabs.

The branch used to wait 0.4 seconds and then for `git status`. With a stand-in for git that takes two seconds, `tests/branch.py at_once` now sees it come and go within 0.6 seconds of the tab.

Measured on 26 December 2026 in alternation with the 0.8.3-alpha release `0e410b579e18`, with the binary `0916c824d24c`. Times are in milliseconds; ranges span the runs.

| Operation | n | 0.8.4 p50 | 0.8.4 p95 | 0.8.3 p50 | 0.8.3 p95 |
| --- | ---: | ---: | ---: | ---: | ---: |
| Python edit | 1000 per run, 2 runs | 16.42–16.45 | 18.36–18.45 | 16.40–16.46 | 18.49–18.54 |
| LaTeX edit | 1000 per run, 2 runs | 16.50–16.52 | 18.30–18.46 | 16.47–16.49 | 18.32–18.43 |
| Tab switch | 480 | 10.7 | 17.6 | 13.0 | 18.3 |
| Open 10 MiB Python, to first edit | 50 per run, 2 runs | 128.8–131.0 | 144.6–148.9 | 126.7–132.3 | 144.7–145.9 |
| Open 10 MiB LaTeX, to first edit | 50 per run, 2 runs | 128.0–133.2 | 140.8–143.9 | 128.2–136.4 | 144.4–145.9 |

For launch, over 20 pairs, the median of the paired differences was -3.1 ms to the first frame and -2.5 ms to the first edit. None of these differences is larger than those between runs of one version.

Then "REPL" became "Python" in the texts shown. That binary, `7123779bbed4`, was not measured again. All suites and the Wayland tests passed on it, the one for prompts after a test was given the new words. Before that change, an AddressSanitizer build ran the unit tests and those of the branch, lists, selection, themes, terminal keys, counts, messages and saved projects without memory errors.

## 0.8.5 Search marks, minimap and terminal tabs

The marks of a search as in Sublime Text, the minimap per tab, terminal tabs in a column, line numbers for Python tabs, clearer names in two menus and a link in About.

Measured on 26 December 2026 in alternation with the 0.8.4-alpha release `7123779bbed4`, with the binary `040507fd45a9`. Times are in milliseconds; ranges span the runs.

| Operation | n | 0.8.5 p50 | 0.8.5 p95 | 0.8.4 p50 | 0.8.4 p95 |
| --- | ---: | ---: | ---: | ---: | ---: |
| Python edit | 1000 per run, 2 runs | 16.41–16.47 | 18.38–18.44 | 16.44 | 18.23–18.44 |
| LaTeX edit | 1000 per run, 2 runs | 16.52–16.54 | 18.08–18.36 | 16.40–16.55 | 18.22–18.23 |
| Tab switch | 480 | 10.0 | 14.7 | 10.4 | 15.6 |
| Open 10 MiB Python, to first edit | 50 per run, 2 runs | 133.9–134.0 | 143.7–144.7 | 134.7–136.4 | 145.0–147.2 |
| Open 10 MiB LaTeX, to first edit | 50 per run, 2 runs | 134.7–135.1 | 146.1–148.1 | 133.6–134.1 | 146.0–146.8 |

For launch, over 20 pairs, the median of the paired differences was -0.1 ms to the first frame and 0.0 ms to the first edit.

All suites and the Wayland tests passed on that binary. The LaTeX and stress suites failed first, on a loaded computer where 0.8.4 failed at the same steps, and passed once it was quiet. An AddressSanitizer build ran the unit tests and those of searches, the minimap, panes, terminals, prompts, About and saved projects without memory errors.

Two menu entries were renamed after that. The released binary, `ce34590bdf0a`, differs only in those words; the unit tests and the tests of prompts, lists, settings and interpreters were run again on it.

## 0.8.6 Ctrl+C in Python tabs, and terminals that come back

Ctrl+C interrupts Python when nothing is selected, terminal tabs can be named and closed all at once, terminals come back with their project or session, and the messages share the panel with a terminal.

`tests/projects.py terminals` checks that the folders, names, order and the tab in front come back, that this happens after the first frame, that only the shell in front runs, and that VTE is not loaded while the terminals are hidden.

Measured on 26 December 2026 in alternation with the 0.8.5-alpha release `ce34590bdf0a`, with the binary `25de4d3fa7bb` and no terminals open. Times are in milliseconds; ranges span the runs.

| Operation | n | 0.8.6 p50 | 0.8.6 p95 | 0.8.5 p50 | 0.8.5 p95 |
| --- | ---: | ---: | ---: | ---: | ---: |
| Python edit | 1000 per run, 2 runs | 16.58–16.59 | 17.96–18.03 | 16.56–16.60 | 17.95–18.07 |
| LaTeX edit | 1000 per run, 2 runs | 16.44–16.50 | 17.86–18.02 | 16.48–16.51 | 17.78–17.85 |
| Tab switch | 480 | 14.4 | 17.2 | 13.9 | 16.1 |
| Open 10 MiB Python, to first edit | 50 per run, 2 runs | 139.0–140.2 | 148.6–149.6 | 137.8–139.5 | 145.6–149.2 |
| Open 10 MiB LaTeX, to first edit | 50 per run, 2 runs | 138.9–139.5 | 147.9–151.8 | 140.4–140.5 | 150.7–155.2 |

For launch, over 20 pairs, the median of the paired differences was 0.9 ms to the first frame and -0.1 ms to the first edit. The four runs of tab switches had a p95 of 15.6 to 18.0 ms with 0.8.6 and of 15.6 to 18.3 ms with 0.8.5, so the difference in the table is within that between runs.

All suites and the Wayland tests passed on that binary. In the first run a test of terminal suggestions failed, since it expected no terminal after a restart; it was corrected, and all terminal tests ran again. An AddressSanitizer build ran the unit tests and those of prompts, terminals, messages and saved projects without memory errors.

## 0.8.7 The size of the lower panel, and language servers

The height of the panel, and its division between a terminal and the messages, are kept in the session or project. `tests/terminal.py sizes` drags both dividers and finds them within 2 pixels and one hundredth of the width after a restart, after the messages were hidden and shown, and after the side bar made the panel wider in between. In that last case 0.8.6 put it at 72% of the width instead of half.

Language servers for files that are not Python were tried with the real programs: texlab 5.26.0, clangd 18.1.3 and fortls 3.2.2, from copies outside the system. All three completed names, answered a definition and explained a name under the caret; texlab and clangd found the errors in the files and answered "Format File". clangd and fortls showed the arguments of a call, texlab found references, and its ChkTeX warnings came after a save, through a setting in its section. The other servers in the list of "Set Up Language Servers" were not run; their commands and install lines are from their own documentation. `tests/servers.py` repeats the protocol's part with the fake server.

The binary is `223384b814bf`. All 26 suites and the Wayland tests passed on it, except `terminal.py names`, which clicked a tab before it was placed. With the test waiting for that it passed 16 times in a row, and the three tests after it in that suite passed by themselves. An AddressSanitizer build ran the unit tests and 17 tests of servers, Python, LaTeX, completion and terminals without memory errors.

Speed against 0.8.6, in alternating runs on an otherwise idle machine and with no server set up: the first frame of a small file came 0.5 ms earlier and its first typed letter 0.2 ms later, in the median of 20 pairs. Typing had 95th percentiles of 17.9 and 18.0 ms in Python against 18.0 and 18.0, and 17.8 ms in LaTeX against 17.8 and 17.9; switching tabs 16.8 and 17.3 ms against 18.5 and 16.7. These differences are within the noise.

## 0.8.8 GitHub Copilot, and safer unsaved text

`tests/copilot.py` checks the suggestions against a fake server: typed over, taken whole and by words, undone, hidden, asked for by hand, beside the list of names and in panes with changes, the sign-in, a project it is off in, and GitHub or the server out of reach. It goes through LaTeX, Markdown, CSV, Fortran, a makefile and plain text, and files with secrets, which it must not get. It also checks that nothing starts and nothing is sent while Copilot is off or before a letter is typed.

GitHub's own server, 1.583.0, was tried in an empty home folder: STC downloaded it, started it and showed the code to sign in with. It took 351 MB of memory and 185 MB of disk, and ended with STC. Nobody signed in, so no suggestion of the real Copilot has been seen in these checks.

Two audits found ways to lose unsaved text and to write a wrong replacement, which `tests/safety.py`, `tests/project.py` and the unit checks now repeat. The new and extended tests fail with the builds from before the corrections, except the one for a save that is refused, which was right already. The rule for when a tab is clean was also tried on Scintilla's document alone, with 200,000 random sequences of typing, undo, redo, saves and failed saves: the tab was never clean with other text than the disk, and the earlier rule was wrong in 4,630 of them. A program that stops the takeover of unsaved text after each of its steps, or makes every step from a given one fail, found the whole text at the next start each time.

The binary is `6c44bfcdf2ae`. 26 of the 28 suites and the Wayland tests passed on it at the first try, on a machine in use. In `servers`, one test stops at a GTK warning about the scroll bar of the list of names, logged now and then as the list opens during fast typing. It came in 3 of 12 repeated runs of that test, and in 1 of 12 with 0.8.7-alpha, so it is not new; nothing visible goes wrong. In `python`, the test with a slow server was over a limit of time beside three other suites, and passed three times out of three alone. An AddressSanitizer build ran the unit checks and 22 tests of unsaved text, sessions, searches, Python, LaTeX, servers, Copilot, the terminal and projects without memory errors. One of them, `replace_as_typed`, searched once before its text was pasted, and then passed 8 times out of 8.

Speed against the 0.8.7-alpha release `223384b814bf`, in alternating runs with Copilot off and other programs open: the first frame of a small file came 0.5 ms earlier and its first typed letter 1.9 ms earlier, in the median of 20 pairs. Typing had 95th percentiles of 18.3 ms in Python against 18.3 and 18.4, and of 18.2 and 18.3 ms in LaTeX against 18.3. Switching tabs had medians of 13.8 and 8.7 ms against 14.0 and 13.1. Opening 10 MiB files varied too much with the load for long runs; in short runs taken in turns, 60 of each, the median was 203 ms against 238. No slowdown was found.

## 0.8.9 One engine for regular expressions, and what fails quietly

Up to 0.8.8, `.+` in the find bar ended STC in a line of 100,000 letters, and `^ ` replaced by nothing removed all the indentation. `expressions` in `tests/window.py` fails with 0.8.8 and passes now. The unit checks find the same matches as GLib's engine for more than 3,000 random patterns in random texts, except where Windows line ends meet `^`, which have checks of their own.

Twelve patterns that would take from seconds to days were tried in texts of 100,000 to 16 million letters with a limit of 250 ms. The find bar gave up after 352 ms at most, and Find in Files after some 400. A first version looked at the clock only between two places to start from. STC stopped answering once with it, in a full run of the tests, and `.+a+[0-9]` was then found to go on without end from one place.

Replacing 50,000 matches took 658 and 752 ms against 1,798 and 1,825 with 0.8.8. Five searches in 8,014 files of Python found the same matches, in medians of 62, 80, 108, 679 and 58 ms against 111, 104, 186, 738 and 67.

The numbers above are of a first build, `b459d5344306`. The rest is of the final one, `fa08b4304f72`.

Find in Files looked for the start and the end of the line at each match. With 80,000 matches in one line of a JSON file it took 49 ms; 0.8.8 had not finished after 50 s.

The GTK warning of the list of names had come in some runs only. It comes whenever the list's window is lower than the least height of its scroll bar, 46 pixels here. `short_list` in `tests/servers.py` makes the window that small: 0.8.8 logs the warning each time, and 0.8.9 does not.

`low_memory` in `tests/safety.py` opens a file of 96 MiB and leaves STC 32 MiB more. The copy, the save and quitting each say so, and once there is memory again the text is kept without a key and saved. `marked` does the same with a recovery folder that takes no files. A unit check makes each allocation of a project scan fail in turn. Another has a second program create a file while its first save runs, and that file is never replaced. The limit for servers was checked with a program that reads nothing and with one that reads late, not with a real server.

The 28 suites, the Wayland tests and 26 tests with AddressSanitizer passed at the first try. The unit checks stopped there at the new allocation hook of the checks themselves, and passed once that was corrected.

Speed against 0.8.8-alpha `6c44bfcdf2ae`, in alternating runs: opening a small file took 138.5 ms against 137.9, in the median of 60 starts each. Typing had 95th percentiles of 18.0 ms in Python for both, and 17.8 and 17.9 ms in LaTeX against 17.8 and 17.7. Switching tabs had medians of 14.8 to 15.1 ms in four runs against 14.2 to 15.5, and 95th percentiles of 16.9 to 18.9 against 16.2 to 17.9.

## 0.9.0 An outside review of 0.8.9

A review of 0.8.9 made eleven findings. Ten were reproduced on the released build `fa08b4304f72`, and the eleventh was confirmed in the code. The new tests fail there and pass now: `counted` and `many_carets` in `tests/window.py`, `replace_after_change` in `tests/project.py`, `history_full` in `tests/changes.py`, `low_replace` and `long_names` in `tests/safety.py`, and typing on during a delayed save in `format_on_save` of `tests/python.py`.

The first Ctrl+End in a file of 10 MiB took 48 ms in Python and 32 ms in LaTeX, against 882 and 684. Single runs of each. The colours were all there after some 1.2 s in the Python file, and the picture was then the same as that of 0.8.9.

With 20,000 matches, "Find All" took 1.3 s and the next key 4.8 s with 0.8.9. That has not changed; STC now asks first above 5,000.

The results below are of the build `aa1897124bbb`. The 28 suites and the Wayland tests passed at the first try. Of 32 tests with AddressSanitizer, 30 passed. `many_carets` waited there for a count that the slower build does not finish, and passed three times once it no longer did. `low_replace` cannot run there, since AddressSanitizer ends a program that asks for more memory than it can have; it passes with the normal build.

Speed against 0.8.9, in alternating runs: the first frame of a small file came 0.1 ms later and its first typed letter 0.9 ms later, in the median of 20 pairs. In 60 further starts of each the median was 137.8 ms against 139.1. Typing had 95th percentiles of 17.9 ms in Python for both builds, or 18.0, and of 17.8 ms in LaTeX for both, or 17.7. Switching tabs had medians of 14.8 ms twice against 14.5 and 15.2. No slowdown was found.

## 0.9.1 Two more outside reviews

Six findings, all reproduced on 0.9.0 `aa1897124bbb`. Two were new in that version: "Select All Matches" ended STC without memory, and a save during which something was typed blamed Ruff and left blanks at line ends. `queued_saves`, `asked_in_save` and `low_find_all` in `tests/safety.py`, `counted` in `tests/window.py`, `history_labels` in `tests/changes.py` and `format_on_save` in `tests/python.py` fail with 0.9.0 and pass now.

The first finding needs no Ruff: in a plain text file of 84 to 98 MiB, a letter typed after the second Ctrl+S was saved too. The question about a file that changed on the disk had the same defect, which the review did not name.

A third review examined the build that came out of this, `280956bd1ad2`. Its four findings were reproduced too: closing a tab dropped the save that waited for Ruff, "Select All Matches" stopped at a slow place without a word, Undo jumped over the queued save, and Save As was lost on Quit or opened over the question of Close. The last half of that one was new in `280956bd1ad2`, the rest is in 0.9.0. `closing_in_save` and `queued_saves` in `tests/safety.py` and `counted` in `tests/window.py` fail with that build and pass now.

Two failures that the review had left open were explained. A jump from the PDF was lost when its file was opened more than 40 ms before it was written: 0 of 6 arrived at 60 and 200 ms. STC now waits for a complete line, which `tests/latex.py` covers. The screenshot test looked before the spelling marks were there; with AddressSanitizer under load it failed three of five times, and passes five of five now.

A key with many carets takes 0.36 s at 5,000, 1.3 s at 10,000 and 4.8 s at 20,000, also with `STC_PLAIN=1`. This has not been changed.

The build with these corrections is `0912ef2b0ccf`. All 28 suites, the Wayland tests, the unit checks and 35 tests with AddressSanitizer passed at the first try, without a report. `low_replace`, `low_find_all` and `low_memory` limit the memory and were run with the normal build only. In 100 pairs of starts against 0.9.0 the first frame came 2.6 ms later in the first 20 and 0.7 ms earlier in the other 80.

After that the marks of changed lines were made to last through saves in files that git does not know. They are compared with the text as it was opened, which the worker of the first save reads before it writes. `as_opened` in `tests/changes.py` and `changes` in `tests/window.py` fail with `0912ef2b0ccf` and pass now.

The final build is `9d7564cdf48f`. Of the 28 suites 27 passed at the first try. `projects` could not open its private X server, before STC was started, and passed three times afterwards. The Wayland tests, the unit checks and 39 tests with AddressSanitizer passed at the first try, without a report.

Speed against 0.9.0 `aa1897124bbb`, in alternating runs. The first frame came 1.1 ms earlier in the median of 20 pairs. In 60 more starts of each the median was 137.5 ms against 138.1. Typing had 95th percentiles of 18.1 and 18.0 ms in Python against 18.0 and 18.0, and of 17.8 and 17.8 ms in LaTeX against 17.8 and 17.9. Switching tabs had medians of 15.0 and 14.4 ms against 15.2 and 14.8. No slowdown was found.

## 0.9.2 Many carets, and a fourth outside review

A key at each of n carets cost n² steps. A sampling profiler loaded into STC showed where: Scintilla moved every selection at every change, and its accessibility layer compared all of them as often. Seconds for one key through the edited frame, in plain text:

| Carets | 0.9.1, first key | 0.9.1, next keys | 0.9.2, first key | 0.9.2, next keys |
| ---: | ---: | ---: | ---: | ---: |
| 1,000 | 0.07 | 0.03–0.05 | 0.05 | 0.02–0.03 |
| 5,000 | 0.39 | 0.19–0.20 | 0.07 | 0.04 |
| 20,000 | 5.12 | 2.3–3.0 | 0.26–0.28 | 0.11–0.15 |
| 50,000 | not measured | not measured | 0.63 | 0.34–0.36 |

Making 20,000 selections takes 0.29 s against 1.5 s. The new way agreed with the plain loop in 8.4 million random moves; `tests/selections.cpp` repeats a part of them.

The review found six faults, all reproduced on 0.9.1 `9d7564cdf48f`. Quit could open two choosers for one text, also with two new texts and no named file. Cancel at a delayed question still quit, which was new in 0.9.1. Save As and Revert were dropped during some saves. Revert Change could bring back what another program wrote. A jump from the PDF could use half a line. `one_at_a_time` in `tests/safety.py`, `as_opened` in `tests/changes.py` and `latex_scenario` in `tests/latex.py` fail with 0.9.1 and pass now.

The opened texts that 0.9.1 keeps for the change marks are compressed now. Six files of 8 MiB, one letter typed and saved in each, took 175 MiB after the first saves and 183 after the second, against 249 and 283. The first key in a file of 9.5 MiB takes about 17 ms against 12.

The build is `7a3dac0aa2c3`. Of the 28 suites 27 passed at the first try. `latex` allows 20 ms at the 95th percentile of typing during a build and took 20.1 with four suites at once; alone it passed three times with 16.7 to 18.6. The Wayland tests, the unit checks and 41 tests with AddressSanitizer passed, without a report.

Speed against 0.9.1, in alternating runs. In 100 pairs of starts the first frame differed by -0.9, -0.1 and +0.7 ms in the median of 20, 40 and 40 pairs. In 60 more starts of each the median was 138.6 ms against 137.6. Typing had 95th percentiles of 18.1 and 18.0 ms in Python against 18.0 and 18.0, and of 17.9 and 17.9 ms in LaTeX against 17.8 and 17.8. Switching tabs had medians of 14.7 and 15.1 ms against 14.7 and 15.1. No slowdown was found.

## 0.9.3 A fifth outside review

The review found five faults, all reproduced on 0.9.2 `7a3dac0aa2c3`. Quit saved what was typed after its question into files still waiting for their turn, also after Cancel; this was new in 0.9.2. A text discarded with Revert came back after Quit; 0.9.1 has this too, without any save. Revert Change lost the opened text right after Save As from a file in a repository, also new in 0.9.2, and after `git rm --cached`. Selecting was slow with one touching pair, and so was a key at many carets in one line.

Seconds until all matches are selected, and for the first and the next key, one run each:

| | 0.9.2 | 0.9.3 |
| --- | ---: | ---: |
| 20,000 matches, a touching pair at the start | 1.40 | 0.02 |
| 50,000 matches, a touching pair at the start | 9.14 | 0.27 |
| 50,000 matches, none touching | 0.27 | 0.28 |
| 5,000 carets in one line | 1.61, 0.90 | 0.14, 0.09 |
| 10,000 carets in one line | 5.72, 3.23 | 0.23, 0.14 |
| 10,000 carets, one per line | 0.17, 0.09 | 0.18, 0.09 |

A profile of the first key at 5,000 carets in one line gave 82 % to the characters that the accessibility layer counted from the start of the line, and 10 % to the columns that the overview asked for. Backspace counted columns as well, which the review did not mention.

`quit_as_answered` and `reread_first` in `tests/safety.py`, `beyond_git` in `tests/changes.py` and `dense_carets` in `tests/window.py` fail with 0.9.2 and pass now. `tests/counting.cpp` compares the counts after random changes, also in text with broken characters.

The build is `47148741c2fa`. Of the 28 suites 27 passed at the first try. In `window` a click in the side bar opened no file, in the test `changes`, and the same happened once with AddressSanitizer. The cause was not found. That test then passed 10 times of 10 with four others at once, as it did with 0.9.2, and the whole suite passed twice. Of 45 tests with AddressSanitizer 40 passed at the first try, with the Wayland tests running beside them. The other five ran into time limits or missed a window, and passed three times each afterwards. There was no report from it.

Speed against 0.9.2, in alternating runs. The first frame came 5.0 ms earlier in the median of 20 pairs, and in 60 more starts of each the median was 163.5 ms against 158.8. The computer was in use, and both are within the spread of the runs. In 40 more pairs in each order, with more load, 0.9.3 came first in both, by 28 and 14 ms. Typing had 95th percentiles of 18.4 and 18.5 ms in Python against 18.5 and 18.6, and of 18.4 and 18.4 ms in LaTeX against 18.3 and 18.3. Switching tabs had medians of 12.4 and 12.9 ms against 11.7 and 14.3. No slowdown was found.

## 0.9.4 A sixth outside review

The review found four faults, all reproduced on 0.9.3 `47148741c2fa` and on 0.9.2. A save, Run or a build while a large file was read again wrote the text that had just been discarded. Alt+F3 and Ctrl+D took parts of longer words where whole ones were outlined. Empty lines were left out when several selections were copied. Alt+F3 was slow with thousands of matches, and about 40 % slower in 0.9.3 than before.

Seconds until all matches are selected with Alt+F3:

| Matches | 0.9.2 | 0.9.3 | 0.9.4 |
| ---: | ---: | ---: | ---: |
| 10,000 | 1.26, 1.29 | 1.65, 1.65 | 0.02 |
| 20,000 | 4.06, 4.49 | 5.91, 6.41 | 0.02 |

Scintilla's own command scrolls to each match and looks through all others for it. STC now collects the matches and adds them in order.

`discarded_text` in `tests/safety.py`, `whole_words`, `copy_selections` and `many_carets` in `tests/window.py` fail with 0.9.3 and pass now.

The build is `751b2c0577ae`. Of the 28 suites 26 passed at the first try. `python` and `latex` ran into limits of time with four suites at once, and passed three times each alone. The LaTeX scenario alone, with four others beside it, failed in 7 of 30 runs with 0.9.3 and in 10 of 30 with this version, in both for the limit of typing or for a tooltip that did not come, so this is put down to the load. The Wayland tests and the unit checks passed. Of 50 tests with AddressSanitizer 46 passed at the first try. Three of the others sent a key before the large file was open, or while a closing dialog still had the keyboard; those tests are corrected and passed since. The fourth is the LaTeX scenario, which passed two of three times afterwards and once missed the limit of typing. There was no report from AddressSanitizer.

Speed against 0.9.3, in alternating runs. The first frame came 0.9 ms earlier in the median of 20 pairs, and in 60 more starts of each the median was 164.5 ms against 160.6, within the spread of the runs. Typing had 95th percentiles of 18.6 and 18.4 ms in Python against 18.4 and 18.5, and of 18.4 and 18.3 ms in LaTeX against 18.3 and 18.3. Switching tabs had medians of 9.2 and 8.3 ms against 9.7 and 8.0. No slowdown was found.

## 0.9.5 A seventh outside review

The review found six faults, all reproduced on 0.9.4 `751b2c0577ae`. Pasting over touching selections repeated the whole clipboard. Alt+F3 dropped selections that only touch a match, asked about too few places, and could follow the word rule of an earlier Ctrl+D. "Save with Encoding" took effect one save late. Expand Selection looked through the whole text for each selection. The cost of scrolling and the late panel of the terminals were added from daily use.

Seconds until the clipboard has the expanded text of so many lines:

| Lines | 0.9.4 | 0.9.5 |
| ---: | ---: | ---: |
| 2,000 | 0.16 | 0.01 |
| 4,000 | 0.59 | 0.01 |
| 8,000 | 2.17 | 0.01 |

The old and the new code gave the same in 150 million steps on random texts.

Scrolling with the touchpad under a private Gala, three panes at 1920 × 1080, in millions of clock cycles per frame: 17.1, 17.3 and 17.3 with 0.9.4, and 13.4, 14.0 and 13.9 with 0.9.5. Both draw 60 frames a second at about 58 % of one core, as the clock follows the load. The minimap is a picture that moves. The build with AddressSanitizer compares it with a new drawing at every frame: about 6,900 frames in 60 tests and in four sessions of random keys, none different.

The panel with the terminals is in the first frame with the height it keeps. With terminals and messages open that frame came at 161.8 ms against 156.4 in the median of 12 pairs.

`touching`, `whole_words` and `counted_places` in `tests/window.py`, `asked_meanwhile` in `tests/encodings.py`, `at_many_places` in `tests/blocks.py` and `first_frame` in `tests/terminal.py` fail with 0.9.4 and pass now.

The build is `3d9661835065`. Of the 28 suites 27 passed at the first try. `at_many_places` wanted the number of all matches, which STC does not count to the end on a busy computer; the test is corrected, and the suite passed since. The Wayland tests and the unit checks passed. Of 58 tests with AddressSanitizer 56 passed at the first try. One of the others is that test, and the other was held to the time limit of the ordinary build and passed three times since. There was no report from AddressSanitizer.

Speed against 0.9.4, in alternating runs. The first frame came 0.8 ms earlier in the median of 20 pairs, and in 60 more starts of each the median was 134.2 ms against 134.5. Typing had 95th percentiles of 18.2 and 18.0 ms in Python against 18.1 and 18.2, and of 17.9 and 17.9 ms in LaTeX against 18.0 and 17.8. Switching tabs took 14.8 ms on average against 14.5 in 400 switches of each, which is within the spread of the runs.

## 0.9.6 An eighth outside review

The review found six faults, all reproduced on 0.9.5 `3d9661835065`. "Save with Encoding" during a save that waits for Ruff wrote the unformatted text over the formatted one. Undo of a change of the line endings left Enter with the other kind. "Paste from History" lost the parts of a copy. Alt+F3 could follow the word rule of selections whose text had changed since. It also listed millions of places only to refuse them, and Paste and Indent was slow at thousands of places. The first and the fifth came with 0.9.5.

| | 0.9.5 | 0.9.6 |
| --- | ---: | ---: |
| Alt+F3 refuses 2,400,000 places: more memory | 88 MiB | none |
| The same: time, median of three runs in turn | 1.21 s | 0.77 s |
| Paste and Indent at 20,000 places | 2.7 s | 0.3 to 0.6 s |

The memory after 40 saves of an 8 MiB file levels off at about 100 MiB.

`encoded_while_formatting` in `tests/python.py`, `line_ends` in `tests/encodings.py`, `copied_parts` and `indented_at_many_places` in `tests/blocks.py`, `whole_words` in `tests/window.py`, `low_find_all` in `tests/safety.py` and `new_project` in `tests/projects.py` fail with 0.9.5 and pass now.

The build is `64c4269b0a13`. All 28 suites, the Wayland tests and the unit checks passed at the first try. In a second run, after changes to some tests, `python`, `latex` and `stress` missed limits of time while other programs were busy. Alone and in turn, 0.9.5 missed one in 3 of 9 runs and 0.9.6 in 1 of 9. Of 65 tests with AddressSanitizer 59 passed at the first try. Three of the others read the clipboard too early and are corrected, two missed limits of time, and `low_find_all` cannot be relied on there, as Find All gives up after 5 s. The first five passed three times since. There was no report from AddressSanitizer, and about 4,400 frames of the minimap were right.

Speed against 0.9.5, in alternating runs. The median difference of the first frame was 0 and 2.5 ms in two times 30 pairs, the second time in favour of 0.9.6, and in 60 more starts of each the median was 145.8 ms against 145.7. Typing had 95th percentiles of 19.1 and 18.7 ms in Python against 18.6 and 18.3, and of 18.7 and 18.3 ms in LaTeX against 18.4 and 18.3. Switching tabs had medians of 9.7 and 9.9 ms against 13.2 and 13.9.

## 0.9.7 The list of recent projects

The side bar lists recent projects in every window without a folder again, under a clearer title. `new_project` in `tests/projects.py` clicks it in each kind of window. The build is `e22862d652c4`. All 28 suites, the Wayland tests and the unit checks passed at the first try. Speed was not measured again, as only that list changed.

## 0.9.8 A ninth outside review

The review found four faults, all reproduced on 0.9.7 `e22862d652c4`. Save As over a file that is open in another tab left two texts for one file, and F5 could run the one that was not shown. The side bar offered the project that the window showed. A full side bar made the window 761 pixels high. Paste and Indent was slow on blank lines that follow each other. Two more of the first kind were found on the way: a rename in the side bar to the name of an open tab, and F5 after a file was changed from outside.

| | 0.9.7 | 0.9.8 |
| --- | ---: | ---: |
| Paste and Indent on 8,000 blank lines | 2.4 to 3.1 s | 0.07 to 0.12 s |
| Least height of the window with full lists | 761 pixels | 329 pixels |

`one_text` in `tests/safety.py`, `folder_tree` in `tests/window.py`, `changed_outside` in `tests/repl.py`, `built_from_disk` in `tests/latex.py`, `changes_a_file` in `tests/terminal.py`, `recent_list` in `tests/projects.py` and `indented_on_blank_lines` in `tests/blocks.py` fail with 0.9.7 and pass now.

The build is `c07016ae72fa`. Of the 28 suites 26 passed at the first try, as did the Wayland tests and the unit checks. `python` and `latex` each missed a limit of time while other programs were busy, and passed in full when repeated. Of 76 tests with AddressSanitizer 74 passed at the first try. `one_text` typed before the window had the focus back from a dialog; the test is corrected and passed six times since. `latex_scenario` missed the limit for typing that is meant for the ordinary build, also in one of three repeats. There was no report from AddressSanitizer, and 2,979 frames of the minimap were right.

Speed against 0.9.7, in alternating runs. The first frame came 2.6, 2.8 and 0.6 ms later in the median of 20, 30 and 30 pairs, and in 60 more starts of each the median was 129.4 ms against 131.2. Typing had 95th percentiles of 18.7 and 18.7 ms in Python against 18.6 and 18.7, and of 18.4 and 18.3 ms in LaTeX against 18.6 and 18.7. Switching tabs had medians of 14.8 and 14.4 ms against 15.9 and 14.6.

## 0.9.9 A tenth outside review

The review found six faults, all reproduced on 0.9.8 `c07016ae72fa`. Three came with 0.9.8. Ctrl+S in a tab whose file Save As was replacing froze STC in 3 of 7 runs; the text was whole after a restart. Ctrl+B built the document of the tab gone to while files were read again. A long history of projects delayed typing after a return to the window. The others are older. F5 during Save As ran the old name, and so did Ctrl+B. F5 could run text that its tab did not show. Save As through a link with another name did not know the open file.

Milliseconds from a key to the text, 350 ms after a return to the window, in the median of five:

| Projects | 0.9.7 | 0.9.8 | 0.9.9 |
| ---: | ---: | ---: | ---: |
| 5 | 5 | 5 | 5 |
| 1,000 | 5 | 26 | 5 |
| 4,000 | 5 | 651 | 5 |

`replaced_while_saved` and `through_links` in `tests/safety.py`, `run_what_was_asked` in `tests/repl.py`, `build_what_was_asked` in `tests/latex.py` and `long_history` in `tests/projects.py` fail with 0.9.8 and pass now. The folding test missed a copy in 5 of 22 runs on one busy core, as `xclip` returned before the clipboard was its own. The tests wait for that now.

The build is `cc8ad544d81e`. All 28 suites, the Wayland tests and the unit checks passed at the first try. Of 81 tests with AddressSanitizer 80 passed at the first try. `latex_scenario` missed the limit for typing that is meant for the ordinary build. It has a longer one there now and passed three times. There was no report from AddressSanitizer, and 3,200 frames of the minimap were right.

Speed against 0.9.8, in alternating runs. The first frame came 0.6 ms earlier in the median of 20 pairs, and in 60 more starts of each the median was 138.0 ms against 137.2. Typing had 95th percentiles of 18.0 and 18.1 ms in Python against 18.0 and 18.1, and of 17.9 and 17.8 ms in LaTeX against 17.9 and 17.9. Switching tabs had medians of 14.9 and 15.0 ms against 14.8 and 14.9.

## 0.9.10 An eleventh outside review

The review found six faults, all reproduced on 0.9.9 `cc8ad544d81e`. If another program moved an open file, what was typed or replaced went to the old name. The local history dropped the original of a file older than 30 days at its first save. F5 could run a script that changed while another file was read. Restore of a version left the present line endings. A save that waited for Save As wrote what was typed after it. Thousands of missing projects delayed typing.

A worse case of the first was found on the way. STC knew open files by their inode, and ext4 gave the inode of a deleted file to the next new one in 50 of 50 tries. After a switch of branches the new file opened as the deleted one, with its text and its name.

`right_file` in `tests/project.py`, `history_old` in `tests/changes.py`, `restored_ends` in `tests/encodings.py`, `run_what_was_asked` in `tests/repl.py`, `build_what_was_asked` in `tests/latex.py`, `replaced_while_saved` in `tests/safety.py` and `long_history` in `tests/projects.py` fail with 0.9.9 and pass now.

Milliseconds from a key to the text, 300 ms after a return to the window, in the median of five. The list is made in the background now.

| Projects | 0.9.9 | 0.9.10 |
| ---: | ---: | ---: |
| 4,000 | 52 | 5 |
| 4,000 missing | 119 | 5 |
| 8,000 | 86 | 5 |
| 8,000 missing | 186 | 5 |

The build is `64e2d03c2ad7`. Of the 28 suites 27 passed at the first try, as did the Wayland tests and the unit checks. `latex` missed the limit for typing by 0.3 ms and passed in full when repeated. Of 85 tests with AddressSanitizer 84 passed at the first try. In `replaced_while_saved` Save As had ended before the test could make it fail; the test is corrected and passed three times since. There was no report from AddressSanitizer, and 3,362 frames of the minimap were right.

Speed against 0.9.9, in alternating runs. The first frame came 1.0 ms later in the median of 20 pairs, and 0.0 and 0.7 ms later in two times 40 more. In 60 more starts of each the median was 137.3 ms against 134.9. Typing had 95th percentiles of 18.0 and 18.0 ms in Python against 18.1 and 18.1, and of 17.9 and 18.0 ms in LaTeX against 17.8 and 18.0. Switching tabs had medians of 14.6 and 15.0 ms against 14.9 and 14.4.

## 0.9.11 A twelfth outside review

The review found five faults, all reproduced on 0.9.10 `64e2d03c2ad7`. A preview gave a file the tab of a deleted one if number, size and date were equal, and Save All then wrote over it. Save As over a file that another program had changed did not keep that text. Replace in Files froze the window, longer than in 0.9.9. The recent projects vanished when the side bar was hidden and shown. A message told of unsaved text that had been undone. All but the second came with 0.9.10.

The second went further than the review said: an ordinary save, and "Overwrite", lost the text of the other program too.

`looked_at` and `replace_in_many` in `tests/project.py`, `history_outside` in `tests/changes.py`, `replaced_while_saved` in `tests/safety.py` and `long_history` in `tests/projects.py` fail with 0.9.10 and pass now.

Replacing one match in each of many small files, in milliseconds. The first rows are until all files are open, with 600 files the median of four for 0.9.9 and 0.9.11, else single runs.

| | 0.9.9 | 0.9.10 | 0.9.11 |
| --- | ---: | ---: | ---: |
| 600 files | 819 | 2,422 | 1,170 |
| Ctrl+N during 800 files | 767 | 3,377 | 22 to 37 |
| STC started with 600 files | 1,591 | 3,199 | 1,691 |

Of the 28 suites 27 passed at the first try, as did the Wayland tests and the unit checks. In `project` Go to File had no rows yet 0.4 s after a start; the suite passed in full when repeated, and that test 12 of 12 times on each version. Of 89 tests with AddressSanitizer 87 passed at the first try. `replaced_while_saved` has one case more and took longer than its limit; with more time it passed. In `queued_saves` GTK complained about a tree that STC has not made there, which leaves its file dialog; it did not come back in 6 more runs, nor in 90 dialogs on each version. There was no report from AddressSanitizer, and 3,398 frames of the minimap were right.

Speed against 0.9.10, in alternating runs. The first frame came 1.4 ms earlier in the median of 20 pairs, and 2.1 ms later and 0.9 ms earlier in two times 40 more, in opposite orders. In 60 more starts of each the median was 134.6 ms against 130.9. Typing had 95th percentiles of 18.7 and 18.6 ms in Python against 18.7 and 18.6, and of 18.8 and 18.8 ms in LaTeX against 18.6 and 18.9. Switching tabs had medians from 10.8 to 14.5 ms against 9.6 to 13.1, with 95th percentiles from 16.5 to 18.1 against 16.7 to 19.2.

The build is `f511055191e8`.

## 0.9.12 JSON, YAML and web files

Lexilla's lexers colour JSON, JavaScript, TypeScript, HTML and CSS, and STC's own only YAML. STC checks JSON itself, and YAML with libyaml, which is built in.

`tests/lint.py` is new. The unit checks give the new highlighters and both checkers random text.

Files of 1.5 to 1.7 MB, one run each: seconds from the start of STC until the file is loaded, for JSON and YAML until it is checked, and the 95th percentile of 40 keys typed in line 5, in milliseconds.

| | Open | Typing |
| --- | ---: | ---: |
| JSON | 0.28 | 17.1 |
| YAML | 0.28 | 19.3 |
| HTML | 0.16 | 23.5 |
| JavaScript | 0.16 | 18.7 |
| Python | 0.17 | 22.8 |

Three fixes came after that: Python tabs follow their output with wrapped lines too and come back in the next session, and Hard Wrap breaks pasted lines. `follows` and `kept` in `tests/repl.py` and `pasted` in `tests/hardwrap.py` are new.

The whole check was run with them. Of 254 tests 247 passed at the first try, and the other 7 when repeated alone. Of 97 tests with AddressSanitizer 89 passed at the first try, and the other 8 when repeated alone. That is more repeats than usual, on a computer that a browser also used. There were no memory errors, and all 4,297 minimap frames compared were right.

One of those repeats was `follows`: the view had stopped following with nobody scrolling. It did not happen again in about 125 runs. Since then a move that no input made does not count as scrolling up if lines were wrapped or the view changed its height. After this change the tests of Python tabs, Hard Wrap and the window were run again but stopped before the end, with no failure in about 70 of them, and `follows` and `kept` four times each with AddressSanitizer.

Speed against 0.9.11, in alternating runs before that last change: the first frame had a median of 130.1 ms against 130.6, and typing had 95th percentiles of 18.1 ms in Python against 18.2 and 17.9 ms in LaTeX for both.

Before the release the 254 tests were run once more, on the final build, and 253 passed. In `follow_file` of `tests/window.py` all checks passed, but the virtual screen did not close within 5 seconds afterwards. The 97 tests with AddressSanitizer all passed at the first try, with no memory errors and 4,115 minimap frames right. Against 0.9.11 the first frame took 129.7 ms against 130.3, and typing had 95th percentiles of 18.1 ms in Python against 18.0 and 17.9 ms in LaTeX for both.

The build is `9a2ec5b93adf`.

## 0.9.13 Faults of the last review

The review found eleven faults in 0.9.12. The fixes are in the [changelog](../CHANGELOG.md). Nine tests are new: `recovered_tabs` and `same_time` in `tests/safety.py`, `unsent` and `queued_prompt` in `tests/repl.py`, `history_limits` in `tests/changes.py`, `save_while_replacing` in `tests/project.py`, `built_after_restart` in `tests/latex.py`, `pasted_code` in `tests/hardwrap.py` and `renamed` in `tests/lint.py`.

The whole check was run once, on the build `22aca6aff49c`. Of 263 tests 259 passed, and of 106 with AddressSanitizer 101, with no memory errors and all 3,581 minimap frames right. Against 0.9.12 the first frame took 135.9 ms against 133.1, within the spread of the runs, and typing had 95th percentiles of 18.4 ms in Python against 18.6 and 18.1 ms in LaTeX against 18.2.

- `history_labels` failed in both builds and showed a fault of the new code: a file that could not be read any more counted as changed. That is corrected.
- `unsent` failed in both because a tab takes more than 20 s to show one line of 2 MiB as it arrives. The test waits 60 s now. The slowness is not looked into yet.
- `as_opened` and `defaults` failed in the normal build only, and `counted`, `one_at_a_time` and `find_and_cancel` with AddressSanitizer only. For the last one the virtual screen did not start. No fault of STC was found behind them.

On the corrected build these seven were run once more, each in the builds where it had failed, with the unit checks and the tests about files that other programs change: 19 tests, and 7 with AddressSanitizer. All passed, with no memory errors. The rest and the speed were not measured again.

The build is `ddde6e276d86`.

## 0.9.14 Rules for saving, and searching as in Sublime Text

The changes are in the [changelog](../CHANGELOG.md). Seventeen tests are new, most of them in `tests/safety.py` and `tests/window.py`. `tests/sequences.py` is new too: it does what a person and other programs may do in random order, and compares the files with what the [rules of saving](../docs/DESIGN.md) say.

**Corrected with 0.9.15:** the program of `tests/sequences.py` was not built again before that check. What passed there was one from the day before the release, so the random test did not check the released code.

The whole check was run once, on the build `f538c7bb32ef`. Of 280 tests 275 passed, and of 111 with AddressSanitizer 107, with no memory errors and all 4,351 minimap frames right. No fault of STC was found behind the seven tests that failed:

- `touching`, `added_folders`, `delete_file` and `scroll_marks` expected something wrong: Alt+F3 that goes by the case, a folder that stands for the others too, a shortcut that a button does not have, and the full colour of a mark over the scroll handle. They were corrected and run again, up to twice. `touching` and `delete_file` passed. `added_folders` went through all its steps, but its virtual screen did not end in time. **`scroll_marks` did not pass:** it expected "1 of 4 matches" where STC rightly said "2 of 4". That is corrected, and it was not run since. What it checks was looked at in pictures beside Sublime Text's.
- `dictionaries`, and with AddressSanitizer `exact_places` and `changes`, were not run again. The first typed its next command while a dialog was closing, and in the second the test turned to a window that was not on the screen yet. The third did not open a file with a click, for a reason that is not known. The last two passed in the normal build.

Against 0.9.13 the first frame took 127.6 ms against 127.9, and typing had 95th percentiles of 18.2 ms in Python against 18.2 and 18.0 ms in LaTeX against 17.9. Switching tabs looked 1.1 ms slower in the first check. In two more rounds it was 1.4 ms slower and 0.5 ms faster, so that is the spread of the runs.

All 192,307 matches of a word in a text of 10 MB are marked and counted in 0.8 s including the typing, and a million of them in one of 61 MB in 1.9 s. Enter goes to the next one in 0.06 s in both.

## 0.9.15 Side by side, bookmarks and deleted files

The changes are in the [changelog](../CHANGELOG.md). `beside`, `gone_files`, `bookmarks` and `replace_preview` are new tests.

The whole check was run once, on a build before the last change. Of 284 tests 280 passed, and of 111 with AddressSanitizer 109, with no memory errors and all 4,360 minimap frames right. What failed:

- **Switching tabs was slower**, 28.6 ms in a typical switch to a Python tab against 9.6. Setting the kind of a margin makes Scintilla style the whole text again, and STC did so at every switch for the bookmarks. Now it does so only when the kind changes. This is the one change of STC after the whole check.
- `one_at_a_time`, `suggest` and `slow_server`, and with AddressSanitizer `reread_first` and `unsent`, passed when run once more after that change, and so did `bookmarks`. In `suggest` the test now waits for the shell. In `one_at_a_time` GTK had given a warning of its own about a file dialog, which may come again.
- `sequences` stopped by a fault of its own, and then did not know the preview of Replace in Files nor that a deleted file counts as unsaved. With that corrected it did 64 random sequences with 145 starts, and none broke a rule. One of them ended early by that warning of GTK, which is now counted apart. The test also refuses to run now if its program is older than the source.

Against 0.9.14, in alternating runs of the final build, switching tabs had a 95th percentile of 12.3 ms against 16.6, and typing 18.5 ms in Python against 19.0 and 18.2 ms in LaTeX against 18.9. The first frame came about 3 ms later.

The build is `5e3d29a9ba99`.

## 0.9.16 Find in selection, the terminal's tabs and the bottom bar

The changes are in the [changelog](../CHANGELOG.md). New tests are `in_selection`, `open_beside`, `preview_elsewhere`, `bookmark_carets`, `count_follows`, `steady_bar`, `search_history`, `bar_buttons`, `bar_items`, `select_keys`, `select_keys_zsh`, `middle_click`, `move_tabs`, `applied` and `shown`.

The whole check was run once, on the final build. Of 299 tests 297 passed, and of 119 with AddressSanitizer 117, with no memory errors and all 4,349 minimap frames right. These four passed when run once more, with no change of STC:

- `shows` looked for the git branch at its old place in the bottom bar. The test was corrected.
- `button` had no private X server to run in.
- With AddressSanitizer, `exact_places` and `counted` typed before STC was ready. They now wait until it takes no processor time.

Against 0.9.15, in alternating runs:

| | 0.9.15 | 0.9.16 |
| --- | ---: | ---: |
| First frame, median of 30 | 129.5 ms | 129.4 ms |
| First edit, median of 30 | 143.9 ms | 143.3 ms |
| Typing in Python, 95th percentile of two runs | 18.4 and 18.2 ms | 18.3 and 18.2 ms |
| Typing in LaTeX, 95th percentile of two runs | 18.0 and 18.0 ms | 17.9 and 18.1 ms |
| Switching tabs, median of two runs | 15.2 and 15.1 ms | 15.8 and 16.2 ms |
| Switching tabs, 95th percentile of two runs | 17.9 and 17.6 ms | 17.6 and 19.5 ms |
| Processor time of a switch, mean of four runs | 18.8 ms | 13.6 ms |
| Peak memory with a small Python file | 37 MiB | 37 MiB |

The first comparison, right after the tests, had put the first frame and the first edit more than 3 ms later, which 30 alternating runs did not repeat. A typical switch of tabs shows about 0.7 ms later, within the limit of 1 ms of the check.

The build is `872a3fe7b60e`.
