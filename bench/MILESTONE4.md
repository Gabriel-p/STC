# Milestone 4 · Python

[Launch and shortcuts](../README.md) · [Run instructions](RUN.md) · [Milestone 3](MILESTONE3.md) · [Sublime baseline](BASELINE.md)

**The exit test passes.** The DESIGN.md Python scenario runs end to end with ty 1.4.0 and Ruff 0.17.8:
- A project holds two virtual environments that each provide one package. Switching the interpreter switches which import ty resolves.
- Ruff formats the file, `breakpoint()` is inserted, and F5 runs it.
- An object is inspected from pdb, a busy loop is interrupted, a traceback is followed from the palette and by a click in the terminal.
- ty is killed with SIGKILL. Editing, saving and the interactive prompt keep working, and ty comes back on its own.

With every server message delayed by 1.5 s, an emoji typed before a diagnostic leaves only the newest diagnostics, at the right place. Format on save times out to an unformatted save, and a late edit is refused. With neither tool installed, editing, saving and running work, and the status bar says what is missing.

STC 0.4 adds a shared language client, ty by default with optional Pyright, Ruff, interpreter selection, a terminal panel for interactive runs, and traceback links. **With ty and Ruff running, typing stays at 17.6 ms p95 and launch at 163 ms p95, the same as without them.** Getting there took three changes, described below. Idle, ty and Ruff add 64 MiB in their own processes and no CPU.

## External measurements

Measured on 20 December 2026 on the reference laptop with the milestone 0 private Xvfb display, DejaVu Sans Mono 11 and the fixture manifest. The STC binary's SHA-256 begins `172a50ae3d12`. Built with GCC 13.3 as RelWithDebInfo against GTK 3.24.41, Scintilla 5.7.0 with [two local patches](../patches/) and three Lexilla 5.6.0 lexers. The runs started at load averages of 0.6–2.0. The T3 Code host application was using about 80% of one CPU throughout.

"With tools" runs use the new `--python-tools` option, which gives STC ty 1.4.0 and Ruff 0.17.8 and turns off automatic completion. Without it neither tool is found and the Python features stay off. Times are in milliseconds. A negative difference means STC took less time. The Sublime columns are the [milestone 0 baseline](BASELINE.md). The logs are local generated outputs.

| Operation | n | STC p50 | STC p95 | With tools p50 | With tools p95 | Sublime p95 | p95 Δ | Milestone 3 p95 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Launch Python | 50 | 155.30 | 161.89 | 154.79 | 162.92 | 456.84 | -294.95 | 158.49 |
| Launch LaTeX | 50 | 149.28 | 156.22 | 148.98 | 156.94 | 436.52 | -280.30 | 155.36 |
| Open 10 MiB Python | 50 | 135.56 | 150.83 | — | — | 4682.35 | -4531.52 | 144.11 |
| Open 10 MiB LaTeX | 50 | 128.95 | 137.84 | — | — | 2464.43 | -2326.59 | 142.38 |
| Quick open refinement | 100 | 10.61 | 11.98 | — | — | 24.82 | -12.84 | 11.97 |
| Python edit | 1000 | 16.29 | 17.46 | 16.27 | 17.61 | 19.03 | -1.57 | 17.19 |
| LaTeX edit | 1000 | 16.68 | 17.32 | 16.48 | 17.44 | 19.07 | -1.75 | 17.26 |
| Python during ty check | 1000 | 16.49 | 19.20 | — | — | 28.53 | -9.33 | 18.81 |
| LaTeX during build | 1000 | 16.74 | 17.93 | — | — | 18.86 | -0.93 | 17.79 |
| Tab switch | 100 | 13.30 | 14.90 | 13.25 | 15.50 | 24.37 | -9.47 | 14.80 |

The p95 Δ column compares STC without tools with Sublime. "Python during ty check" is the milestone 1 load test: an external `ty check` runs on a source tree while STC types. It is not STC's own language server. The milestone 3 column is from a different session. **Comparisons between builds are only reliable within one session.** In alternating runs of this build and the milestone 2 binary, which milestone 3 matched, LaTeX launch and file opening were the same. Python launch was 2–3 ms later at p50 (153.7 vs 151.6 and 155.5 vs 152.1 ms) and the same at p95 (160.9 vs 161.5 and 164.0 vs 161.0 ms). STC's own time from process start to its first frame was 106.9 ms against 108.2 ms, so the 2–3 ms come after the first frame and were not traced. One LaTeX launch trial took exactly 200.0 ms. Trials of 199.7–200.0 ms also appear in milestone 2 and 3 logs, so this is an older measurement artifact.

### Idle cost

After one edit and undo, a 30-second settle period and a 60-second observation, no process used any CPU. Without tools STC held **28.17 MiB** PSS and 21.79 MiB private memory, against 28.39 and 21.86 MiB for the build earlier in the day and 27.85 and 21.50 MiB for milestone 3's last build. With tools:

| Process | PSS | Private |
| --- | ---: | ---: |
| STC | 29.79 MiB | 23.34 MiB |
| ty server | 45.01 MiB | 44.98 MiB |
| Ruff server | 18.59 MiB | 18.56 MiB |
| All three | 93.40 MiB | 86.89 MiB |

STC's extra 1.6 MiB with the servers running was not broken down. Sublime's baseline was 72.5 MiB without any language server.

## Internal timings

Instrumented sessions met the **20 ms p95 and 50 ms p99** typing targets from key receipt to GDK after-paint, with every edit matched to a paint.

