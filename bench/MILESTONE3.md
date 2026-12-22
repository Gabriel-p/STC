# Milestone 3 · Project navigation

[Launch and shortcuts](../README.md) · [Run instructions](RUN.md) · [Milestone 2](MILESTONE2.md) · [Sublime baseline](BASELINE.md)

**The exit test passes.** STC opened the 50,000-file fixture with its scan slowed to about five seconds. Before the index completed, Go to File answered from the partial index, typing stayed at 17.3 ms p95, and a folder was opened and two files previewed from the side bar. A second test superseded one project search with another, typed in a file while it ran and cancelled it from the command palette after 10,883 of 50,001 files. Typing stayed at 17.2 ms p95 during the search. STC 0.3 adds a project side bar, a background index, Go to File with `name:line`, `@symbol` and `:line`, preview tabs, recent folders, Find in Files with replace, and folder opening through the running instance. **Quick open refines a query in 12.0 ms at p95, against Sublime's 24.8 ms.** Launch, opening and typing stayed at milestone 2 levels. Idle memory is unchanged within its run-to-run noise. Tab switching missed its 20 ms budget in the main run, as in milestone 2. A Scintilla patch added after this report caches shaped text and brings it to 14.8 ms p95; see [the addendum](#addendum-wayland-and-tab-switching).

## External measurements

Measured on 20 December 2026 on the reference laptop, with the milestone 0 private Xvfb display, DejaVu Sans Mono 11 and fixture manifest. STC binary SHA-256 begins `bc57c75f441c`. Built with GCC 13.3 as RelWithDebInfo against GTK 3.24.41, Scintilla 5.7.0 with [one local patch](../patches/scintilla-accessible-count.patch) and three Lexilla 5.6.0 lexers. The suite started at load average 1.1, right after the test suites.

The driver and profile are unchanged from milestone 2. The new `search` task repeats Sublime's quick-open run step for step: it types `probe` in the 50,000-file project, then alternates `q` and `z` with Backspace and times each refinement to the first matching pixels of the result rows. Both top hits were opened and verified. A negative difference means STC took less time. Times are in milliseconds. The logs are local generated outputs.

| Operation | n | STC p50 | STC p95 | Sublime p50 | Sublime p95 | p95 Δ | STC / Sublime p95 | Milestone 2 STC p95 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Launch Python | 50 | 149.65 | 158.49 | 417.03 | 456.84 | -298.35 | 0.35 | 160.76 |
| Launch LaTeX | 50 | 149.70 | 155.36 | 379.50 | 436.52 | -281.16 | 0.36 | 156.31 |
| Open 10 MiB Python | 50 | 135.44 | 144.11 | 4266.73 | 4682.35 | -4538.24 | 0.03 | 147.14 |
| Open 10 MiB LaTeX | 50 | 133.89 | 142.38 | 2249.93 | 2464.43 | -2322.05 | 0.06 | 140.27 |
| Open ASteCA module | 50 | 81.44 | 85.36 | 84.15 | 88.36 | -3.00 | 0.97 | 85.98 |
| Quick open refinement | 100 | 10.00 | 11.97 | 18.80 | 24.82 | -12.85 | 0.48 | — |
| Python edit | 1000 | 16.50 | 17.19 | 16.20 | 19.03 | -1.84 | 0.90 | 17.44 |
| LaTeX edit | 1000 | 16.65 | 17.26 | 16.22 | 19.07 | -1.81 | 0.91 | 17.46 |
| Python during ty | 1000 | 16.45 | 18.81 | 16.50 | 28.53 | -9.72 | 0.66 | 19.52 |
| LaTeX during build | 1000 | 16.75 | 17.79 | 16.46 | 18.86 | -1.07 | 0.94 | 17.82 |
| Tab switch | 100 | 19.19 | 23.18 | 13.20 | 24.37 | -1.19 | 0.95 | 23.22–23.56 |

Typing p99 was 17.92 ms (Python), 17.94 ms (LaTeX), 20.98 ms during ty and 18.44 ms during builds. Capture took 0.15 ms at p95. The longest poll gap per trial was 3.93 ms at p95, so differences of 1–2 ms are within the measurement noise. The tab-switch row pools the Python and LaTeX switches, which milestone 2 reported separately. The UTF-8 copy of the EuroTeX article opened in 80.37 ms at p50 and 85.17 ms at p95.

### Idle cost

