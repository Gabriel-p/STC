# Development

## Build

STC needs GCC with C++20 support, GTK 3 development headers (with them come GLib's and PCRE2's), Fontconfig, pkg-config, CMake 3.20 or later, Ninja, curl, tar and patch.

```sh
./build.sh           # The program is build/stc; ./stc runs it
JOBS=4 ./build.sh    # With fewer compiler processes
```

The first build downloads the sources of [Scintilla](https://www.scintilla.org/ScintillaDownload.html), [Lexilla](https://www.scintilla.org/LexillaDownload.html) and [libyaml](https://github.com/yaml/libyaml) into `.local/`, checks them against the checksums in [build.sh](../build.sh) and applies the fixes in [patches](../patches/). Later builds reuse them. The build is optimized and keeps debug symbols.

On x86-64 systems based on Ubuntu 24.04, `./tools-local.sh` puts CMake, Ninja and the development headers into `.local/` without root access, and `build.sh` finds them there. It expects a compiler and the GTK runtime to be installed. `./tools-local.sh --wayland-test` adds Weston for the Wayland tests.

## Test

```sh
build/stc-unit               # Unit checks, a few seconds
python3 tests/window.py      # One suite
python3 tests/window.py tab_drag about   # Some tests of a suite
python3 tests/docs.py        # Checks that CONFIGURATION.md matches the code
```

The suites in [tests](../tests/) start the real program in a private X server (Xvfb) with a home folder of its own, press its keys and read the screen. They need Python 3 with Pillow, and Xvfb. Some also use git, latexmk, ty and Ruff. They do not touch your own settings. [bench/RUN.md](../bench/RUN.md) describes each suite and the benchmarks.

After adding a command or changing its default keys, run `python3 tests/docs.py --write`.

## Source layout

| Folder | Contents |
| --- | --- |
| [src/app](../src/app/) | The window and everything in it: tabs, panes, side bar, palette, search, Python, LaTeX, settings |
| [src/editor](../src/editor/) | The Scintilla view and the syntax highlighters |
| [src/io](../src/io/) | Saves, the recovery journal and worker threads |
| [src/project](../src/project/) | The file index, ignore rules, ranking, search, line differences and git |
| [src/tools](../src/tools/) | Language server client, processes, REPL text, TeX logs, spelling |
| [data](../data/) | Icon, menu entry, font, file icons and spelling dictionaries |
| [bench](../bench/) | Benchmark harness and reports |

[DESIGN.md](DESIGN.md) explains the decisions behind the code.

## Speed

A change must not make typing or launching slower. Absolute times drift with what else the computer is doing, so compare two builds only in alternating runs:

```sh
STC_APP=/path/to/old/stc python3 bench/stc.py launch
python3 bench/stc.py launch
```

[PERFORMANCE.md](PERFORMANCE.md) has the protocol and the budgets.

## Reports

STC was built in milestones, each with a report: [baseline](../bench/BASELINE.md), [1 engine](../bench/MILESTONE1.md), [2 editing](../bench/MILESTONE2.md), [3 projects](../bench/MILESTONE3.md), [4 Python](../bench/MILESTONE4.md), [5 LaTeX](../bench/MILESTONE5.md) and [6 beta](../bench/MILESTONE6.md), which also covers every version since. The [original plan](PLAN.md) and the [checklist for the beta week](BETA.md) are kept too.
