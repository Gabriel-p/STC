"""Check large-file navigation, undo and in-place saves of large copies."""

import hashlib
import json
import shutil
import time

from editor import CTRL, b, clock, desktop, launch, wait_for


def checksum(path):
    with path.open("rb") as f:
        return hashlib.file_digest(f, "sha256").hexdigest()


def stress():
    with desktop() as (v, home):
        log = home / "trace"
        v.env.update(STC_TRACE="1")
        for file in ("source/medium.py", "source/medium.tex", "stress/large.txt"):
            source = b.FIX / file
            name = source.name
            dest = home / name
            shutil.copyfile(source, dest)
            with log.open("w") as trace, launch(v, home, name, trace) as (start, pid):
                wait_for(lambda: "frame " in log.read_text(), "first frame", 15)
                if name.endswith((".py", ".tex")):
                    wait_for(lambda: "italics on" in log.read_text(), "italics")
                    time.sleep(0.2)
                initial = clock()
                top = v.pixels((40, 45, 340, 90))
                v.key(CTRL, "End")
                wait_for(
                    lambda top=top: v.pixels((40, 45, 340, 90)) != top,
                    "jump to EOF",
                    15,
                )
                end = clock()
                v.key(CTRL, "Home")
                wait_for(
                    lambda top=top: v.pixels((40, 45, 340, 90)) == top,
                    "return to start",
                    15,
                )
                v.key("x")
                wait_for(lambda: "edit us=" in log.read_text(), "insert")
                v.key(CTRL, "z")
                wait_for(lambda top=top: v.pixels((40, 45, 340, 90)) == top, "undo")
                v.key(CTRL, "s")
                wait_for(lambda: "saved bytes" in log.read_text(), "save", 15)
                assert checksum(dest) == checksum(source)
                print(
                    json.dumps(
                        {
                            "name": name,
                            "first_ms": round((initial - start) * 1000),
                            "end_ms": round((end - initial) * 1000),
                            "saved_sha256": checksum(dest),
                            "pss_kib": b.resources(pid)["pss_kib"],
                        }
                    ),
                    flush=True,
                )
                dest.unlink()
                assert not [p for p in home.iterdir() if ".stc-" in p.name]


if __name__ == "__main__":
    stress()
