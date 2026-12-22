"""Files that are not UTF-8: opening, saving, searching, recovery and large files.

Runs every test, or those named on the command line.
"""

import os
import signal
import subprocess as sp
import sys

from latex import command
from workflow import CTRL, SHIFT, configure, desktop, journals, sleep, start, type_text, wait_for

LATIN = "caf\xe9 \x93quoted\x94 \x81\n".encode("latin-1") * 3
WIDE = b"\xff\xfe" + "wide é λ 😀\r\nline\r\n".encode("utf-16-le")


def copied(v):
    out = sp.run(["xclip", "-o", "-selection", "clipboard"], env=v.env, timeout=30, capture_output=True)
    return out.stdout


def round_trip(v, home):
    """Each file keeps its encoding through an edit, and binary files stay closed."""
    configure(home)
    (home / "latin.txt").write_bytes(LATIN)
    (home / "wide.txt").write_bytes(WIDE)
    (home / "big.txt").write_bytes(b"\xfe\xff" + "end".encode("utf-16-be"))
    (home / "a.bin").write_bytes(b"\x89PNG\0\1\2")
    with start(v, home, [home / "latin.txt"], "latin.txt", fresh=True) as app:
        app.save()
        assert (home / "latin.txt").read_bytes() == LATIN
        v.key(CTRL, "Home")
        type_text(v, "x")
        app.save()
        assert (home / "latin.txt").read_bytes() == b"x" + LATIN
    with start(v, home, [home / "wide.txt"], "wide.txt", fresh=True) as app:
        v.key(CTRL, "Home")
        type_text(v, "x")
        app.save()
        assert (home / "wide.txt").read_bytes() == b"\xff\xfex\0" + WIDE[2:]
        command(v, "save with encoding utf-8 with")
        app.wait("saved bytes=", count=2)
        assert (home / "wide.txt").read_bytes() == b"\xef\xbb\xbfx" + WIDE[2:].decode("utf-16-le").encode()
    with start(v, home, [home / "big.txt"], "big.txt", fresh=True) as app:
        v.key(CTRL, "End")
        type_text(v, "x")
        app.save()
        assert (home / "big.txt").read_bytes() == b"\xfe\xff" + "endx".encode("utf-16-be")
    with start(v, home, [home / "a.bin"], fresh=True) as app:
        app.wait("This is a binary file")
    print("round_trip: Windows-1252 and UTF-16 survive edits; binary files do not open")


def convert(v, home):
    """A character that the encoding lacks saves the file as UTF-8, and says so."""
    configure(home, "fallback_encoding=ISO-8859-2\n")
    f = home / "pl.txt"
    f.write_bytes("źdźbło\n".encode("iso8859-2"))
    with start(v, home, [f], "pl.txt", fresh=True) as app:
        v.key(CTRL, "End")
        type_text(v, "x")
        app.save()
        assert f.read_bytes() == "źdźbło\nx".encode("iso8859-2")
        sp.run(["xclip", "-selection", "clipboard"], input="λ".encode(), env=v.env, check=True)
        v.key(CTRL, "v")
        sleep(0.2)
        app.save()
        assert f.read_bytes() == "źdźbło\nxλ".encode()
        app.wait("lacks some of its characters, so it was saved as UTF-8")
        v.key("BackSpace")
        command(v, "save with encoding iso-8859-15")
        app.wait("lacks some of its characters", count=2)  # ź is not in it either.
        assert f.read_bytes() == "źdźbło\nx".encode()
    print("convert: another fallback, and UTF-8 when a character does not fit")


