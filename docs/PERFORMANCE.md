# Measuring STC against Sublime Text

[Overview](../README.md) · [Design](DESIGN.md)

**First benchmark question**

Can STC open a file, display a typed character and navigate a project as quickly as the current Sublime installation, including while tools compete for CPU and memory?

The [milestone 0 report](../bench/BASELINE.md) records the initial Sublime measurements. The [milestone 1 report](../bench/MILESTONE1.md) compares the first STC release build and the [milestone 2 report](../bench/MILESTONE2.md) the everyday editor. The [milestone 3 report](../bench/MILESTONE3.md) adds project navigation. See the [run instructions](../bench/RUN.md) for the harness and controls. All thresholds below are proposed acceptance criteria. Keep raw observations so the thresholds can be revised without losing the baseline.

## Reference setup

The planning environment runs elementary OS 8 on Wayland, Intel Core i7-3635QM with eight logical CPUs and about 11 GiB usable RAM. Sublime Text build 4215 is installed. Record the actual hardware, power mode, display refresh, resolution, scale, compositor, session backend for each editor, available memory and application versions again on test day.

- **Core comparison.** Run separate clean test profiles with equivalent fonts, visible panels, wrap, syntax highlighting and session behavior. Keep third-party tools off. Do not reset the user's real profile. For launches verify a new editor process actually starts and no existing window handles the request.
- **Daily comparison.** Use the same Python server and Ruff configuration in both editors to isolate editor overhead. Also compare STC with ty against the existing Sublime setup with Pyright, labeling it as a combined editor and server comparison. See the [standalone language-server benchmark](../bench/README.md). For LaTeX match the build and viewer settings. Record differences, plugin versions and indexing state. Run the same build or analysis workload during typing. Record application and child memory separately. The user's normal configured Sublime setup is a useful third comparison if available.
- **Build.** Use optimized release binaries with symbols, default allocator and tracing off for external runs. Record compiler options and dependency versions. Use a separate instrumented build to explain stalls.
- **Local checks already done.** GTK runtimes and G++ are present. CMake, pkg-config, Ninja, `pyright-langserver`, `ruff` and `texlab` were not found on the shell PATH during planning. Check for other installations before provisioning the development environment. Sublime-managed packages may have private executables.
- **TeX check already done.** A disposable test with latexmk 4.83, pdfLaTeX, a chapter in a path containing spaces and a BibTeX citation produced a bibliography, PDF and compressed SyncTeX map. The SyncTeX CLI mapped chapter line 2 to page 1. Okular is installed as a Flatpak. Viewer control, inverse sync and editor focus remain untested.

## Reproducible workloads

Run `python3 bench/fixtures.py` to create or verify the fixtures under `bench/fixtures/`. Use a deterministic generator with seed 42, numbered names and a manifest of sizes, line counts and checksums. Keep outputs under `bench/results/<date>/<build>/`. Use disposable copies for writes and exclude generated data and private paths from source control.

| Fixture | Contents | Exercise |
| --- | --- | --- |
| Small source pair | 100 KiB each of valid Python and LaTeX with accents, Greek symbols in comments and short lines | Launch, typing, undo and tab switch |
| Medium source pair | 10 MiB each, many functions or sections with distinct names | Open, jump to end, search, edit near start, scroll and save |
| Paper | Main file, 20 chapters, a directory containing spaces, 2,000 bibliography entries, cross-references, equations and long paragraphs | Wrap, citations, build, error navigation, PDF sync |
| Project | 50,000 searchable paths in 500 directories plus an ignored environment and generated output | First scan, incremental query, rename, search cancellation |
| Stress | 100 MiB text, one 1 MiB line, 100 matching identifiers, mixed line endings and emoji | Reduced mode, long-line handling, multi-edit, offset correctness |
| Restore | 30 previously open tabs, one active, two unsaved buffers and a missing file | Lazy restore and crash recovery |

Use fixed cursor positions, query prefixes and scroll distances. Include one real Python project and one real article locally after synthetic tests. Label these runs separately and do not bundle their contents.

## Define the stopwatch before timing