| Condition | p50 | p95 | p99 | Maximum |
| --- | ---: | ---: | ---: | ---: |
| Python | 15.61 ms | 16.67 ms | 17.41 ms | 17.61 ms |
| LaTeX | 16.03 ms | 16.65 ms | 17.49 ms | 18.12 ms |
| Python, ty and Ruff running | 15.58 ms | 16.97 ms | 17.96 ms | 19.62 ms |
| LaTeX, ty and Ruff started | 15.82 ms | 17.10 ms | 17.68 ms | 18.53 ms |

## Three costs found by the benchmarks

The first complete benchmark run of this milestone showed three regressions. Each was located with the trace and with alternating runs against the milestone 2 binary.

- **Every launch was 8–12 ms slower.** Call tips used the text font one size smaller. Scintilla loads every style's font during the first paint, so this added a Pango font load to every launch, Python or not. The time from attaching the document to the first frame went from 13 ms to 25 ms. Call tips now use the text size.
- **Python typing p95 rose from 17.5 to 24 ms with the servers running,** with about 12% of keys above 20 ms in every part of every session. Each publication of diagnostics redrew the underlines, the margin marks and the status counts between keystrokes. Without that redraw, p95 was 19.6 ms. New marks are now drawn once typing has paused for 300 ms. Changes also go to the servers 80 ms after the last edit, and at least every 400 ms while typing continues, instead of after every key. Requests send pending changes first, so positions stay exact.
- **Python launch with the servers was 24 ms slower** (179 against 155 ms p50). The servers started right after STC's first frame, and their start-up loaded the CPUs while the display server was still drawing that frame. They now start 200 ms after the first frame.

## Workflow and correctness checks

The [Python test](../tests/python.py) drives real key presses on a private display, mostly against a [fake language server](../tests/fake_lsp.py) whose replies and timing it controls:

- **Sync and offsets** runs twice, with UTF-16 and with UTF-8 positions. It types an emoji and an accent in front of a diagnostic, then inserts a Tab, joins lines, deletes a line, undoes, accepts a completion and types an emoji. After each group of edits the server's copy of the document must equal the file byte for byte, and each diagnostic must cover its `TODO`. Hover positions are checked in both encodings. Formatting removes trailing spaces through the server's edits, and an Organize Imports edit carrying the current document version is applied.
- **Slow server** delays every server message by 1.5 s. An emoji is typed before a diagnostic. Saving with format on save waits 1 s, saves the unformatted text and says so. 2.5 s later the late reply has changed nothing. Only the newest diagnostics are shown, at the shifted position. Text typed during a save stays unsaved, and an edit computed for older text is refused with a message. Over 47 keys, STC's own frame time stayed at 3.2 ms p95 and the slowest key took 19.4 ms.
- **Server crash** uses a server that always exits. STC restarts it with backoff, gives up after five exits with a message, and editing and saving continue.
- **Tools absent** runs with neither tool on PATH. The status bar shows "ty missing" and "Ruff missing". Go to Definition explains that ty is missing, and editing, saving and F5 work.
- **Project trust** places a `ruff` in the project's `.venv/bin` that records when it runs. Opening a file does not run it. Choosing the interpreter does, the choice persists across launches, and "Stop trusting this project" stops it again.
- **Python scenario** is the exit test with the real tools, described at the top. Breakpoint, inspection, interrupt, traceback and restart all happen in one interactive process. Interrupting `spin()` after `breakpoint()` stops in pdb at the loop's line, because pdb installs its own Ctrl+C handler. The test leaves pdb and calls `fail()` at the normal prompt.
- **Unit checks** in [unit.cpp](../tests/unit.cpp) add the JSON reader and writer, including surrogate pairs, an unpaired surrogate, control characters, malformed input and nesting depth. They also cover UTF-16 counting and file URIs.
- The [editor](../tests/editor.py), [stress](../tests/stress.py), [Wayland](../tests/wayland.py), [frame](../tests/frames.py), [workflow](../tests/workflow.py) and [project](../tests/project.py) checks pass. Every test that starts STC now fails if GTK printed a critical warning. This check found status updates touching destroyed widgets at quit, which is fixed.

Two STC bugs were found and fixed while writing these tests:
- When F5 replaced a running program, the old program's exit note could appear after the next run's header. VTE processes fed text later, so the note landed after the reset and pushed the traceback down two rows.
- An Organize Imports or quick-fix reply that arrived after more typing would have been applied at stale positions.

## Limits

- Pyright is supported through the same client but untested, because it is not installed on the reference system. Rename, signature help, workspace symbols and semantic highlighting are not implemented. Go to Symbol still uses the milestone 3 index.
- Each project root gets one type checker and one Ruff server, with the root as the only workspace folder.
- There is no debugger UI. Breakpoints are `breakpoint()` calls and inspection happens in pdb in the terminal. Once pdb has been entered, Ctrl+C stops in pdb instead of raising `KeyboardInterrupt`.
- The terminal panel needs the VTE 2.91 runtime library. There is one terminal, and a new run replaces the running one.
- New diagnostics appear 300 ms after typing pauses. The first completion list of a session costs about 78 ms to show, because GTK creates its window. Automatic completion was off in the benchmark runs.
- Tools inside a project folder run only after its interpreter is chosen. Until then Pyright is not given an interpreter inside the project.
- Python launch is 2–3 ms later at p50 than milestone 2, after STC's first frame. Benchmarks ran under Xvfb only; the Wayland timings were not repeated for this milestone.

## Next estimate

Keep 2–3 developer-weeks for milestone 5: TeX root detection, latexmk, logs, citations, labels, spellcheck, TexLab and PDF sync. The language client, terminal and test harness from this milestone carry over to TexLab.
