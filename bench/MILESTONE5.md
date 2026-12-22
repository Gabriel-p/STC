# Milestone 5 · LaTeX

[Launch and shortcuts](../README.md) · [Run instructions](RUN.md) · [Milestone 4](MILESTONE4.md) · [Sublime baseline](BASELINE.md)

**The exit test passes.** The DESIGN.md LaTeX scenario runs end to end with the real latexmk 4.83, pdfLaTeX, BibTeX and `synctex`:
- STC starts in `source files/chapter 01.tex` and finds `main.tex` from its `\input`.
- A misspelling is fixed from Ctrl+. suggestions, and a citation is completed from `refs.bib`.
- Ctrl+B builds. The deliberate `\textbff` typo appears in the build panel and as a mark on the text, which shows the message when the pointer rests on it. A double-click in the panel selects it; it is fixed, and the rebuild is clean.
- Forward search reaches a stand-in for Flatpak Okular with the right line, and a real `synctex view` confirms the line maps into the PDF. Inverse search goes back through the request file and opens the line.
- An edit marks the PDF stale. A rebuild is cancelled while typing, and latexmk's whole process group is gone.

The other cases from the scenario pass too: missing latexmk, a missing engine, biblatex without Biber, two documents sharing a chapter, a cycle of `% !TEX root` comments, and a bibliography pass that fails after a good build.

STC 0.5 adds main-document detection, latexmk builds with a parsed log, a build panel, SyncTeX in both directions, citation, label and environment completion with snippets, go to definition, and spelling through Enchant. **Typing, launch and file opening stay level with 0.4.** The benchmarks found two costs on the way: a status bar relayout after the first frame, and a scan of whole 10 MiB files. Both are described below. With a LaTeX file open, idle memory is 3.5 MiB higher because of the spelling dictionary. Idle CPU stays at zero.

## External measurements

Measured on 21 December 2026 on the reference laptop with the milestone 0 private Xvfb display, DejaVu Sans Mono 11 and the fixture manifest. The STC binary's SHA-256 begins `6dd3e40cec4b`. The 0.4 binary (`172a50ae3d12`) was run in alternation with it in the same session. Built with GCC 13.3 as RelWithDebInfo against GTK 3.24.41, Scintilla 5.7.0 with [two local patches](../patches/) and three Lexilla 5.6.0 lexers. Load averages were 1.2–3.5, higher than for milestone 4. Typing p95 in this session was about 0.5 ms higher for both builds than the day before. The logs are local generated outputs.

Times are in milliseconds. Launch pools two alternating runs per build (n = 100). The Sublime column is the [milestone 0 baseline](BASELINE.md).

| Operation | n | 0.5 p50 | 0.5 p95 | 0.4 p50 | 0.4 p95 | Sublime p95 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Launch Python | 100 | 156.06 | 163.24 | 155.03 | 165.11 | 456.84 |
| Launch LaTeX | 100 | 151.34 | 163.47 | 151.49 | 163.16 | 436.52 |
| Open 10 MiB Python | 50 | 132.98 | 142.82 | 135.88 | 147.57 | 4682.35 |
| Open 10 MiB LaTeX | 50 | 130.16 | 137.20 | 126.22 | 135.91 | 2464.43 |
| Quick open refinement | 100 | 8.83 | 11.60 | — | — | 24.82 |
| Python edit | 1000 | 16.47 | 18.09 | 16.35 | 18.05 | 19.03 |
| LaTeX edit | 1000 | 16.41 | 18.21 | 16.34 | 17.83 | 19.07 |
| Python during ty check | 1000 | 16.48 | 19.23 | 16.43 | 20.06 | 28.53 |
| LaTeX during build | 1000 | 16.73 | 17.70 | 16.73 | 17.90 | 18.86 |
| Tab switch | 100 | 14.50 | 17.43 | 13.78 | 16.50 | 24.37 |

"Python during ty check" and "LaTeX during build" are the milestone 1 load tests. An external `ty check` or latexmk build runs while STC types; it is not STC's own build. The LaTeX edit p95 difference (0.4 ms) is within this session's spread. With the previous candidate the evening before, at lower load, it was 17.49 against 17.50 ms, and tab switching was 15.78 against 15.71 ms. With ty and Ruff given to STC (`--python-tools`), Python typing was 18.07 ms p95, LaTeX typing 18.06 ms and tab switching 15.28 ms.

LaTeX launches above 165 ms occurred in 9 of 300 trials of 0.5 builds and 7 of 350 trials of 0.4 over the two sessions. The slowest were 237 ms for 0.5 and 197 ms for 0.4. The tail could not be told apart from noise.

### Idle cost

After one edit and undo, a 30-second settle period and a 60-second observation, no process used any CPU.

| File open | 0.5 PSS | 0.5 private | 0.4 PSS |
| --- | ---: | ---: | ---: |
| small.py | 23.34 MiB | 19.57 MiB | — |
| small.tex | 26.34 MiB | 22.58 MiB | 22.84 MiB |
| small.py, ty and Ruff running (STC only) | 24.62 MiB | 20.85 MiB | — |

The 3.5 MiB is Enchant with the Hunspell en_US dictionary, loaded when a LaTeX file is first checked. The evening before, with a Python file, 0.5 held 28.12 MiB against 28.17 MiB for 0.4. All absolute values were about 5 MiB lower this morning for both builds; the cause was not found.

## Internal timings

From the traced benchmark run and the LaTeX tests:

| Step | Time |
| --- | ---: |
| Typing, key to after-paint, LaTeX, p50 / p95 / p99 | 15.69 / 17.63 / 18.34 ms |
| Typing, key to after-paint, Python, p50 / p95 / p99 | 15.68 / 17.49 / 18.31 ms |
| Typing in the LaTeX scenario, including a background build, p95 / max | 16.7 / 17.8 ms |
| Loading Enchant and the en_US dictionary, once per language | about 5.5 ms |
| Spelling the visible lines after a pause | 0.2–0.4 ms |
| Citation completion list | 0.7–0.9 ms |
| Scenario build with a TeX error (stops before BibTeX) | 0.9 s |
| Full build with BibTeX, small document | 2.3 s |

Spelling runs in slices of at most 6 ms, 400 ms after typing pauses, and only on visible lines that changed.

## Two costs found by the benchmarks

- **LaTeX launch was about 3 ms later at p50** in four alternating pairs against 0.4. Experiments ruled out spelling. The cause was the status bar: showing the main document's name laid the status bar out again right after the first frame, which delayed the first text. The LaTeX status now waits until 200 ms after the first frame, as the Python servers do. Afterwards LaTeX launch was 149.7 and 148.2 ms p50 against 149.7 and 150.5 ms for 0.4.
- **Opening the 10 MiB LaTeX file was slow in about a quarter of the trials**: 183–194 ms instead of about 130 ms, a p95 of 190 against 143 ms. Finding the main document copied the whole buffer and scanned all of it on the main thread. One scan of that file takes 31 ms. When the idle callback ran before the next paint, the paint waited. The lookup now reads the first 64 KiB, where `% !TEX root` and `\documentclass` belong. The full file is scanned only when the rest contains `\documentclass`. In alternating runs, p95 was 138.7 and 137.7 ms against 137.5 ms for 0.4, with no slow trials. In the stress test, memory with that file open fell from 49.6 to 36.6 MiB PSS. The Python file in the same test fell by 4.8 MiB between those runs, so about 8 MiB comes from the fix: the whole-file copy is gone.

## Workflow and correctness checks

[`tests/latex.py`](../tests/latex.py) drives real key presses on a private display with the real TeX tools:

- **latex_scenario** is the exit test described at the top. The viewer is a stand-in `flatpak` command in a private home, so the user's Okular and its settings are never touched. The cancel step uses a latexmk wrapper that waits, and it checks that the wrapper's whole process group has ended.
- **missing_tools** runs without latexmk, with `% !TEX program = xelatex` and no XeLaTeX, and with biblatex but no Biber. Each case names what is missing. latexmk's absence shows in the status bar and opens the panel without taking the keyboard, and the Biber case is reported as a problem on the document.
- **ambiguous_roots** asks once between two documents that include the same chapter and remembers the answer. It reports a cycle of `% !TEX root` comments. It finds a `\documentclass` placed after 100 KiB of comments, and the main document of a long chapter from its root comment.
- **failed_bibliography** breaks a `.bib` entry after a good build. It checks the BibTeX error with its file and line, the note that the PDF came from a failed build, and F4 into the `.bib` file, where the mark appears.
- **snippets_and_navigation** fills a figure snippet with Tab and checks the exact text. It follows F12 from a citation to its entry and adds a word to the personal dictionary.
- **Unit checks** in [unit.cpp](../tests/unit.cpp) cover includes with spaces, root and program comments, bibliographies and the biblatex backend. They also cover `.bib` parsing and real TeX and BibTeX logs in [fixtures](../tests/fixtures/tex/): a runaway argument, undefined references and citations, a clean log and a broken `.blg`. They test the prose-word rules for spelling, Enchant itself, and process groups with output batching and termination.
- The [editor](../tests/editor.py), [stress](../tests/stress.py), [Wayland](../tests/wayland.py), [frame](../tests/frames.py), [workflow](../tests/workflow.py), [project](../tests/project.py) and [Python](../tests/python.py) checks pass on the final binary.

STC bugs found and fixed while writing these tests:
- A warning listed before the error took the panel's first line, so the scenario's double-click went to the wrong problem. Problems are now sorted errors first.
- Build times showed as "0,8 s" under a Spanish locale. They now always use a decimal point.
- The build panel's editor was referenced twice, which printed GTK adjustment criticals at quit.
- F4 after a build skipped the first problem.
- Spelling and the "PDF stale" status could miss their first update when they were scheduled before the first frame or before the first edit.

## Limits

- **TexLab is not integrated.** The milestone plan named it. STC's own index provides completion of citations, labels and environments and go to definition without a server. TexLab is not installed on the reference system, so it could not be tested. The language client from milestone 4 can take it on.
- Real Okular was not run by the tests, to keep away from the user's Okular state. Forward search was checked through a stand-in that records its arguments, and inverse search by running the command STC gives as Okular would. Zathura and `viewer_command` are implemented but untested. Evince is not supported, because its forward search needs D-Bus.
- Biber and biblatex are not installed here. Their detection is tested; a Biber build and `.blg` from Biber are not.
- BibTeX fails on `\include` of a file whose name has spaces; this is a TeX limitation. `\input` of such a file works, and the scenario uses it.
- Not yet: completion of file names and packages, rename of labels, BibTeX warnings placed on their entries. Spelling was tested with en_US only.
- A `\documentclass` past the first 64 KiB of a file costs a full scan when the main document is looked up. A long chapter without a root comment is read whole when a nearby document's include graph is followed.
- Benchmarks ran under Xvfb only.

## Next estimate

Keep 1–2 developer-weeks for milestone 6, the personal beta: package a local build, test updates and recovery, document the configuration and repeat every benchmark under load. TexLab support, if wanted, adds about 3–4 days on top, mostly for tests.
