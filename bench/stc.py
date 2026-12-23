"""Use milestone 0's XTest and pixel probes with the one-view STC build."""

import argparse
import hashlib
import json
import os
import platform
import re
import shutil
import subprocess as sp
from contextlib import contextmanager, nullcontext
from datetime import datetime
from pathlib import Path

import threading

import baseline as b
from background import KINDS, background
from display import HERE, clock, session, sleep, wait_window
from load import workload

# Loads inside STC for the editing task, in addition to background.KINDS:
# terminal  a Python program run with F5 writes to stderr nonstop, in a REPL tab
#           in the right column (before 0.6.5, in the terminal panel).
# build     Ctrl+B every ten keys rebuilds small.tex with STC's own latexmk.
# scan      a 50,000-file project is open, and a file at its top changes
#           every half second, so the index rescans the project continuously.
# search    Find in Files for "value" (50,000 matches in the project) reruns
#           every ten keys; results stream into the right column.
EDITOR_LOADS = ("terminal", "build", "scan", "search")
SHIFT, ALT = "Shift_L", "Alt_L"
FLOOD = "import sys\nwhile True:\n    sys.stderr.write('stderr noise ' * 12 + '\\n')\n"

APP = Path(os.environ.get("STC_APP", HERE.parent / "build/stc")).resolve()  # STC_APP compares another build.
_VERSION = tuple(int(n) for n in sp.check_output([APP, "--version"], text=True).split()[1].split("-")[0].split("."))
# From 0.6.1 the side bar (240 pixels and a divider) is shown by default, so the
# first line of text sits further right, and up to 0.7.3 also a menu bar (25 pixels).
# The narrower box stays inside the left group of two columns.
CHROME = _VERSION >= (0, 6, 1)
REPL_TABS = _VERSION >= (0, 6, 5)
MENU = 25 if CHROME and _VERSION < (0, 7, 4) else 0
BOX = (309, 44 + MENU, 180, 35) if CHROME else (68, 44, 300, 35)
# Go to File result rows: file names and their highlighted matches, below the
# query and its caret.
ROWS = (130, 96 + MENU, 200, 300)
LOG = None  # This run's log; its .trace file keeps STC's traces.
FAILURE_SHOT = None  # Set to the log's .png path; until() saves the screen there on a timeout.
PARITY = "[editor]\nhot_exit=false\nremember_session=false\n"


@contextmanager
def desktop(python_tools=False):
    with session() as v:
        config = Path(v.env["HOME"]) / "bus.conf"
        config.write_text("""<busconfig><type>session</type><listen>unix:tmpdir=/tmp</listen>
          <policy context="default"><allow send_destination="*"/><allow receive_sender="*"/>
          <allow own="*"/></policy></busconfig>""")
        dbus = sp.Popen(
            ["dbus-daemon", "--config-file", config, "--nofork", "--print-address=1"],
            env=v.env,
            stdout=sp.PIPE,
            text=True,
        )
        try:
            v.env["DBUS_SESSION_BUS_ADDRESS"] = dbus.stdout.readline().strip()
            if not v.env["DBUS_SESSION_BUS_ADDRESS"]:
                raise RuntimeError("Private bus unavailable")
            v.env.update(GIO_USE_VFS="local", GSETTINGS_BACKEND="memory")
            home = b.setup(v)
            # Match the Sublime baseline: no hot exit and no remembered files.
            config = home / ".config/stc"
            config.mkdir(parents=True, exist_ok=True)
            settings = PARITY
            if python_tools:
                # The completion list would cover the pixels the driver compares.
                settings += (
                    f"[Python]\nty_command={os.environ['TY']}\n"
                    f"ruff_command={os.environ['RUFF']}\nauto_complete=false\n"
                )
            for name in ("settings-user.ini", "settings.ini"):  # The second for builds before 0.7.4.
                (config / name).write_text(settings)
            yield v, home
        finally:
            dbus.terminate()
            dbus.wait(timeout=3)


