"""External analysis and build jobs for the loaded editing trials."""

import os
import shutil
import subprocess as sp
import threading
from contextlib import contextmanager
from time import perf_counter


@contextmanager
def workload(name, home, fixtures, out):
    if name.endswith(".py"):
        ty = os.environ.get("TY", "ty")
        version = sp.check_output([ty, "--version"], text=True).strip()
        folder = home / "analysis"
        folder.mkdir(exist_ok=True)
        for i in range(8):
            shutil.copy(fixtures / "source/small.py", folder / f"test{i}.py")
        (folder / "ty.toml").write_text("")
        cmd = [ty, "check", "--config-file", "ty.toml", "."]
    else:
        folder = home / "paper"
        shutil.copytree(fixtures / "paper", folder, dirs_exist_ok=True)
        version = sp.check_output(["latexmk", "-v"], text=True).strip()
        cmd = [
            "latexmk",
            "-norc",
            "-gg",
            "-pdf",
            "-interaction=nonstopmode",
            "-file-line-error",
            "-synctex=1",
            "-no-shell-escape",
            "main.tex",
        ]
    stop = threading.Event()
    samples = []
    failed = []

    def worker():
        while not stop.is_set():
            start = perf_counter()
            try:
                sp.run(cmd, cwd=folder, stdout=sp.DEVNULL, check=True, timeout=60)
            except (sp.SubprocessError, OSError) as exc:
                failed.append(exc)
                break
            samples.append(round(1000 * (perf_counter() - start), 2))

    thread = threading.Thread(target=worker)
    thread.start()
    try:
        yield
    finally:
        stop.set()
        thread.join()
        if failed:
            raise failed[0]
        if not samples:
            raise RuntimeError("No completed background jobs")
        out({"metric": "background", "version": version, "durations_ms": samples})
