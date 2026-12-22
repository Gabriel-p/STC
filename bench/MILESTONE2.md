# Milestone 2 · Everyday editing

[Launch and shortcuts](../README.md) · [Run instructions](RUN.md) · [Milestone 1](MILESTONE1.md) · [Sublime baseline](BASELINE.md)

**The exit test passes, and the extra features cost no measured speed.** STC was killed with SIGKILL at eight points of a 110 MiB save. Every time, the file held exactly the old or the new bytes, and the next launch either recovered the unsaved text and saved it or found the save already complete. STC 0.2 adds tabs, two columns, a command palette, configurable keys and settings, Python auto-indent, find and replace, atomic saves, a recovery journal, hot exit and session restore. Launch and typing stayed at milestone 1 levels. 10 MiB opens became about 40% faster after a fix to Scintilla's accessibility code. **Tab switching misses its target.** It now has a cached view per recent tab, and its p95 of 23.5 ms is even with Sublime's 24.4 ms but above the 20 ms budget. Its median of 20.2 ms is 7 ms slower than Sublime's.

## External measurements

Measured on 20 December 2026 on the reference laptop, with the milestone 0 private Xvfb display, DejaVu Sans Mono 11 and fixture manifest. STC binary SHA-256 begins `8a4ec9619948`. Built with GCC 13.3 as RelWithDebInfo against GTK 3.24.41, Scintilla 5.7.0 with [one local patch](../patches/scintilla-accessible-count.patch) and three Lexilla 5.6.0 lexers. The suite started at load average 0.8.

The driver now matches Sublime's profile: hot exit and remembered sessions are off, and each launch starts with an empty state folder. The reused-process open closes the tab with Ctrl+W after each trial, like the Sublime run. A negative difference means STC took less time. Times are in milliseconds. The logs are local generated outputs.

| Operation | n | STC p50 | STC p95 | Sublime p50 | Sublime p95 | p95 Δ | STC / Sublime p95 | Milestone 1 STC p95 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Launch Python | 50 | 148.85 | 160.76 | 417.03 | 456.84 | -296.08 | 0.35 | 165.88 |
| Launch LaTeX | 50 | 151.12 | 156.31 | 379.50 | 436.52 | -280.21 | 0.36 | 159.43 |
| Open 10 MiB Python | 50 | 136.81 | 147.14 | 4266.73 | 4682.35 | -4535.21 | 0.03 | 235.54 |
| Open 10 MiB LaTeX | 50 | 134.88 | 140.27 | 2249.93 | 2464.43 | -2324.16 | 0.06 | 236.24 |
| Open ASteCA module | 50 | 81.14 | 85.98 | 84.15 | 88.36 | -2.38 | 0.97 | 85.97 |
| Python edit | 1000 | 16.27 | 17.44 | 16.20 | 19.03 | -1.59 | 0.92 | 17.94 |
| LaTeX edit | 1000 | 16.23 | 17.46 | 16.22 | 19.07 | -1.61 | 0.92 | 17.75 |
| Python during ty | 1000 | 16.44 | 19.52 | 16.50 | 28.53 | -9.01 | 0.68 | 19.14 |
| LaTeX during build | 1000 | 16.70 | 17.82 | 16.46 | 18.86 | -1.04 | 0.94 | 17.66 |
| Switch from Python tab | 50 | 20.15 | 23.56 | 13.64 | 24.70 | -1.14 | 0.95 | — |
| Switch from LaTeX tab | 50 | 20.10 | 23.22 | 12.51 | 23.76 | -0.54 | 0.98 | — |

Typing p99 was 18.07 ms (Python), 18.28 ms (LaTeX), 21.71 ms during ty and 18.72 ms during builds. Capture took 0.20 ms at p95. The longest poll gap per trial was 3.81 ms at p95, so differences of 1–2 ms are within the measurement noise. The UTF-8 copy of the EuroTeX article opened in 79.35 ms at p50 and 84.73 ms at p95. Sublime opened the original ISO-8859-2 file, so that pair stays out of the table.

### Idle cost

After one edit and undo, a 30-second settle period and a 60-second observation, STC used no CPU and held **25.33 MiB** of proportional set size, against 22.82 MiB in milestone 1. This build adds the journal thread, the command registry and more interface code. The 2.5 MiB difference was not broken down further. Sublime measured 72.5 MiB for its editor process.

## Why opens got faster, and switching stayed slow

Profiling the tab switch showed that GTK Scintilla's accessibility layer counted every character of the outgoing and incoming documents on each `SCI_SETDOCPOINTER` whenever the view had keyboard focus, stepping one character at a time. That cost 5 ms per switch between the 100 KiB sources and grew with document size. The local patch counts UTF-8 lead bytes on both sides of the gap instead. Opening a 10 MiB file in a running editor fell from 236 ms to 140–147 ms at p95, and the 100 MiB stress file's first frame from 1.6–1.8 s to 0.81 s. A quick run with this milestone's driver just before the patch still measured about 228 ms at p50, so the driver's new Ctrl+W step is not the cause.

