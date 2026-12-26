# Personal beta: the first week

STC 0.6 passes its tests and benchmarks, but it has not yet been used for real work. Use it for a week on copies before trusting it with primary files. This page says how to set that up, what to watch and how to back out. [CONFIGURATION.md](CONFIGURATION.md) has every setting and file location.

## Set up

1. Install from the source folder: `./install.sh`. Check with `stc --version` and `~/.local/lib/stc/current/install.sh --status`.
2. Make disposable copies of a Python project and a LaTeX paper, for example `cp -a ~/paper ~/stc-trial/paper`. Work only in the copies this week. A copy of a git checkout keeps its history, so `git diff` shows exactly what STC changed.
3. Saving a Python file formats it and sorts its imports when the project has Ruff. For files that should stay as they are, set `format_on_save=false` under `[Python]` in the settings.
4. For PDF inverse search, run "LaTeX: Set Up Inverse Search" and paste the copied command into the viewer's editor setting yourself. STC does not change other programs' settings, Sublime's or Okular's included.

Sublime Text stays installed and untouched. STC reads none of its files.

## Use it

Do a normal week's editing in the copies: Python runs and prompts, type and lint fixes, formatting, Find in Files and replace, LaTeX builds with a broken chapter, citations, SyncTeX in both directions, and two columns. Close STC in every way you normally would: Ctrl+Q, the window's close button, logging out, and a `kill -9` once or twice. Each time the unsaved text should come back on the next start.

Compare the copies with the originals now and then (`diff -r` or `git diff`). Any change you did not make is a bug.

## What to note

Keep a short list with the time, what you did and what went wrong. These count as beta bugs:

- Any lost or changed text, or a recovered buffer that differs from what you typed.
- A pause while typing or switching tabs that you notice, and what was running at the time.
- A message that appears without a reason, or one you could not understand.
- A start that skipped the session because "the last start of STC stopped before it finished", or a note about a crash report.
- Anything you went back to Sublime for.

Useful files when reporting:

| What | Where |
| --- | --- |
| Crash reports | `~/.local/state/stc/crashes/crash-*.txt` |
| Warnings and errors | `~/.local/state/stc/stc.log` |
| Version and paths | "STC: About" |
| A trace of one session | Start from a terminal with `STC_TRACE=1 stc --new-instance file 2> trace.txt` |

Crash reports and traces contain paths but not file contents. Look through them before sharing.

## Update or back out

After rebuilding a fix, run `./install.sh` again. The running window notices the next `stc` command and offers "STC: Restart", which keeps unsaved text.

To back out, run `~/.local/lib/stc/current/install.sh --rollback` and restart STC. Save or close unsaved buffers first when rolling back to a build older than 0.6, which cannot recognize newer recovery files. To remove STC, run `~/.local/lib/stc/current/install.sh --uninstall`. Your settings and state stay in `~/.config/stc` and `~/.local/state/stc` until you delete them.

## After the week

Move to primary work when the week brought no lost or changed text, no crash you could not explain, and no repeatable pause. Otherwise fix the problems, reinstall and repeat the week with the same copies.
