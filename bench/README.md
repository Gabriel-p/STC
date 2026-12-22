# Python language-server comparison

For editor measurements see the [milestone 0 report](BASELINE.md) and [run instructions](RUN.md).

**Recommendation for STC.** Start with [ty server](https://docs.astral.sh/ty/editors/) for type diagnostics, navigation and completion. Keep Ruff for linting and formatting. Start them after the first editable frame, use [open-file diagnostics](https://docs.astral.sh/ty/reference/editor-settings/#diagnosticmode) by default and offer explicit workspace checking. Allow a project to select Pyright instead when it needs identical diagnostics to CI. Run one Python type server at a time.

[Migration guidance](https://docs.astral.sh/ty/coming-from-mypy-or-pyright/) covers rule differences. Before adopting ty for a specific project, check environment discovery, diagnostics, definitions, auto-imports and renaming across files. Test corrections inside function bodies and completion during active analysis. The small experiment here only checked one kind of edit and one completion target.

## Local experiment

Measured on 2026-12-20 with ty 1.4.0 and Pyright 1.1.414 running directly on Node 22.23.2. Both used the ASteCA virtual environment with Python 3.14.4 and NumPy 2.5.5. The client requested open-file checks with standard Pyright checking and ty's default rules. Both negotiated incremental sync. The benchmark does not launch STC or Sublime.

| Response | Samples per server | ty median | Pyright median |
| --- | ---: | ---: | ---: |
| First diagnostic | 4 | 340.9 ms | 9572.8 ms |
| Updated diagnostic | 12 | 49.2 ms | 3637.6 ms |
| NumPy completion | 12 | 17.1 ms | 319.2 ms |

The [driver](python_lsp.py) starts fresh processes in alternating order and uses LSP over stdio. It opens the 1,530-line ASteCA synthetic module with in-memory additions. No edits reach the source file on disk. It measures wall time including server scheduling, protocol traffic and client decoding.

- First diagnostic starts before spawning the server and ends when the expected invalid assignment is reported on the correct line.
- Each edit adds or removes a blank line immediately above the error. Timing ends when the assignment diagnostic moves to the expected line.
- After each update the client requests completion on a NumPy array at the end of the prefix `.me` and requires `mean` among the returned labels. The same query repeats, so later responses may benefit from caches.

These are local server response times. Key-to-paint latency, completion quality beyond the one expected item and full-project diagnostic coverage remain unmeasured. The workload favors incremental reuse and the two rule sets differ. Treat ratios as specific to this test.

## Reproduction

From STC, run `python3 bench/python_lsp.py /path/to/asteca 4` with Node on PATH and ty plus the PyPI Pyright distribution in the Linux project's Python 3.14 virtual environment. The driver prints one JSON object per process. The [observations](python_lsp.jsonl) use milliseconds. Pool each metric by server and take the median. Source SHA-256 was `25e69260098ec3cd6bf89b032376733450a61b0865e79ae8d3fcf9105452e77f`.