After one edit and undo, a 30-second settle period and a 60-second observation, STC used no CPU and held **28.99 MiB** of proportional set size in the suite run, against 25.33 MiB for milestone 2 and 72.5 MiB for Sublime. **This difference is run-to-run noise, not a regression.** A milestone 2 build was rebuilt from a snapshot of its sources and measured alternately with this build. Over three runs it held 25.13, 25.18 and 27.59 MiB, and this build held 25.38, 27.85 and 27.76 MiB. The same binary lands about 2.5 MiB apart from run to run, so a difference under 1 MiB cannot be resolved with a few runs. The idle run opens one small file and no folder, so none of the project code runs. The idle record now also stores private memory, pages that no other process maps: 19.3–21.4 MiB for both builds. About 11 MiB of the PSS is the Mesa GL stack that GTK loads on X11, shared with other processes on the desktop. The source of the 2.5 MiB step was not traced.

## Internal timings

Instrumented sessions met the **20 ms p95 and 50 ms p99** typing targets from key receipt to GDK after-paint, with every edit matched to a paint.

| Condition | p50 | p95 | p99 | Maximum |
| --- | ---: | ---: | ---: | ---: |
| Python | 16.04 ms | 16.58 ms | 17.24 ms | 18.04 ms |
| LaTeX | 16.05 ms | 16.59 ms | 17.40 ms | 18.73 ms |
| Python during ty | 15.96 ms | 18.61 ms | 20.25 ms | 21.56 ms |
| LaTeX during builds | 16.48 ms | 17.50 ms | 18.19 ms | 18.57 ms |

In the traced quick-open run, the index of 50,001 files completed in 247 ms. The 222 palette updates took 5.52 ms at p50, 20.90 ms at p95 and 33.80 ms at most, from key receipt to after-paint. Those updates cover opening the palette, each refinement and each Backspace. Refinements that keep the list at its full height paint in about 5 ms. Updates that resize the list repaint the editor text that was under it and take about 20 ms. The exit test measured 30.1 ms p95 over 12 palette updates, most of which open the palette.

## Why the palette got faster

The first working palette took 40–90 ms to open and 30–70 ms to update over the 50,000-path index, although ranking took under 8 ms. Profiling the frames found four costs:

- **Rows.** A `GtkListBox` with 50 rows of labels spent 25–55 ms in layout whenever the results changed. The palette now draws its rows itself and lays out only the dozen visible ones.
- **Whole-window redraws.** Showing or hiding a direct child of a `GtkOverlay` makes GTK redraw the entire window, including a full Scintilla repaint of about 13 ms. The palette now sits in a holder box that stays visible.
- **Repainting under the palette.** GTK does not know the palette is opaque, so each palette redraw also repainted the editor text beneath it, 8 ms for about 17 lines. On X11 the palette now has a native window. Updates that keep its size no longer touch the editor.
- **Ranking an empty query.** Opening Go to File scored all 50,000 paths with an empty pattern, 6–8 ms. It now keeps the shortest paths in a bounded heap without scoring.