@contextmanager
def launch(v, home, name, log=None, keep=False, project=False):
    if not keep:
        # Each trial starts without journals or a session from the previous one.
        shutil.rmtree(home / ".local/state/stc", ignore_errors=True)
    start = clock()
    folder = [project if isinstance(project, Path) else b.FIX / "project"] if project else []
    p = sp.Popen([APP, *folder, home / name], env=v.env, cwd=home, stderr=log)
    try:
        window = wait_window(v, name)
        owner = sp.check_output(["xprop", "-id", str(window), "_NET_WM_PID"], env=v.env)
        if int(owner.split()[-1]) != p.pid or p.poll() is not None:
            raise RuntimeError("STC process mismatch")
        yield start, p.pid
    finally:
        if p.poll() is None:
            p.terminate()
        p.wait(timeout=4)


def refs(v, home, names):
    states = {}
    for name in names:
        with launch(v, home, name):
            sleep(0.6)
            initial = v.pixels(BOX)
            v.key("x")
            sleep(0.18)
            edited = v.pixels(BOX)
            if initial == edited:
                raise ValueError(f"No visible edit for {name}")
            states[name] = initial, edited
    if len({s for pair in states.values() for s in pair}) != 2 * len(names):
        raise RuntimeError("Duplicate reference states")
    return states


def until(v, expected):
    try:
        return b.until(v, expected, BOX)
    except TimeoutError:
        if FAILURE_SHOT:
            v.shot(FAILURE_SHOT)
        raise


def search(v, home, args, out):
    """Sublime's quick-open task: refine "probe" with q or z in a 50,000-file project."""
    trace = home / "palette-times"
    capture = trace.open("w") if args.trace else nullcontext()
    with capture as stream, launch(v, home, b.SMALL[0], stream, project=True):
        sleep(4)
        v.key(b.CTRL, "p")
        sleep(0.3)
        for key in "probe":
            v.key(key)
        sleep(0.5)
        default = v.pixels(ROWS)
        states = {}
        for key in "qz":
            v.key(key)
            sleep(0.5)
            states[key] = v.pixels(ROWS)
            v.shot(home / f"{key}.png")
            v.key("BackSpace")
            b.until(v, default, ROWS)
        if len({default, *states.values()}) != 3:
            raise ValueError("Search results not distinct")
        for i in range(-6, 10 if args.quick else 100):
            key = "qz"[i % 2]
            start = clock()
            v.key(key)
            b.record(out, "query", i, start, b.until(v, states[key], ROWS))
            v.key("BackSpace")
            b.until(v, default, ROWS)
            sleep(0.03)
        v.key("Escape")
        sleep(0.15)
        for key in "qz":
            v.key(b.CTRL, "p")
            sleep(0.2)
            v.key(b.CTRL, "a")
            for k in "probe" + key:
                v.key(k)
            b.until(v, states[key], ROWS)
            v.key("Return")
            wait_window(v, "probe" + key + "_000_" + ("00" if key == "q" else "20") + ".py")
            sleep(0.2)
        out({"metric": "top_hits", "confirmed": True})
    if args.trace:
        text = trace.read_text()
        out(
            {
                "metric": "palette_paint",
                "palette_us": [int(n) for n in re.findall(r"palette us=(\d+)", text)],
                "index_ms": [int(n) for n in re.findall(r"index files=\d+ ms=(\d+)", text)],
            }
        )


@contextmanager
def churn(folder):
    """Changes a file at the project's top every half second."""
    stop = threading.Event()

    def worker():
        n = 0
        while not stop.wait(0.5):
            (folder / f"churn-{n % 2}.txt").write_text(str(n))
            (folder / f"churn-{(n + 1) % 2}.txt").unlink(missing_ok=True)
            n += 1

    thread = threading.Thread(target=worker)
    thread.start()
    try:
        yield
    finally:
        stop.set()
        thread.join()


def find_in_files(v):
    """Runs the find bar's pattern again; results stay in the right column."""
    v.key(b.CTRL, SHIFT, "f")
    sleep(0.05)
    v.key("Return")
    sleep(0.05)
    v.key(b.CTRL, "1")


