"""External Sublime Text benchmark. Only sends input to our private Xvfb."""

import argparse
import gzip
import hashlib
import json
import os
import platform
import select
import shutil
import signal
import subprocess as sp
from contextlib import contextmanager, nullcontext
from datetime import datetime
from pathlib import Path

from display import HERE, clock, session, sleep, wait_window
from background import KINDS, background
from load import workload

APP = Path("/opt/sublime_text/sublime_text")
FIX = HERE / "fixtures"
SMALL = ("small.py", "small.tex")
MEDIUM = ("medium.py", "medium.tex")
BOX = (54, 56, 300, 34)
CTRL = "Control_L"
SETTINGS = {
    "font_face": "DejaVu Sans Mono",
    "font_size": 11,
    "hot_exit": "disabled",
    "remember_open_files": False,
    "caret_style": "solid",
    "update_check": False,
    "hardware_acceleration": "none",
    "auto_complete": False,
    "word_wrap": False,
    "index_files": False,
    "highlight_line": False,
    "show_definitions": False,
    "ensure_newline_at_eof_on_save": False,
    "fade_fold_buttons": False,
}


def setup(v):
    home = Path(v.env["HOME"])
    user = home / ".config/sublime-text/Packages/User"
    user.mkdir(parents=True)
    (user / "Preferences.sublime-settings").write_text(json.dumps(SETTINGS))
    for file in (FIX / "source").iterdir():
        shutil.copy(file, home / file.name)
    project = {
        "folders": [
            {
                "path": str(FIX / "project"),
                "folder_exclude_patterns": [".venv", "build"],
            }
        ]
    }
    (home / "test.sublime-project").write_text(json.dumps(project))
    return home


@contextmanager
def launch(v, name, project=False):
    home = Path(v.env["HOME"])
    cmd = [APP]
    if project:
        cmd.extend(["--project", home / "test.sublime-project"])
    start = clock()
    p = sp.Popen(
        [*cmd, home / name], env=v.env, stdout=sp.DEVNULL, stderr=sp.DEVNULL, cwd=home
    )
    try:
        window = wait_window(v, name)
        prop = sp.check_output(["xprop", "-id", str(window), "_NET_WM_PID"], env=v.env)
        pid = int(prop.split()[-1])
        fd = os.pidfd_open(pid)
        try:
            if APP != Path(
                f"/proc/{pid}/exe"
            ).resolve() or f"HOME={home}".encode() not in Path(
                f"/proc/{pid}/environ"
            ).read_bytes().split(b"\0"):
                raise RuntimeError("Not our private editor")
            try:
                yield start, pid
            finally:
                if not select.select([fd], [], [], 0)[0]:
                    signal.pidfd_send_signal(fd, signal.SIGTERM)
                    if not select.select([fd], [], [], 3)[0]:
                        signal.pidfd_send_signal(fd, signal.SIGKILL)
        finally:
            os.close(fd)
    finally:
        p.wait(timeout=4)


def resources(pid):
    base = Path(f"/proc/{pid}")
    stat = (base / "stat").read_text().rsplit(")", 1)[1].split()
    rollup = {
        s.split(":")[0]: int(s.split()[1])
        for s in (base / "smaps_rollup").read_text().splitlines()
        if s.endswith(" kB")
    }
    return {
        "pss_kib": rollup["Pss"],
        # Pages no other process maps. PSS also counts a share of libraries
        # such as Mesa, which depends on what else is running.
        "private_kib": rollup["Private_Clean"] + rollup["Private_Dirty"],
        "cpu_s": (int(stat[11]) + int(stat[12])) / os.sysconf("SC_CLK_TCK"),
        "name": (base / "comm").read_text().strip(),
    }


def tree(pid):
    result = {str(pid): resources(pid)}
    for task in Path(f"/proc/{pid}/task").glob("*/children"):
        try:
            for child in task.read_text().split():
                result.update(tree(int(child)))
        except (ProcessLookupError, FileNotFoundError):
            continue
    return result