With that fixed, an internal trace of a switch spent under 1 ms in STC's own code, about 3.5 ms in GTK's layout and style phase before the view draws, 8–12 ms in Scintilla's draw handler and 2–3 ms drawing the rest of the window. A typing repaint takes about 1.5 ms in the same handler. Re-laying out every visible line looked like the cause, so each group now keeps up to eight views in a `GtkStack` and shows a recent tab's view as it was. That moved the switch median from 21.2 ms to 20.2 ms. The draw stayed at 8–12 ms with warm layouts, so the remaining cost is rasterizing a full view in software on the X server. Turning off Scintilla's line buffering and enlarging its position cache made no measurable difference. The views are kept because they also preserve multiple selections and exact scroll positions. Measuring native Wayland presentation, where GTK draws into client memory, is the next step before rewriting drawing.

### Internal typing budget

Instrumented sessions met the **20 ms p95 and 50 ms p99** targets from key receipt to GDK after-paint, with every edit matched to a paint.

| Condition | p50 | p95 | p99 | Maximum |
| --- | ---: | ---: | ---: | ---: |
| Python | 15.62 ms | 16.93 ms | 17.61 ms | 18.91 ms |
| LaTeX | 15.63 ms | 16.84 ms | 17.61 ms | 18.34 ms |
| Python during ty | 15.90 ms | 19.00 ms | 20.77 ms | 23.39 ms |
| LaTeX during builds | 16.47 ms | 17.31 ms | 18.14 ms | 20.31 ms |

An independent 100-edit check on wrapped prose measured 18.18 ms p95 with styling, 18.34 ms without, 17.12 ms with wrap and 17.47 ms with wrap and no styling.

## Recovery and sessions

The [workflow test](../tests/workflow.py) drives these through real key presses:

- **Kill during save.** The edit is typed at the end of a 110 MiB file, STC waits for the first journal checkpoint, more text is typed, and Ctrl+S starts the save. A SIGKILL then follows after 0–2 s. Kills at 0, 0.05 and 0.15 s left the old file and a temporary file. In the first case STC was still waiting for the journal before writing, and in the other two it was writing. Each relaunch recovered the edit, removed the temporary file on the next save and wrote exactly the expected bytes. Kills from 0.3 s on found the new file, and the relaunch reported no conflict and left no journal behind. A save always waits until every journaled edit is on disk first.
- **Hot exit and restore.** 30 Python files plus an unsaved untitled buffer were open at Ctrl+Q, which asked nothing. One file was deleted before the relaunch, which reported one missing file, restored the untitled text as unsaved and painted its first frame 117 ms after process start. The other tabs load when selected.
- **Crash with a stale session.** The session file is written two seconds after a change, so after a crash it can list a file as clean while the journal holds later edits. The first kill test exposed this: the file reopened from disk and the recovered text appeared in a second tab. A session entry now claims an unclaimed journal for the same path.
- **Already saved.** If STC dies after the rename but before clearing the journal, the recovered text matches the disk. The next launch compares the two on a worker and marks the buffer saved.
- **Unit checks** in [unit.cpp](../tests/unit.cpp) cover journal replay with torn, corrupt and out-of-range records, 2,000 scattered edits through the gap buffer, the crash-adopt-recover cycle, indentation detection and every save outcome. Save outcomes include conflicts, Save As over an existing name, hard links, symlinks, permissions, a read-only folder and cleanup of abandoned temporary files that are old enough and unlocked.

## Correctness checks

- [Editor checks](../tests/editor.py) save in place. Every fixture, including BOM, CRLF, emoji, combining characters, an empty file and the bibliography, is saved unchanged, compared byte for byte, reopened and saved again. They also cover 100-selection edits with undo and redo, clipboard and primary selection, a dead key, wrapping, the read-only preview, a conflict prompt answered with Cancel and then Overwrite, a hard-link prompt, saving through a symlink with mode 0751 preserved, a binary file and a missing folder that fail to open, and a missing file that opens as a new one.
- The workflow test also covers replace all, Python auto-indent with a per-language tab width, dedent after `return`, Ctrl+4 comments, a rebound save chord with plain Ctrl+S unbound, two columns, moving a tab between groups and reopening a closed tab. Its view-cache case cycles ten tabs past the eight-view limit twice, keeps two selections across a switch, edits one buffer from two groups and reverts a file while a hidden view still holds the old text.
- [Stress](../tests/stress.py), [Wayland](../tests/wayland.py) and [frame](../tests/frames.py) checks from milestone 1 pass with in-place saves of fresh copies.

## Limits

- Saves do not copy extended attributes or ACLs. A temporary file left by a killed save stays until the same file is saved again.
- Edits reach the journal within a second, so a crash can lose the last second of typing unless a save had started. The first unsaved edit of a buffer copies its whole text into a checkpoint on the main thread. That stall was not measured for the 100 MiB file. The journal does not keep undo history.
- External changes are detected when the window regains focus and at save time, not by file watching. A clean buffer whose file changed is not reloaded automatically yet.
- A syntax chosen from the palette is not kept in the session. Only UTF-8 is supported.
- Tab switching misses the 20 ms budget as described above.

## Next estimate

Keep 1–2 developer-weeks for milestone 3. First measure tab switching and typing under native Wayland on the real desktop. Then build the project tree, Ctrl+P over a 50,000-path index and project search on the existing worker threads. Add file watching for open buffers there too.