@contextmanager
def peak(pid, name, session, out):
    """Samples the process tree's memory every 250 ms and records the peak."""
    stop = threading.Event()
    best = {"pss_kib": 0, "processes": 0}

    def sample():
        while not stop.wait(0.25):
            try:
                tree = b.tree(pid)
            except (ProcessLookupError, FileNotFoundError):
                continue
            total = sum(p["pss_kib"] for p in tree.values())
            if total > best["pss_kib"]:
                best.update(pss_kib=total, processes=len(tree))

    thread = threading.Thread(target=sample, daemon=True)
    thread.start()
    try:
        yield
    finally:
        stop.set()
        thread.join()
        out({"metric": "peak_tree", "file": name, "session": session, **best})


def run(v, home, args, out):
    if args.task == "search":
        search(v, home, args, out)
        return
    if args.task == "idle":
        with launch(v, home, b.SMALL[1 if args.latex else 0]) as (_, pid):
            # Exercise the post-edit frame timer before observing idle CPU.
            sleep(0.5)
            original = v.pixels(BOX)
            v.key("x")
            sleep(0.2)
            if v.pixels(BOX) == original:
                raise RuntimeError("Idle trial did not register the test edit")
            v.key(b.CTRL, "z")
            until(v, original)
            sleep(30)
            start = clock()
            before = b.tree(pid)
            sleep(60)
            out(
                {
                    "metric": "idle",
                    "pid": pid,
                    "before": before,
                    "after": b.tree(pid),
                    "elapsed": clock() - start,
                }
            )
        return
    for i in range(200):
        start = clock()
        v.pixels(BOX)
        b.record(out, "capture", i, start, (clock(), 0))
    if args.task in ("open", "local"):
        sources = b.MEDIUM if args.task == "open" else b.local_inputs(home, out)
        states = refs(v, home, [b.SMALL[0], *sources])
        with launch(v, home, b.SMALL[0]):
            until(v, states[b.SMALL[0]][0])
            for i in range(-5, 2 if args.quick else 50):
                for name in sources[:: 1 if i % 2 else -1]:
                    start = clock()
                    sp.run(
                        [APP, home / name], env=v.env, cwd=home, timeout=10, check=True
                    )
                    before, after = states[name]
                    until(v, before)
                    v.key("x")
                    b.record(out, "open." + name, i, start, until(v, after))
                    v.key(b.CTRL, "z")
                    until(v, before)
                    # Close the tab so the next request loads the file again.
                    v.key(b.CTRL, "w")
                    until(v, states[b.SMALL[0]][0])
                    sleep(0.05)
        return
    states = refs(v, home, b.SMALL)
    if args.task == "launch":
        for i in range(-5, 2 if args.quick else 50):
            for name in b.SMALL[:: 1 if i % 2 else -1]:
                with launch(v, home, name) as (start, pid):
                    before, after = states[name]
                    t = until(v, before)
                    v.key("x")
                    stop = until(v, after)
                    out(
                        {
                            "metric": "process",
                            "trial": i,
                            "pid": pid,
                            "file": name,
                            "first_text_ms": (t[0] - start) * 1000,
                        }
                    )
                    b.record(out, "launch." + name, i, start, stop)
                sleep(0.1)
        return
    project = False
    if "scan" in args.background:
        project = home / "project"
        shutil.rmtree(project, ignore_errors=True)
        sp.run(["cp", "-al", b.FIX / "project", project], check=True)  # Hard links: no fixture changes.
    elif "search" in args.background:
        project = True
    for name in b.SMALL:
        for run_id in range(1 if args.quick else 4):
            job = (
                workload(name, home, b.FIX, out)
                if args.task == "loaded"
                else nullcontext()
            )
            trace = home / "frame-times"
            capture = trace.open("w") if args.trace else nullcontext()
            if "build" in args.background and not name.endswith(".tex"):
                continue  # STC builds only LaTeX documents.
            changes = churn(project) if "scan" in args.background else nullcontext()
            with (
                capture as stream,
                launch(v, home, name, stream, project=project) as (_, pid),
                job,
                changes,
                peak(pid, name, run_id, out),
            ):
                before, after = states[name]
                if project and not CHROME:
                    # Hide the side bar so the text sits where the references were taken.
                    # The index and its folder watches keep running.
                    sleep(0.5)
                    v.key(b.CTRL, "k")
                    v.key(b.CTRL, "b")
                until(v, before)
                sleep(0.6)
                if "search" in args.background:
                    # Two columns; the first search makes the results tab on the right.
                    v.key(ALT, SHIFT, "2")
                    sleep(0.2)
                    v.key(b.CTRL, "2")
                    sleep(0.2)
                    v.key(b.CTRL, SHIFT, "f")
                    sleep(0.2)
                    for key in "value":
                        v.key(key)
                    v.key("Return")
                    sleep(0.3)
                    v.key(b.CTRL, "1")
                    until(v, before)
                    sleep(0.3)
                if args.trace:
                    # Edits traced during setup, such as the find bar's, are not trials.
                    stream.flush()
                    setup_edits = len(re.findall(r"edit us=", trace.read_text()))
                if "terminal" in args.background:
                    # Run the flood, then return to the file.
                    flood = home / "flood.py"
                    flood.write_text(FLOOD)
                    if REPL_TABS:
                        v.key(ALT, SHIFT, "2")
                        sleep(0.2)
                        v.key(b.CTRL, "1")
                        sleep(0.2)
                    sp.run([APP, flood], env=v.env, cwd=home, timeout=10, check=True)
                    sleep(0.8)
                    v.key("F5")
                    sleep(1.5)
                    # Close the flood file's tab so Ctrl+Tab still alternates two
                    # files; the run goes on without it.
                    if REPL_TABS:
                        v.key(b.CTRL, "1")
                        sleep(0.2)
                    sp.run([APP, flood], env=v.env, cwd=home, timeout=10, check=True)
                    sleep(0.4)
                    v.key(b.CTRL, "w")
                    sleep(0.4)
                    sp.run([APP, home / name], env=v.env, cwd=home, timeout=10, check=True)
                    until(v, before)
                    sleep(0.6)
                for i in range(-6, 20 if args.quick else 250):
                    start = clock()
                    v.key("BackSpace" if i % 2 else "x")
                    b.record(
                        out,
                        f"type.{name}.{run_id}",
                        i,
                        start,
                        until(v, before if i % 2 else after),
                    )
                    if i % 10 == 9:
                        if "build" in args.background:
                            v.key(b.CTRL, "b")  # Saves and builds; a running build reruns after.
                        if "search" in args.background:
                            find_in_files(v)
                        sleep(0.06)
                if run_id == 0 and args.task == "editing":
                    other = b.SMALL[1 - b.SMALL.index(name)]
                    sp.run([APP, home / other], env=v.env, cwd=home, timeout=10, check=True)
                    target = states[other][0]
                    until(v, target)
                    sleep(0.2)
                    for i in range(-6, 10 if args.quick else 50):
                        start = clock()
                        v.key(b.CTRL, "Tab")
                        b.record(
                            out,
                            "switch." + name,
                            i,
                            start,
                            until(v, target if i % 2 else before),
                        )
                        sleep(0.04)
            if args.trace:
                text = trace.read_text()
                with LOG.with_suffix(".trace").open("a") as kept:
                    kept.write(f"### {name} session {run_id}\n{text}")
                times = [int(n) for n in re.findall(r"edit us=(\d+)", text)][setup_edits:]
                if {"scan", "search"} & set(args.background):
                    out(
                        {
                            "metric": "editor_load",
                            "file": name,
                            "session": run_id,
                            "scans": len(re.findall(r"^index files=", text, re.M)),
                            "searches_done": len(re.findall(r"^search done .*cancelled=0", text, re.M)),
                            "searches_superseded": text.count("search superseded"),
                        }
                    )
                out(
                    {
                        "metric": "key_paint",
                        "file": name,
                        "session": run_id,
                        "edit_us": times[6:],
                        "expected": 20 if args.quick else 250,
                    }
                )


