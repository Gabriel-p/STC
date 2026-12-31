#!/usr/bin/env python3
"""Random sequences of typing, saving, closing and quitting, checked against rules.

    tests/sequences.py [--seconds 60] [--jobs 7]     new sequences each day
    tests/sequences.py --seed 1234 [--log]           one of them again
    tests/sequences.py --known KIND,KIND             pass over these kinds

tests/sequences.cpp has the rules and what is done. Each seed gives a folder with
a few files, which STC opens in two or three starts that end with Quit or a crash.
The same seed does the same things, though the threads of STC may take turns in
another order. Prints how many sequences break each rule and the first of each.
"""

import argparse
import collections
import concurrent.futures as cf
import os
import random
import re
import shutil
import subprocess as sp
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / "bench"))
from display import session  # noqa: E402

APP = os.environ.get("STC_SEQUENCES", str(HERE.parent / "build/stc-sequences"))
# What a run should come across, to see that it still does.
MET = {"saves": "  written: ", "runs": "Python runs ", "builds": "latexmk reads ", "replacements": "STC: Replaced ", "partial texts": "dialog: The last edits of ",
       "unreadable logs": "The last edits cannot be read", "write-only files": " cannot be read any more\n", "crashes": "  STC crashes"}
# Now and then GTK's own code says this after a file dialog has closed. It ends the
# sequence, but it is counted on its own, as STC has no part in it.
OF_GTK = "gtk_tree_view_get_selection: assertion 'GTK_IS_TREE_VIEW (tree_view)' failed"
LOGS = HERE.parent / "bench/.work/sequences"


def prepare(home, dice):
    config, work = home / ".config/stc", home / "work"
    config.mkdir(parents=True)
    work.mkdir()
    hot = "false" if dice.random() < 0.3 else "true"
    ruff = dice.random() < 0.4
    (config / "settings-user.ini").write_text(
        f"[editor]\nhot_exit={hot}\nspell_check=false\n[LaTeX]\nlatexmk_command={home / 'latexmk'}\nview_after_build=false\nbuild_panel=never\n[Python]\ntype_checker=none\nformat_on_save={str(ruff).lower()}\n"
        + (f"ruff_command={HERE / 'fake_lsp.py'}\n" if ruff else "ruff_command=/nonexistent/ruff\n")
    )
    for name in ("a.py", "b.py", "c.txt", "d.txt"):
        (work / name).write_text(f"start_{name[0]}\nline\n")
    (work / "m.tex").write_text("\\documentclass{article}\nstart_m\nline\n")
    # Keeps what it was started for, and builds nothing.
    (home / "builds").mkdir()
    (home / "latexmk").write_text('#!/bin/sh\nfor f; do :; done\nn=$(date +%s%N)\n'
                                  'cp "$f" "$HOME/builds/.$n" && chmod 600 "$HOME/builds/.$n" && mv "$HOME/builds/.$n" "$HOME/builds/$n" || : > "$HOME/builds/$n.gone"\nsleep 0.05\n')
    (home / "latexmk").chmod(0o755)
    (work / "alias.txt").symlink_to("c.txt")
    return dice.choice((0, 30, 150)) if ruff else 0


