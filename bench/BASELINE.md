# Milestone 0 · Sublime Text 4215 baseline

[Run the tests](RUN.md) · [STC targets](../docs/PERFORMANCE.md) · [Language-server comparison](README.md)

## Reference conditions

Measured on 20 December 2026 using elementary OS 8, Linux 7.0.0-44-generic, an Intel Core i7-3635QM with eight logical CPUs, 11.4 GiB of RAM and AC power. The system reported the performance profile and schedutil CPU governor. This is a working laptop with other desktop processes active. Per-suite load and available memory are in the raw logs.

The host used Pantheon on Wayland. Sublime ran in a **separate Xvfb display** (Ubuntu 21.1.12, 1280×800, 96 dpi, 1× scale) without a window manager or display scanout. Its default window measured 800×600. The editor used an isolated profile with DejaVu Sans Mono 11, built-in syntax highlighting, solid caret, software rendering, wrap off, code indexing off and no third-party plugins. Quick open still builds its file list.

The fixture manifest contains 50,062 records. SHA-256 is `28409ef8b5a18c6859643260fb190d98cf7022459da63bc3e37e163d0a25823f`. The generated paper built with latexmk and BibTeX. SyncTeX resolved line 2 of chapter 03 to page 4.

## Results

The seven completed suites recorded **4,600 timed actions** with no failed checks. Warmups, pixel-read calibration, idle monitoring and incomplete development attempts are separate. All launch and file-open numbers include a visible edit. Times below are milliseconds, using nearest-rank percentiles. With only 50 trials, p99 equals the maximum.

| Metric (ms) | n | p50 | p95 | p99 | Max |
| --- | ---: | ---: | ---: | ---: | ---: |
| Pixel capture alone | 1200 | 0.07 | 0.12 | 0.15 | 0.22 |
| Launch Python | 50 | 417.03 | 456.84 | 504.69 | 504.69 |
| Launch LaTeX | 50 | 379.50 | 436.52 | 453.25 | 453.25 |
| Longest polling gap per trial | 4600 | 1.89 | 4.69 | 8.85 | 45.50 |
| Open ASteCA module | 50 | 84.15 | 88.36 | 116.95 | 116.95 |
| Open EuroTeX article | 50 | 105.67 | 121.74 | 123.62 | 123.62 |
| Open 10 MiB Python | 50 | 4266.73 | 4682.35 | 4799.18 | 4799.18 |
| Open 10 MiB LaTeX | 50 | 2249.93 | 2464.43 | 2508.64 | 2508.64 |
| Quick open refinement | 100 | 18.80 | 24.82 | 25.33 | 25.51 |
| Tab switch | 100 | 13.20 | 24.37 | 25.13 | 26.34 |
| Tab switch under load | 100 | 11.04 | 29.24 | 52.30 | 190.64 |
| Python edit | 1000 | 16.20 | 19.03 | 20.65 | 24.90 |
| Python edit during ty | 1000 | 16.50 | 28.53 | 41.21 | 90.42 |
| LaTeX edit | 1000 | 16.22 | 19.07 | 20.56 | 24.66 |
| LaTeX edit during build | 1000 | 16.46 | 18.86 | 21.60 | 38.46 |

At 30 seconds idle, the editor accounted for **72.53 MiB** of proportional set size. Including the bundled plugin host brought the total to **100.01 MiB**. Over the next 60 seconds neither process registered an additional CPU tick. That is below measurement resolution.

The optional local-source runs used disposable copies of ASteCA’s synthetic module (73,381 bytes) and the installed EuroTeX 2005 examplep article (94,048 bytes). They show normal existing-process open costs for individual documents. They do not exercise project analysis.

Loaded trials ran 142 standalone ty 1.4.0 checks of eight small modules or 13 clean paper builds with latexmk 4.83. The switch-under-load row pools 50 switches for each workload. Full logs are available locally. Early calibration and process-discovery problems are recorded in excluded development runs. Use the [run instructions](RUN.md) to regenerate ignored data.

## How much precision to trust

Timings run through the first matching pixels captured on the private X server. They include scheduling and input injection. Launch adds window discovery, focus and process identity checks. These are useful external comparison endpoints. They exclude physical keyboard, native Wayland presentation and monitor delay. Keep the original STC key-event-to-paint budget separate.

The p95 cost of a text-region read was 0.12 ms. During idle typing, the p95 of the longest polling gap per action was 2.61 ms for each language. That rose to 8.15 ms during ty checks and 3.11 ms during LaTeX builds. The largest observed gap was 45.50 ms, so individual outliers can include observer delays. The 0.21 ms difference between idle and loaded LaTeX p95 is unresolved. Python showed a larger 9.50 ms increase, but the contribution from editor scheduling versus observer scheduling is unknown.

## Test scope

- A fresh process must show the requested file and then the injected edit. File-open trials include CLI invocation, text verification and the edit. Alternating Python and LaTeX order reduces sensitivity to gradual machine changes.
- Editing replaces one character at a fixed position by alternating insertion and deletion. Each observed state must match before another input is issued. This detects stalls while allowing the editor to catch up between events. The p99 alone cannot predict a user's experience during sustained queued input.
- The 50,000-file project test measures a warm Ctrl+P refinement, through matching visible rows. Each search has 20 matching filenames and the first hit was verified for both prefixes. Rendering all 20 rows at once was outside the visible window.
- The recovery description, 100 MiB text, 1 MiB line and 100-selection document are fixtures for later engine and safety tests. Native Wayland, cold reboot, scroll smoothness, complete session restoration, cancellation, mixed workloads and actual language integrations still require separate trials.

## Decision

**Proceed to the milestone 1 prototype.** Keep the 200 ms warm-launch and 300 ms large-file goals as stretch targets. Report both the first editable frame and the time until highlighting and end-of-file navigation are ready. The 10 MiB files have 437,647 Python lines and 456,682 LaTeX lines. A large-file shortcut that postpones all the work until the first scroll would conceal a delay.

Keep key handling independent of analysis. Compare normal and lower-priority background jobs with the exact same input schedule. Collect in-process frame timestamps alongside the external pixel probes to distinguish UI delays from capture delays. Use an additional native Wayland run before making a desktop responsiveness claim.
