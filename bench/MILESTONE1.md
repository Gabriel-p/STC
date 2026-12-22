# Milestone 1 · Testing the editor engine

[Launch and shortcuts](../README.md) · [Run instructions](RUN.md) · [Sublime baseline](BASELINE.md)

**Keep Scintilla for the next prototype.** On a quiet system, warm launches reached a visible edit in 166 ms at p95, about 2.8 times faster than Sublime and within the 200 ms target. The two dense 10 MiB sources reached a visible edit within 240 ms at p95, against 2.5–4.7 seconds for Sublime. External typing p95 was 1.1–9.4 ms lower than Sublime in all four conditions, and the internal 20 ms p95 budget was met. Input latency under load is the area to keep measuring as the editor grows. These results cover a one-view editor with fewer features than Sublime.

## External measurements

Measured on 20 December 2026 on the milestone 0 laptop. Same elementary OS desktop, performance profile, private Xvfb geometry, DejaVu Sans Mono 11, display scale and fixture manifest. STC binary SHA-256 begins `3deace45ae38`. Built with GCC 13.3, CMake 3.28.3, Ninja 1.11.1 and RelWithDebInfo (-O2, -g, NDEBUG). GTK runtime 3.24.41. Scintilla 5.7.0 and three Lexilla 5.6.0 lexers are statically linked. The [build script](../build.sh) pins archive hashes.

The STC logs and Sublime logs are local generated outputs. Each editor ran in a separate milestone, so the comparison is sequential. The table uses uninstrumented runs, in milliseconds. A negative difference means STC took less time. Both editors must display the requested text and an injected change for a launch or open to count.

| Operation | n per editor | STC p50 | STC p95 | Sublime p50 | Sublime p95 | p95 Δ | STC / Sublime p95 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Launch Python | 50 | 156.09 | 165.88 | 417.03 | 456.84 | -290.95 | 0.36 |
| Launch LaTeX | 50 | 152.05 | 159.43 | 379.50 | 436.52 | -277.09 | 0.37 |
| Open 10 MiB Python | 50 | 223.24 | 235.54 | 4266.73 | 4682.35 | -4446.81 | 0.05 |
| Open 10 MiB LaTeX | 50 | 216.52 | 236.24 | 2249.93 | 2464.43 | -2228.18 | 0.10 |
| Open ASteCA module | 50 | 70.88 | 85.97 | 84.15 | 88.36 | -2.40 | 0.97 |
| Python edit | 1000 | 16.50 | 17.94 | 16.20 | 19.03 | -1.10 | 0.94 |
| LaTeX edit | 1000 | 16.52 | 17.75 | 16.22 | 19.07 | -1.32 | 0.93 |
| Python during ty | 1000 | 16.41 | 19.14 | 16.50 | 28.53 | -9.38 | 0.67 |
| LaTeX during build | 1000 | 16.71 | 17.66 | 16.46 | 18.86 | -1.20 | 0.94 |

Launch and 10 MiB rows come from the quiet repeat (`113955-launch`, `114026-open`, starting load average 1.7–2.0). The first final-build launch run started at load average 5.1, right after the traced suites, and measured 208.08 ms (Python) and 189.54 ms (LaTeX) at p95. Its 10 MiB opens measured 287.20 ms and 275.93 ms. Both runs are kept in the log folder. The remaining rows come from that same loaded suite.

The earlier build `dd594be6ee4d` launched in 143 ms at p95. Alternating launch runs of both builds later the same morning gave 165–185 ms for the old build and 160–165 ms for the final build. Both builds took about 25 ms from first text to the visible edit, against 10 ms in the earlier run. The difference therefore reflects machine state between sessions, not the frame-tick change.

The separate EuroTeX trial used a UTF-8 conversion of the installed ISO-8859-2 article after the original failed STC's UTF-8 check. STC took 70.84 ms at p50 and 123.88 ms at p95 for the converted 94,101 bytes. The 94,048-byte original is untouched. This result is excluded from the paired table. No private document contents are included in the logs. The search and tab-switch baselines have no STC equivalents yet.

### Idle cost

After one edit and undo, a 30-second settle period and a 60-second observation, the STC process registered no additional CPU tick (0.25 s cumulative before and after) and held **22.82 MiB** of proportional set size. That confirms the post-edit frame timer stops. Sublime measured 72.5 MiB for the editor and 100 MiB including its plugin host. STC has no plugin host or language server yet, so the comparison will narrow.