| Metric | Start and stop | Initial acceptance |
| --- | --- | --- |
| Warm launch | Start a fresh process with cached files. Stop when the requested text and an injected edit are visible in the focused buffer. | p95 ≤ 200 ms for each small source |
| Reused process open | Issue an open request in an existing process. Stop at the first editable view with correct requested content. Verify end-of-file navigation separately. | p95 ≤ 300 ms for 10 MiB |
| Typing | GTK key event receipt through the first painted frame containing that edit. Track the matching buffer revision. | p95 ≤ 20 ms, p99 ≤ 50 ms, idle and loaded |
| Tab switch | Command receipt through painted target text and restored caret. | p95 ≤ 20 ms for loaded tabs |
| Quick open | Query edit through painted top 20 matches for that query generation. Validate expected results. | p95 ≤ 30 ms on the warm 50,000-path index |
| Scroll | Frame intervals during continuous scrolling with styling enabled. | At least 95% within 1.5 display periods on normal files |
| Memory and idle | Sum Linux proportional set size from `/proc/<pid>/smaps_rollup` after 30 s idle. Sample CPU over the next 60 s with no input. | Core ≤ 80 MiB and < 1% of one logical CPU on a small file. Report complete process tree separately. |
| Stress and recovery | Attempt navigation, cancellation, save and reopen. Compare bytes and run undo checks. | No lost text, silent truncation or unresponsive cancel control. Record latency and peak memory. |

Also report first launch after reboot, existing-instance small-file open, first usable project result during a scan, session restore, time to first diagnostic, build duration and PDF refresh. Do not mix cold starts with warm starts. Never clear system-wide caches on the user's working machine.

## Collect fair evidence

1. **Measure both editors from outside.** Use the same repeatable input and capture harness in an isolated desktop session. For example, frame a high-speed camera on the display and a synchronized hardware input indicator. For launch, use a common launcher trigger. For input, match distinct characters to visible edits. For a lower-cost check, capture compositor frames with timestamped input in a test session. Record frame period, synchronization error and capture overhead. At 60 Hz a frame spans 16.7 ms. Report frame counts or ranges when resolution is too coarse to resolve differences.
2. **Instrument STC separately.** Record monotonic timestamps at command entry, document mutation, first matching draw and [GDK after-paint](https://docs.gtk.org/gdk3/class.FrameClock.html). This measures application work through painting. Display presentation and device input add latency. Compare external results only against external results. Never use launcher exit as a proxy for readiness.
3. **Repeat and alternate.** Run five warmups per configuration, then at least 50 independent launches or opens and 100 tab switches and queries per editor. Alternate editor order in blocks. For typing use at least 1,000 edits per condition in several sessions, including short bursts. Record dropped inputs, hangs and failed trials as failures. Use nearest-rank p50 and p95, plus p99 for typing. Keep cold runs separate and report individual observations for small samples.
4. **Create contention.** Repeat typing and switching during a project scan, project search, Python analysis and a full LaTeX build. Run one workload at a time first, then combine the most expensive pair. Include cancellation and a child process streaming large stderr output. Track the longest UI pause and peak process-tree memory.
5. **Diagnose before changing code.** Measure with styling, wrapping, language services and indexing disabled one at a time. Inspect slow frames and allocation profiles. Keep a speedup only after rerunning the identical fixture and verifying output and undo behavior.

## Release decision

- Milestone 1 must meet normal launch, typing, 10 MiB file open and memory targets for the implemented features. Use an in-process open action until CLI reuse exists and label the measurement accordingly. Test Ctrl+D with 100 carets and explicitly check input methods and primary selection on Wayland.
- For each external comparison record the STC and Sublime p95, absolute difference, ratio and measurement uncertainty. Investigate any repeatable slowdown exceeding both 10% and the timing uncertainty, even if STC meets the absolute budget. If uncertainty masks a difference, report it as unresolved. Repeat flagged runs in a fresh session.
- Subsequent milestones add their corresponding tests. Run correctness and a brief performance smoke test on every build. Use the reference laptop for release decisions. Investigate repeatable regressions over 10% against the last accepted STC build on that hardware.
- Release the beta when normal workloads meet their budgets, editing remains responsive under load, recovery tests pass and any remaining comparison deficits are documented. Do not claim parity for scenarios that were unmeasured or slower.

### Report template

Record build IDs, configuration, fixture manifest, display and power settings, timing method, uncertainty and raw sample location above the table. Use one row per workload and condition.

| Task and condition | Trials / failures | Sublime p50 / p95 | STC p50 / p95 | p95 difference / ratio | Verdict and follow-up |
| --- | --- | --- | --- | --- | --- |
| Small Python file, warm launch | — | — | — | — | Pending |
| Wrapped LaTeX, typing during build | — | — | — | — | Pending |

Attach typing p99, longest pause, memory breakdown, accessibility and input issues, and any correctness failures. End with a decision to proceed, profile a specific bottleneck, or test the alternate widget.