def recovery(v, home):
    """Unsaved text comes back after a crash and is still saved in its encoding."""
    configure(home)
    f = home / "latin.txt"
    f.write_bytes(LATIN)
    with start(v, home, [f], "latin.txt", fresh=True) as app:
        v.key(CTRL, "Home")
        type_text(v, "new")
        wait_for(lambda: journals(home), "no journal")
        sleep(0.8)
        app.process.send_signal(signal.SIGKILL)
        app.process.wait()
    with start(v, home, [], "latin.txt") as app:
        app.wait("recovered latin.txt conflict=0")
        app.save()
        assert f.read_bytes() == b"new" + LATIN, f.read_bytes()
        # The journal can outlive a save that was already complete.
        v.key(CTRL, "Home")
        assert not journals(home)
        type_text(v, "x")
        wait_for(lambda: journals(home), "no journal")
        sleep(0.8)
        f.write_bytes(b"xnew" + LATIN)
        app.process.send_signal(signal.SIGKILL)
        app.process.wait()
    with start(v, home, [], "latin.txt") as app:
        app.wait("recovered latin.txt saved=1")
    print("recovery: after a crash, with the encoding kept")


def project(v, home):
    """Find in Files and the marks for changed lines read the same text as the editor."""
    configure(home)
    root = home / "p"
    root.mkdir()
    (root / "latin.txt").write_bytes(b"one\n" + LATIN)
    (root / "wide.txt").write_bytes(b"\xff\xfe" + "one\r\ncafé\r\n".encode("utf-16-le"))
    (root / "utf.txt").write_text("one\ncafé\n")
    git = ["git", "-c", "user.name=t", "-c", "user.email=t@example.com"]
    for args in (["init", "-q"], ["add", "."], ["commit", "-qm", "x"]):
        sp.run(git + args, cwd=root, check=True, env=os.environ | {"HOME": str(home)})
    with start(v, home, [root, root / "latin.txt"], "latin.txt", fresh=True) as app:
        app.wait("changes latin.txt against=git added=0 modified=0 removed=0")
        sp.run(["xclip", "-selection", "clipboard"], input="café".encode(), env=v.env, check=True)
        v.key(CTRL, SHIFT, "f")
        sleep(0.3)
        type_text(v, "caf")
        v.key(CTRL, "a")
        v.key(CTRL, "v")
        sleep(0.2)
        v.key("Return")
        app.wait("5 matches in 3 files")
        v.key(CTRL, SHIFT, "f")
        sleep(0.2)
        v.key(CTRL, "a")
        type_text(v, "one")
        v.key("Return")
        app.wait("3 matches in 3 files")
    print("project: searches and change marks decode files too")


def large(v, home):
    """A file over the old 128 MiB limit opens, edits and saves."""
    configure(home)
    f = home / "large.txt"
    line = b"%08d the quick brown fox jumps over the lazy dog, again and again\n"
    with f.open("wb") as out:
        for part in range(5):
            out.write(b"".join(line % i for i in range(part * 500_000, (part + 1) * 500_000)))
    size = f.stat().st_size
    assert size > 160 << 20
    with start(v, home, [f], "large.txt", fresh=True) as app:
        app.wait("Large file", timeout=30)
        v.key(CTRL, "End")
        type_text(v, "x")
        app.save(timeout=30)
        assert f.stat().st_size == size + 1
        with f.open("rb") as saved:
            saved.seek(-2, 2)
            assert saved.read() == b"\nx"
        # Found from the start, across the place edited last, ignoring case.
        type_text(v, " needle")
        for _ in range(3):
            v.key("Left")
        v.key("q")
        v.key("BackSpace")
        for start_key, forward in (("Home", True), ("Home", False)):
            v.key(CTRL, start_key)
            v.key(CTRL, "f")
            v.key(CTRL, "a")
            type_text(v, "NEEDLE")
            if not forward:
                v.key(SHIFT, "Return")
            v.key("Escape")
            sleep(0.2)
            v.key(CTRL, "c")
            wait_for(lambda: copied(v) == b"needle", lambda: copied(v), 20)
            sp.run(["xclip", "-selection", "clipboard"], input=b"", env=v.env, check=True)
    print("large: 165 MiB opened, edited, searched and saved")


TESTS = [round_trip, convert, recovery, project, large]


def run():
    wanted = set(sys.argv[1:])
    for test in TESTS:
        if wanted and test.__name__ not in wanted:
            continue
        with desktop() as (v, home):
            v.env.update(STC_TRACE="1")
            print(test.__name__, flush=True)
            test(v, home)
    print("Encoding tests passed")


if __name__ == "__main__":
    run()