def idle(v, out):
    with launch(v, SMALL[0]) as (_, p):
        sleep(30)
        start = clock()
        before = tree(p)
        sleep(60)
        after = tree(p)
        out(
            {
                "metric": "idle",
                "elapsed": clock() - start,
                "before": before,
                "after": after,
                "pid": p,
            }
        )


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("task", choices=["idle", "launch", *tasks])
    parser.add_argument("--quick", action="store_true")
    parser.add_argument("--load", dest="background", action="append", default=[], choices=KINDS)
    args = parser.parse_args()
    build = sp.check_output([APP, "--version"], text=True).strip()
    if not build.lower().startswith("sublime text build "):
        raise ValueError(build)
    date = datetime.now()
    dest = HERE / "results" / date.date().isoformat() / ("sublime-" + build.split()[-1])
    dest.mkdir(parents=True, exist_ok=True)
    path = dest / (
        date.strftime("%H%M%S")
        + "".join("-load-" + k for k in args.background)
        + "-"
        + args.task
        + ("-quick" if args.quick else "")
        + ".jsonl"
    )
    print(path, flush=True)
    with session() as v, path.open("x") as f:
        home = setup(v)

        def out(data):
            print(json.dumps(data), file=f, flush=True)

        out(
            {
                "metric": "environment",
                "start": date.isoformat(),
                "build": build,
                "kernel": platform.release(),
                "manifest": hashlib.sha256(
                    (FIX / "manifest.jsonl").read_bytes()
                ).hexdigest(),
                "meminfo": Path("/proc/meminfo").read_text().splitlines()[:3],
                "governor": Path(
                    "/sys/devices/system/cpu/cpu0/cpufreq/scaling_governor"
                )
                .read_text()
                .strip(),
                "screen": sp.check_output(
                    ["xrandr", "--current"], env=v.env, text=True
                ),
                "settings": SETTINGS,
                "quick": args.quick,
                "load": os.getloadavg(),
                "background": args.background,
            }
        )
        try:
            with background(args.background, home, FIX, out):
                if args.task == "idle":
                    idle(v, out)
                else:
                    run(v, home, args, out)
        except Exception as exc:
            out({"metric": "failure", "error": repr(exc)})
            if args.task != "local":
                v.shot(path.with_suffix(".png"))
            raise


# tasks
def until(v, expected, box=BOX, timeout=15):
    end = clock() + timeout
    gap = 0
    last = clock()
    while True:
        pixels = v.pixels(box)
        now = clock()
        gap = max(gap, now - last)
        if pixels == expected:
            return now, gap
        if now > end:
            raise TimeoutError(f"No pixel match for {box}")
        last = now
        sleep(0.0005)


def record(out, metric, i, start, stop):
    now, gap = stop
    out(
        {
            "metric": metric,
            "trial": i,
            "ms": (now - start) * 1000,
            "max_poll_ms": gap * 1000,
        }
    )


def templates(v, home, names):
    images = {}
    for name in names:
        with launch(v, name):
            sleep(7 if name in MEDIUM else 0.85)
            before = v.pixels(BOX)
            v.key("x")
            sleep(0.18)
            after = v.pixels(BOX)
            if before == after:
                raise RuntimeError("No visible edit in " + name)
            images[name] = (before, after)
        sleep(0.12)
    if len({x for pair in images.values() for x in pair}) != 2 * len(names):
        raise RuntimeError("Reference states not unique")
    return images


def launches(v, home, args, out):
    states = templates(v, home, SMALL)
    for i in range(-5, 2 if args.quick else 50):
        for name in SMALL[:: 1 if i % 2 else -1]:
            with launch(v, name) as (start, pid):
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
                record(out, "launch." + name, i, start, stop)
            sleep(0.1)


def run(v, home, args, out):
    for i in range(200):
        start = clock()
        v.pixels(BOX)
        record(out, "capture", i, start, (clock(), 0))
    if args.task == "launch":
        launches(v, home, args, out)
    else:
        tasks[args.task](v, home, args, out)


def request(v, home, name):
    sp.run(
        [APP, home / name],
        cwd=home,
        env=v.env,
        check=True,
        timeout=10,
        stdout=sp.DEVNULL,
        stderr=sp.DEVNULL,
    )


