"""System load that runs through a whole benchmark task.

cpu   One busy process per logical CPU, like a parallel compile.
tools ty checking a Python folder and latexmk building the paper, in a loop.
io    A writer that rewrites 64 MiB and calls fsync, and a reader that streams
      the 10 MiB fixtures, so saves, journal syncs and file loads compete.

Both benchmark drivers accept --load with these names, so STC and Sublime run
under the same conditions. The STC driver also has loads inside the editor:
see stc.py.
"""

import os
import subprocess as sp
import sys
from contextlib import ExitStack, contextmanager

from load import workload

KINDS = ("cpu", "tools", "io")

BUSY = "while True:\n    pass\n"
WRITER = """
import os, sys
path = sys.argv[1]
block = os.urandom(1 << 20)
while True:
    with open(path, "wb") as f:
        for _ in range(64):
            f.write(block)
        f.flush()
        os.fsync(f.fileno())
"""
READER = """
import os, sys
while True:
    for path in sys.argv[1:]:
        with open(path, "rb") as f:
            os.posix_fadvise(f.fileno(), 0, 0, os.POSIX_FADV_DONTNEED)
            while f.read(1 << 20):
                pass
"""


@contextmanager
def processes(commands):
    started = [sp.Popen(c, stdout=sp.DEVNULL, stderr=sp.DEVNULL) for c in commands]
    try:
        yield started
    finally:
        for p in started:
            p.kill()
        for p in started:
            p.wait(timeout=5)


@contextmanager
def background(kinds, home, fixtures, out):
    kinds = [k for k in kinds if k in KINDS]
    with ExitStack() as stack:
        for kind in kinds:
            if kind == "cpu":
                count = os.cpu_count() or 1
                stack.enter_context(processes([[sys.executable, "-c", BUSY]] * count))
                out({"metric": "load", "kind": "cpu", "processes": count})
            elif kind == "tools":
                # Two loops: a type check and a LaTeX build, restarted as each finishes.
                stack.enter_context(workload("small.py", home, fixtures, out))
                stack.enter_context(workload("small.tex", home, fixtures, out))
                out({"metric": "load", "kind": "tools"})
            elif kind == "io":
                scratch = home / "io-load.bin"
                inputs = [fixtures / "source/medium.py", fixtures / "source/medium.tex"]
                stack.enter_context(
                    processes(
                        [
                            [sys.executable, "-c", WRITER, str(scratch)],
                            [sys.executable, "-c", READER, *map(str, inputs)],
                        ]
                    )
                )
                stack.callback(lambda: scratch.unlink(missing_ok=True))
                out({"metric": "load", "kind": "io"})
        yield
