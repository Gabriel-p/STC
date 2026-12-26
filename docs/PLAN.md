# The original plan

The goals and milestones STC was started with in December 2026, kept as they were written. All seven milestones are done; the reports linked below say how each went, and [the changelog](../CHANGELOG.md) what came after.

## What should feel familiar

A narrow, hideable project tree sits beside a tab strip and the editor. A single status line shows branch when available, caret position, indentation, encoding, language and active Python environment or TeX root. Search and build output share a collapsible bottom panel. Keep the editor focused when a task finishes. Support a distraction-free view and two independent views of the same document.

| Task | Intended interaction |
| --- | --- |
| Open a file or jump within it | Ctrl+P filters paths as you type. Support `file:42`, `@symbol` and `:42`. Preview without creating permanent tabs. Escape restores the previous view. |
| Discover commands | Ctrl+Shift+P searches the command registry and shows assigned keys. |
| Edit repetitions | Ctrl+D adds the next occurrence, Ctrl+K then Ctrl+D skips, Ctrl+Shift+L splits a selection into lines. One undo reverses one multi-caret edit. |
| Find and replace | Ctrl+F in a buffer, Ctrl+H to replace, Ctrl+Shift+F across a project. Preview project matches before applying changes. |
| Work in Python | Select the environment once. Run the file interactively, inspect variables, jump from a traceback, fix a warning and format on save. |
| Write a paper | Open a chapter, complete a citation, build the root, navigate an error and jump between the source and PDF without losing the editing position. |

For editing semantics, use the [Sublime multiple-selection guide](https://www.sublimetext.com/docs/multiple_selection_with_the_keyboard.html) as a behavioral reference. Implement the commands through STC's own configurable keymap.

## How fast is fast enough?

These are the initial STC targets. The milestone reports, most recently [milestone 6](../bench/MILESTONE6.md), give measured results for the implemented features. The [Sublime baseline](../bench/BASELINE.md) records timings on the reference laptop. Use the 95th percentile (p95) so occasional stalls count. The [benchmark protocol](PERFORMANCE.md) defines the workloads, endpoints and conditions for accepting a result.

| Interaction | Initial target |
| --- | ---: |
| Fresh process with warm filesystem cache to editable 100 KiB file | ≤ 200 ms |
| Key event received to painted edit, including during background work | ≤ 20 ms |
| Switch between already loaded tabs | ≤ 20 ms |
| Refine an indexed 50,000-path query and paint the top results | ≤ 30 ms |
| Open a 10 MiB source file in an existing process | ≤ 300 ms |
| Idle editor with one small file, excluding child processes | ≤ 80 MiB proportional set size |

A budget alone cannot establish parity. Measure user-visible operations in both editors, publish the differences and investigate any repeatable deficit. Report language-server resources separately and together with the editor.

## Implementation order

Use **C++20, GTK 3, Scintilla and Lexilla** for the first prototype. This gives us a native Linux shell and an existing text engine with multiple selections. The biggest unknowns are long-line layout, wrapping and input responsiveness on Wayland. Test those before committing to the stack. See the [architecture and workflow decisions](DESIGN.md).

Milestone 0 provides the benchmark harness. Each subsequent milestone should leave a runnable build and a benchmark report. Estimates assume one experienced developer working full time. They cover a personal Linux beta, including tests, with no engine replacement.

| Milestone | Effort | Deliverable and exit test |
| --- | ---: | --- |
| 0 · Baseline | 2–3 days | [Sublime 4215 measurements](../bench/BASELINE.md), deterministic fixtures and [repeatable external tests](../bench/RUN.md). |
| 1 · Engine decision | 4–7 days | [One-view release build, input checks, measurements and engine decision](../bench/MILESTONE1.md). |
| 2 · Everyday editing | 2–3 weeks | [Tabs, splits, commands, keymaps, settings, indentation, local search, safe saves, recovery and session restore](../bench/MILESTONE2.md). Kill the app during save and recover an unsaved buffer. |
| 3 · Project navigation | 1–2 weeks | [CLI reuse, project tree, Ctrl+P, recent files, project search and preview](../bench/MILESTONE3.md). Navigate a 50,000-file tree while indexing and cancelling searches. |
| 4 · Python | 2–3 weeks | [Shared language client, ty by default, optional Pyright, Ruff, interpreter selection, interactive runs and traceback links](../bench/MILESTONE4.md). Pass the Python scenario in DESIGN.md with a slow server and with tools absent. |
| 5 · LaTeX | 2–3 weeks | [Root detection, latexmk, logs, citations, labels, spellcheck and PDF sync](../bench/MILESTONE5.md). TexLab came with 0.8.7, as an optional server. Pass the multi-file scenario including a deliberately broken chapter. |
| 6 · Personal beta | 1–2 weeks | [Installer with rollback, restart into updates, crash reports, recovery and update tests, documented configuration and every benchmark under load](../bench/MILESTONE6.md). Use STC for a week on disposable copies before trusting primary work: see [BETA.md](BETA.md). |

**Planning range is roughly 9–15 developer-weeks.** Re-estimate after milestone 1. Delay arbitrary plugin execution, Sublime package compatibility, a debugger UI, notebooks, an embedded PDF renderer and other operating systems. The minimap came in 0.6.1, after the beta's first use, and had to fit the same typing and memory budgets; see [bench/MILESTONE6.md](../bench/MILESTONE6.md#061-window-changes).

## First build checklist

1. Verify the [baseline fixtures](../bench/RUN.md) and record any changes in the reference system. Keep benchmark data under this project and private work out of reports.
2. Prepare a reproducible release build with debug symbols. Pin compatible Scintilla and Lexilla sources. Start with a single GTK window, one document and timing probes. No project scan or language server is needed to run it.
3. Exercise normal files, a huge line, wrapped prose, 100 selections, accented text, dead keys, clipboard and primary selection. Verify save/reopen byte equality on unchanged inputs.
4. Compare with Sublime, then repeat with styling and wrapping individually disabled to locate costs. If normal typing or startup misses its budget, profile the slowest frames and retest one focused fix. If the widget remains the bottleneck, run the same small harness with GTK 4 and GtkSourceView 5 before building more UI.
5. Record the decision, measured limitations and next estimate in a short milestone report. Proceed only when normal editing is responsive and the stress cases have a usable fallback.