## Latency and sampling

XTest input through the first matching visible pixels includes test overhead. Text-region capture alone was 0.18 ms at STC p95. The longest poll gap per trial reached 2.94 ms at p95 across the final editing, loaded and local runs, with an 18.07 ms maximum under contention. Differences of 1–2 ms are close to polling and scheduling variation, so the idle rows show parity rather than a clear advantage. The 9 ms gain during ty is larger than that noise. The STC p99 was 18.47 ms for Python, 18.30 ms for LaTeX, 22.11 ms during ty and 18.06 ms during builds. One LaTeX idle edit reached 33.91 ms, which the internal trace did not reproduce.

### Internal typing budget

The prototype met the **20 ms p95 and 50 ms p99** targets from key receipt to GDK after-paint. These were dedicated instrumented sessions with the same private display, four sessions of 250 measured edits per condition and six warmups per session. The internal endpoint requires both a text modification and a Scintilla paint. Every session produced one matched measurement per edit.

| Condition | Original p95 | Final p95 | Final p99 | Final maximum |
| --- | ---: | ---: | ---: | ---: |
| Python | 20.46 ms | 17.08 ms | 17.79 ms | 19.04 ms |
| LaTeX | 19.47 ms | 17.31 ms | 17.87 ms | 18.78 ms |
| Python during ty | 20.46 ms | 19.31 ms | 22.66 ms | 35.59 ms |
| LaTeX during builds | 20.43 ms | 17.00 ms | 17.71 ms | 18.94 ms |

In the earlier build, 60 of 62 slow idle Python edits were the second key after a pause. The fix requests GTK frame ticks for 100 ms after a modification without forcing redraws. This keeps frame scheduling active through short pauses. In the repeat, no idle edits exceeded 20 ms. At high CPU load 34 of 1,000 Python edits still exceeded 20 ms, only one in the second slot. Retest different burst patterns and native presentation before generalizing.

Startup profiling put much of the cost in showing GTK's first window. In early development samples, reducing the available font set substantially shortened this phase. The shipped change keeps full font coverage, initializes Fontconfig alongside GTK and reuses one UI font weight and size. Warm first-frame traces fell from about 190 ms to about 95 ms before counting the first edit. Final launch results above include the edit.

An independent 100-edit check per mode on the first long prose paragraph measured 18.48 ms p95 with styling, 18.03 ms with styling off, 19.18 ms with wrap and 18.36 ms with wrap and styling off on the final build. The earlier build gave 18.00–18.16 ms in all four modes. Run-to-run variation is as large as the differences, so disabling either feature brought no clear advantage on this input.

## Correctness and limits

- [Editor checks](../tests/editor.py) exercise actual XTest input. They cover grouped undo and redo across 100 selections, clipboard and primary selection, an international dead key, wrapping and page navigation. Copy checks cover UTF-8 BOM, accents, emoji, combining characters, mixed line endings and empty files. Each copy is reopened, saved again and compared byte for byte. Existing output names are refused. Failed opens preserve the previous document.
- [Wayland smoke test](../tests/wayland.py) ran a GTK client with no X display variable on Weston 13's nested Wayland backend. Two Ctrl+D selections were replaced together and the saved bytes verified. This tests native GTK Wayland input. Physical monitor latency and full desktop IME behavior remain unmeasured.
- [Stress checks](../tests/stress.py) reached the end, returned to the start, edited, undid and saved byte-identical copies of both 10 MiB documents and 100 MiB of text. Single-run jumps showed changed viewport pixels after about 31–33 ms. The 100 MiB first frame took 1.6–1.8 seconds across runs. The 1 MiB single-line file entered a read-only preview and rejected edits and saves.
- A BibTeX field caused the upstream character helper to recurse on ASCII input. CMake qualifies the library function in a generated copy of that lexer. The original archive is unchanged. The 2,000-entry bibliography opened and round-tripped after the fix.
- The prototype has no recovery journal, tab switching, workspace index or live language server. Saves serialize the current buffer in memory and write a new file on a worker. A failed write can leave a partial new file. Blocking further opens while a read is in progress and copying the full buffer at save time are constraints to address in milestone 2.

## Next estimate

Allow 2–3 developer-weeks for milestone 2, retaining the original range. Start with document identity, save transactions and crash recovery before adding tabs and splits. Recheck latency under build load after each feature. Keep the alternative widget experiment conditional on evidence of a persistent engine bottleneck.