def main():
    p = argparse.ArgumentParser()
    p.add_argument(
        "task", choices=["launch", "open", "editing", "loaded", "local", "idle", "search"]
    )
    p.add_argument("--quick", action="store_true")
    p.add_argument("--plain", action="store_true")
    p.add_argument("--wrap", action="store_true")
    p.add_argument("--trace", action="store_true")
    p.add_argument("--latex", action="store_true", help="idle: observe small.tex instead of small.py")
    p.add_argument(
        "--load",
        dest="background",
        action="append",
        default=[],
        choices=[*KINDS, *EDITOR_LOADS],
        help="keep this load running through the task; repeat for a combination",
    )
    p.add_argument(
        "--python-tools",
        action="store_true",
        help="run ty and Ruff for Python files, from the TY and RUFF variables",
    )
    p.add_argument(
        "--env",
        action="append",
        default=[],
        metavar="NAME=VALUE",
        help="set a variable for STC, such as STC_NO_SHAPED_CACHE=1",
    )
    args = p.parse_args()
    if args.python_tools and not (os.environ.get("TY") and os.environ.get("RUFF")):
        p.error("--python-tools needs TY and RUFF set to the executables")
    now = datetime.now()
    build = hashlib.sha256(APP.read_bytes()).hexdigest()[:12]
    folder = HERE / "results" / now.date().isoformat() / ("stc-" + build)
    folder.mkdir(parents=True, exist_ok=True)
    suffix = "".join(
        "-" + k.replace("_", "-")
        for k in ("plain", "wrap", "trace", "quick", "python_tools", "latex")
        if getattr(args, k)
    ) + "".join("-load-" + k for k in args.background)
    if set(args.background) & set(EDITOR_LOADS) and args.task not in ("editing", "loaded"):
        p.error("terminal, build, scan and search loads apply to the editing task")
    log = folder / (now.strftime("%H%M%S") + suffix + "-" + args.task + ".jsonl")
    global FAILURE_SHOT, LOG
    LOG = log
    FAILURE_SHOT = log.with_suffix(".png")
    print(log, flush=True)
    with desktop(args.python_tools) as (v, home), log.open("x") as f:

        def out(row):
            print(json.dumps(row), file=f, flush=True)

        for key in ("wrap", "plain", "trace"):
            if getattr(args, key):
                v.env["STC_" + key.upper()] = "1"
        for pair in args.env:
            name, _, value = pair.partition("=")
            v.env[name] = value
        out(
            dict(
                metric="environment",
                build="STC " + build,
                start=now.isoformat(),
                manifest=hashlib.sha256(
                    (b.FIX / "manifest.jsonl").read_bytes()
                ).hexdigest(),
                kernel=platform.release(),
                load=os.getloadavg(),
                **vars(args),
            )
        )
        if "build" in args.background:
            for file in (home / ".config/stc").glob("settings*.ini"):
                with file.open("a") as settings:
                    settings.write("[LaTeX]\nview_after_build=false\nbuild_panel=never\n")
        try:
            with background(args.background, home, b.FIX, out):
                run(v, home, args, out)
        except Exception as exc:
            out({"metric": "failure", "error": repr(exc)})
            if args.task != "local" and not log.with_suffix(".png").exists():
                v.shot(log.with_suffix(".png"))
            # Keep STC's own trace and any crash reports for diagnosis.
            for name, source in (("failed-trace", home / "frame-times"), ("crashes", home / ".local/state/stc/crashes")):
                if source.is_file():
                    shutil.copy(source, log.with_suffix("." + name))
                elif source.is_dir():
                    shutil.copytree(source, log.with_suffix("." + name))
            raise


if __name__ == "__main__":
    main()