def local_inputs(home, out):
    # Use disposable copies only. Keep paths and contents out of logs.
    for ext, env in (("py", "STC_PY"), ("tex", "STC_TEX")):
        path = Path(os.environ[env])
        data = path.read_bytes()
        if path.suffix == ".gz":
            data = gzip.decompress(data)
        (home / f"local.{ext}").write_bytes(data)
        out(
            {
                "metric": "local_input",
                "extension": ext,
                "bytes": len(data),
                "sha256": hashlib.sha256(data).hexdigest(),
            }
        )
    return ("local.py", "local.tex")


def opens(v, home, args, out):
    sources = local_inputs(home, out) if args.task == "local" else MEDIUM
    states = templates(v, home, [SMALL[0], *sources])
    with launch(v, SMALL[0]):
        base = states[SMALL[0]][0]
        until(v, base)
        for i in range(-5, 2 if args.quick else 50):
            for name in sources[:: 1 if i % 2 else -1]:
                before, after = states[name]
                start = clock()
                request(v, home, name)
                until(v, before)
                v.key("x")
                record(out, "open." + name, i, start, until(v, after))
                v.key(CTRL, "z")
                until(v, before)
                v.key(CTRL, "w")
                until(v, base)
                sleep(0.05)


def editing(v, home, args, out):
    states = templates(v, home, SMALL)
    for name in SMALL:
        for run_id in range(4 if not args.quick else 1):
            job = (
                workload(name, home, FIX, out)
                if args.task == "loaded"
                else nullcontext()
            )
            with launch(v, name), job:
                before, after = states[name]
                until(v, before)
                sleep(0.6)
                for i in range(-6, 20 if args.quick else 250):
                    start = clock()
                    v.key("BackSpace" if i % 2 else "x")
                    record(
                        out,
                        f"type.{name}.{run_id}",
                        i,
                        start,
                        until(v, before if i % 2 else after),
                    )
                    if i % 10 == 9:
                        sleep(0.06)
                if run_id == 0:
                    request(v, home, SMALL[1 - SMALL.index(name)])
                    target = states[SMALL[1 - SMALL.index(name)]][0]
                    until(v, target)
                    sleep(0.2)
                    for i in range(-6, 10 if args.quick else 50):
                        start = clock()
                        v.key(CTRL, "Tab")
                        record(
                            out,
                            "switch." + name,
                            i,
                            start,
                            until(v, target if i % 2 else before),
                        )
                        sleep(0.04)


def search(v, home, args, out):
    # Match result rows, excluding the query and its blinking caret.
    box = (222, 96, 180, 320)
    with launch(v, SMALL[0], project=True):
        sleep(4)
        v.key(CTRL, "p")
        sleep(0.3)
        for key in "probe":
            v.key(key)
        sleep(0.5)
        default = v.pixels(box)
        states = {}
        for key in "qz":
            v.key(key)
            sleep(0.5)
            states[key] = v.pixels(box)
            v.shot(home / f"{key}.png")
            v.key("BackSpace")
            until(v, default, box)
        if len({default, *states.values()}) != 3:
            raise ValueError("Search results not distinct")
        for i in range(-6, 10 if args.quick else 100):
            key = "qz"[i % 2]
            start = clock()
            v.key(key)
            record(out, "query", i, start, until(v, states[key], box))
            v.key("BackSpace")
            until(v, default, box)
            sleep(0.03)
        v.key("Escape")
        sleep(0.15)
        for key in "qz":
            v.key(CTRL, "p")
            sleep(0.2)
            v.key(CTRL, "a")
            for k in "probe" + key:
                v.key(k)
            until(v, states[key], box)
            v.key("Return")
            wait_window(
                v, "probe" + key + "_000_" + ("00" if key == "q" else "20") + ".py"
            )
            sleep(0.2)
        out({"metric": "top_hits", "confirmed": True})


tasks = {
    "local": opens,
    "loaded": editing,
    "open": opens,
    "editing": editing,
    "search": search,
}

if __name__ == "__main__":
    main()