The editor also keeps its focused look while the palette has focus, because Scintilla repaints the whole view when its focus changes. Go to Symbol had a separate problem: a 100 KiB file took 100 ms because GLib checked the whole text for valid UTF-8 again at every match. Compiling the pattern with `G_REGEX_OPTIMIZE` (PCRE2's JIT) brought it under 1 ms.

The traces also showed GDK's X11 frame clock waiting on an X server reply every frame. With no window manager on the private display, GDK keeps querying for one, and the reply has to wait until Xvfb finishes drawing the previous frame. That wait is part of every Xvfb measurement in these reports, for both editors.

## Workflow and correctness checks

The [project test](../tests/project.py) drives real key presses on a private display:

- **Navigate while indexing** is the exit test, described above. After the index completes it also checks the top hits for `probez` and `probeq`, Escape back to the original file, `probeq:2`, that ignored files are not offered, Go to Symbol, and that moving from one side bar preview to the next loads the first file only once.
- **Find and cancel** is described above. A full search of the 50,000 files without the slowdown found 50,000 matches in 50,000 files in 294–304 ms when the test ran alone, and in 514–528 ms after the other project tests in the same display session. F4 then opened the first result, and text typed into that buffer without saving was found by the next search.
- **Ignore rules and tree** builds a project with a nested `.gitignore` negation, a `.git` folder, TeX output, a PDF, a symlink loop and a symlinked duplicate of a folder. It checks the index holds exactly the five expected files, that the tree hides excluded entries, that a file created outside STC reaches the tree and Go to File, and that a folder and a `file:line` passed to the CLI go to the running window.
- **Replace with recheck** searches three files, changes one match before replacing, and checks that two matches are replaced, the changed one is reported as skipped and an unrelated file is untouched.
- **Unit checks** in [unit.cpp](../tests/unit.cpp) cover glob matching, `.gitignore` semantics, `.git/info/exclude`, the `[files]` pattern lists, the index's symlink handling, fuzzy ranking and refinement, and search with case folding, whole words, regex replacements, CRLF, a BOM, a NUL-byte binary, unsaved text, the match cap, cancellation and the Where filter.
- The [editor](../tests/editor.py), [stress](../tests/stress.py), [Wayland](../tests/wayland.py), [frame](../tests/frames.py) and [workflow](../tests/workflow.py) checks from earlier milestones pass. No GTK warnings appear at quit, including with the palette open or a search running.

## Addendum: Wayland and tab switching

Before milestone 4, the palette and tab switching were timed under Wayland, and the cost of a tab switch was traced. The Wayland runs used a nested Weston 13 compositor (kiosk shell, pixman renderer) inside the private X display, not the user's desktop session. GTK ran as a native Wayland client. The trace lines now carry a `frame=` field: the time from the start of the frame that showed the change to its after-paint. The difference from the full time is the wait for a frame, which on Wayland is the compositor's frame callback.

Internal times in milliseconds, 100 edits, 50 Ctrl+Tab switches between two small files with a 50,000-file project open, 10 palette opens and 43 refinements, each from key receipt to GDK after-paint:

| Interaction | X11 p50 | X11 p95 | Wayland p50 | Wayland p95 |
| --- | ---: | ---: | ---: | ---: |
| Typing | 10.0 | 17.8 | 14.0 | 21.2 |
| Typing, inside the frame | 2.0 | 2.2 | 5.2 | 5.7 |
| Tab switch, before the patch | 13.7–14.1 | 20.7–21.6 | 15.8–16.1 | 24.3–24.4 |
| Tab switch, with the patch | 11.0–11.1 | 12.3–12.5 | 12.7–13.1 | 14.8–15.4 |
| Tab switch inside the frame, with the patch | 9.7–9.8 | 11.1 | 11.1–11.7 | 13.5–14.2 |
| Open Go to File | 14.0 | 20.6 | 14.7 | 28.0 |
| Refine a query | 5.3 | 6.0 | 10.0 | 11.5 |

Ranges give two runs of each build, alternated. Typing waits for the next frame on both servers. Under Wayland the frame itself takes 3 ms longer, about 15% of it in GDK clearing a fresh shared-memory buffer. The palette has no native window under Wayland, so each refinement repaints the editor text beneath it and takes twice as long as on X11, still well inside the 30 ms budget. The real desktop compositor was not measured.

**Shaped-text cache.** About 60% of a tab-switch frame was Scintilla drawing text, most of it in Pango. GTK Scintilla creates a Pango context for each paint and itemizes and shapes every text run again, so redrawing the same lines costs the same as drawing new ones. A [second local patch](../patches/scintilla-shaped-text-cache.patch) keeps up to 2048 shaped runs of at most 256 bytes, keyed by font and text, on a Pango context of its own. That context copies the font map, resolution, base direction, language and font options of the painting context and is cleared when any of them changes. A first version updated the context for each Cairo target and gained little, because Pango then laid out every cached run again. `STC_NO_SHAPED_CACHE=1` turns the cache off. The editor test now renders a file mixing accents, Greek, CJK, Arabic, Hebrew, emoji, combining marks, a ligature and tabs with and without the cache and requires identical pixels. A pristine Scintilla build differs from both in 46,117 bytes of the same capture, so the comparison detects rendering changes. Paging through the 10 MiB Python fixture fills the cache and adds 2.2 MiB of private memory: 46.5 MiB against 44.3 MiB without it.

With the patch, the whole suite was run again (binary `c91f726aec33`). Every test passed. The external tab switch fell from 23.18 ms to **14.80 ms at p95** (13.17 ms p50), inside the 20 ms budget. The other external rows stayed within noise of the main run: launch 161.09 and 159.79 ms p95, opening 10 MiB 143.27 and 144.03 ms, quick-open refinement 12.27 ms, typing 17.54, 17.41, 18.86 during ty and 17.80 ms during builds. Idle memory was 27.85 MiB PSS and 21.50 MiB private. The logs are local generated outputs.

## Limits

- The native palette window is X11-only. Under Wayland each palette redraw still repaints the editor text beneath it, which doubles refinement time to about 11 ms p95. On X11 the palette has no drop shadow.
- Opening the palette, and results that change its height, still repaint the editor text under it: about 20–35 ms in Xvfb.
- Find in Files searches with STC's own threads instead of `rg`. It stops at 100,000 matches and clips displayed lines to 300 bytes. A regex match that spans lines is listed on its first line. Replace leaves the changed files unsaved.
- The tree watches only expanded folders. Other changes reach the index through rescans on focus, after saves and after watched changes. Open buffers are still checked for external changes only on focus and at save time.
- The index stops at two million files. Only one folder can be open per window.
- Idle memory varies by about 2.5 MiB between runs of the same build. The Wayland timings come from a nested compositor, not the desktop session.

## Next estimate

Keep 2–3 developer-weeks for milestone 4: the shared language client with ty as the default Python server, Ruff, interpreter selection and the terminal panel. Repeat the Wayland timings on the desktop session when one is available.