def one(base, env, seed, known, passed, met):
    """Returns (kind, report) or None, and how many starts were made. The known kinds go to passed."""
    home, dice = base / f"s{seed}", random.Random(seed)
    home.mkdir()
    delay = prepare(home, dice)
    env = env | {
        "HOME": str(home), "XDG_RUNTIME_DIR": str(home), "TMPDIR": str(home), "FAKE_LSP_DELAY_MS": str(delay),
        "STC_SEQUENCE_WORK": str(home / "work"), "STC_SEQUENCE_MODEL": str(home / "model"), "STC_SEQUENCE_SEED": str(seed),
        "STC_SEQUENCE_KNOWN": known, "G_DEBUG": "fatal-criticals",
    }
    starts = dice.choice((2, 2, 3))
    try:
        for start in range(starts):
            work = home / "work"
            args = [work / n for n in dice.sample(["a.py", "b.py", "c.txt", "m.tex", "alias.txt"], 3)] if not start else []
            args = [a for a in args if a.exists()]
            try:
                p = sp.run([APP, *args], env=env | {"STC_SEQUENCE_START": str(start)}, cwd=home, text=True,
                           stdout=sp.PIPE, stderr=sp.PIPE, timeout=60, errors="replace")
            except sp.TimeoutExpired:
                return ("no-end", f"seed {seed}, start {start}: still running after 60 s"), start + 1
            passed.update((kind, seed) for kind in re.findall(r"^KNOWN ([\w-]+)", p.stdout, re.M))
            critical = [line for line in p.stderr.splitlines() if "-CRITICAL **" in line]
            if p.returncode == -5 and critical and OF_GTK in critical[-1]:
                passed.add(("gtk-file-dialog", seed))
                return None, start + 1
            if p.returncode == 3:
                before = home / "model.log"
                head, _, rest = p.stdout[p.stdout.index("BROKEN "):].partition("\nseed ")
                seed_line, _, log = rest.partition("\n")
                report = f"{head}\nseed {seed_line}\n{before.read_text(errors='replace') if before.exists() else ''}start {start}\n{log}"
                return (re.match(r"BROKEN ([\w-]+)", report)[1], report.replace(str(home) + "/", "")), start + 1
            if p.returncode not in (0, 7):
                reports = sorted((home / ".local/state/stc/crashes").glob("*.txt"))
                trace = reports[-1].read_text(errors="replace") if reports else p.stderr[-3000:]
                return ("crash", f"BROKEN crash: status {p.returncode}\nseed {seed}, start {start}\n{trace}"), start + 1
            if critical:
                return ("gtk", f"BROKEN gtk: {critical[0]}\nseed {seed}, start {start}"), start + 1
        return None, starts
    finally:
        if (log := home / "model.log").exists():
            text = log.read_text(errors="replace")
            met.update({name: text.count(sign) for name, sign in MET.items()})
        shutil.rmtree(home, ignore_errors=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--seconds", type=float, default=60)
    parser.add_argument("--jobs", type=int, default=7)
    parser.add_argument("--seed", type=int)
    parser.add_argument("--first", type=int, default=int(time.strftime("%Y%m%d")) * 10000)
    parser.add_argument("--known", default="")
    parser.add_argument("--log", action="store_true", help="print the whole log of the first of each kind")
    a = parser.parse_args()
    built = Path(APP).stat().st_mtime
    if "STC_SEQUENCES" not in os.environ and any(f.stat().st_mtime > built for d in (HERE.parent / "src", HERE) for f in d.rglob("*.[ch]pp")):
        sys.exit("stc-sequences is older than the source: build it first")
    shutil.rmtree(LOGS, ignore_errors=True)
    LOGS.mkdir(parents=True, exist_ok=True)
    found, passed, met, seeds, starts = collections.defaultdict(list), set(), collections.Counter(), 0, 0
    end = time.monotonic() + a.seconds
    with session() as v, cf.ThreadPoolExecutor(a.jobs) as pool:
        base = Path(v.env["HOME"])

        def lane(n):
            out, seed = [], a.first + n
            while time.monotonic() < end:
                out.append((seed, *one(base, v.env, seed, a.known, passed, met)))
                seed += a.jobs
            return out

        lanes = [[(a.seed, *one(base, v.env, a.seed, a.known, passed, met))]] if a.seed is not None else pool.map(lane, range(a.jobs))
        for seed, fault, ran in (r for results in lanes for r in results):
            seeds, starts = seeds + 1, starts + ran
            if fault:
                found[fault[0]].append((seed, fault[1]))
    print(f"{seeds} sequences, {starts} starts, {sum(map(len, found.values()))} broke a rule")
    print("met " + ", ".join(f"{met[name]} {name}" for name in MET))
    for kind, all_of in sorted(found.items(), key=lambda k: -len(k[1])):
        shortest = min(all_of, key=lambda f: len(f[1]))
        for seed, report in all_of:
            (LOGS / f"{kind}-{seed}.txt").write_text(report)
        print(f"  {len(all_of):4}  {kind:16} seed {shortest[0]}: {shortest[1].splitlines()[0][7:240]}")
        if a.log:
            print(shortest[1])
    for kind, n in collections.Counter(kind for kind, _ in passed).most_common():
        print(f"  {n:4}  {kind:16} known, passed over")
    if found:
        print(f"The logs are in {LOGS}")
    return bool(found)


if __name__ == "__main__":
    sys.exit(main())
