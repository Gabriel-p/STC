"""Files that are not UTF-8: opening, saving, searching, recovery and large files.

Runs every test, or those named on the command line.
"""

import os
import signal
import subprocess as sp
import sys

from editor import put
from latex import command
from python import dirty
from workflow import ALT, CTRL, SHIFT, configure, desktop, journals, sleep, start, type_text, wait_for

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
        put(v, "λ")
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


def asked_meanwhile(v, home):
    """Save with Encoding during a save counts, and after Cancel or a failed save the file keeps its encoding."""
    configure(home, keymap="encoding_utf_8_bom=ctrl+alt+b\nencoding_utf_16_le=ctrl+alt+l\n")
    bom = b"\xef\xbb\xbf"
    f = home / "e.txt"
    text = b"one two three four\n" * (3 << 20)
    for keys in (["b"], ["b", "s"], ["s", "b"], ["l", "b"]):
        f.write_bytes(text)
        with start(v, home, [f], "e.txt", fresh=True) as app:
            app.wait("message Large file", timeout=20)
            sleep(0.3)
            v.key("x")
            app.wait("edit us=", timeout=10)
            sleep(0.2)
            v.key(CTRL, "s")
            for key in keys:
                v.key(CTRL, "s") if key == "s" else v.key(CTRL, ALT, key)
            app.wait("saved bytes=", timeout=30, count=2)
            sleep(0.5)
            assert f.stat().st_size == len(text) + 4, (keys, f.stat().st_size - len(text))
            with f.open("rb") as file:
                assert file.read(7) == bom + b"xone", keys
            v.key("y")
            app.save()  # And it stays.
            with f.open("rb") as file:
                assert file.read(7) == bom + b"xyon", keys
    # Cancelled at a question: the text and the encoding are those of before.
    small, link = home / "small.txt", home / "link.txt"
    small.write_text("one\n")
    os.link(small, link)
    with start(v, home, [small], "small.txt", fresh=True) as app:
        app.wait("menus filled")
        v.key(CTRL, ALT, "b")
        app.wait("has other hard links")
        sleep(0.3)
        v.key("Escape")
        app.wait("answer 0")
        assert small.read_bytes() == b"one\n"
        link.unlink()
        v.key("y")
        app.save()
        assert small.read_bytes() == b"yone\n", small.read_bytes()
        # Accepted, it is the new one.
        os.link(small, link)
        v.key(CTRL, ALT, "b")
        app.wait("has other hard links", count=2)
        sleep(0.3)
        v.key(ALT, "a")
        app.wait("saved bytes=", count=2)
        assert small.read_bytes() == bom + b"yone\n", small.read_bytes()
        v.key("z")
        app.save()
        assert small.read_bytes() == bom + b"yzone\n", small.read_bytes()
        # A folder that takes no files.
        inside = home / "closed"
        inside.mkdir()
    shut = inside / "s.txt"
    shut.write_text("one\n")
    with start(v, home, [shut], "s.txt", fresh=True) as app:
        app.wait("menus filled")
        inside.chmod(0o500)
        shut.chmod(0o400)
        v.key(CTRL, ALT, "b")
        app.wait("dialog Could not save")
        sleep(0.3)
        v.key("Return")
        sleep(0.3)
        inside.chmod(0o700)
        shut.chmod(0o600)
        v.key("y")
        app.save()
        assert shut.read_bytes() == b"yone\n", shut.read_bytes()
    print("asked_meanwhile: during a save, after Cancel, and when the file cannot be written")


def line_ends(v, home):
    """Undo and Redo of a conversion also take the line ends of what is typed next with them, and so does a recovered text."""
    configure(home, keymap="line_endings_crlf=ctrl+alt+w\nline_endings_lf=ctrl+alt+u\n")
    f = home / "e.txt"
    lf, crlf = b"one\ntwo\nthree\n", b"one\r\ntwo\r\nthree\r\n"

    def typed(app, want, what):
        """Enter in the first line."""
        v.key(CTRL, "Home")
        v.key("End")
        v.key("Return")
        v.key("x")
        app.save()
        assert f.read_bytes() == want, (what, f.read_bytes())

    for before, after, key in ((lf, crlf, "w"), (crlf, lf, "u"), (b"one\r\ntwo\nthree\r\n", lf, "u")):
        with_x = [text.replace(b"one", b"one" + end + b"x", 1) for text, end in ((before, before[3:-1].split(b"t")[0]), (after, after[3:-1].split(b"t")[0]))]
        for steps, want in (([], with_x[1]), ([(CTRL, "z")], with_x[0]), ([(CTRL, "z"), (CTRL, "y")], with_x[1]),
                            ([(CTRL, "z"), (CTRL, "y"), (CTRL, "z")], with_x[0])):
            f.write_bytes(before)
            with start(v, home, [f], "e.txt", fresh=True) as app:
                app.wait("menus filled")
                v.key(CTRL, ALT, key)
                for keys in steps:
                    sleep(0.1)
                    v.key(*keys)
                sleep(0.2)
                typed(app, want, (before, steps))
    # A text without line ends has nothing to convert, and is not unsaved by it.
    f.write_bytes(b"one")
    with start(v, home, [f], "e.txt", fresh=True) as app:
        app.wait("menus filled")
        v.key(CTRL, ALT, "w")
        sleep(0.3)
        assert not dirty(v, "e.txt")
        typed(app, b"one\r\nx", "one line")
    # The journal has the kind as well, also when it was begun before the conversion.
    for undo, want in ((False, b"one\r\nx\r\n"), (True, b"one\nx\n")):
        f.write_bytes(lf)
        with start(v, home, [f], "e.txt", fresh=True) as app:
            app.wait("menus filled")
            v.key(CTRL, "End")
            v.key("a")
            wait_for(lambda: journals(home), "no journal")
            v.key(CTRL, ALT, "w")
            if undo:
                sleep(1.5)
                v.key(CTRL, "z")
            sleep(1.8)
            app.process.send_signal(signal.SIGKILL)
            app.process.wait()
        with start(v, home, [], "e.txt") as app:
            app.wait("recovered e.txt")
            v.key(CTRL, "Home")
            v.key("End")
            v.key("Return")
            v.key("x")
            app.save()
            assert f.read_bytes().startswith(want), (undo, f.read_bytes())
    print("line_ends: with Undo and Redo, in both directions, and after a crash")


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
        put(v, "café")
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
            put(v, b"")
    print("large: 165 MiB opened, edited, searched and saved")


def restored_ends(v, home):
    """Restore of an earlier version brings its line ends back for what is typed and pasted next, with Undo and Redo."""
    configure(home, keymap="line_endings_crlf=ctrl+alt+w\nline_endings_lf=ctrl+alt+u\n")
    f = home / "r.txt"
    lf, crlf = b"one\ntwo\nthree\n", b"one\r\ntwo\r\nthree\r\n"
    for first, other, key in ((lf, crlf, "w"), (crlf, lf, "u")):
        for steps, now in (([], first), (["z"], other), (["z", "y"], first)):
            f.write_bytes(first)
            with start(v, home, [f], "r.txt", fresh=True) as app:
                app.wait("menus filled")
                v.key(CTRL, ALT, key)
                sleep(0.2)
                app.save()
                assert f.read_bytes() == other
                app.wait("history kept r.txt")
                command(v, "file local history")
                app.wait("history listed 2")
                sleep(0.4)
                v.key("Down")
                v.key("Return")
                sleep(0.4)
                v.key("Down")
                v.key("Return")
                app.wait("message The text is that of ")
                sleep(0.2)
                for step in steps:
                    v.key(CTRL, step)
                    sleep(0.2)
                end = b"\n" if now is lf else b"\r\n"
                v.key(CTRL, "Home")
                v.key("End")
                v.key("Return")
                v.key("x")
                put(v, "p\nq")
                v.key(CTRL, "v")
                sleep(0.3)
                app.save()
                assert f.read_bytes() == now.replace(b"one", b"one" + end + b"xp" + end + b"q"), (first, steps, f.read_bytes())
                app.process.kill()
    print("restored_ends: in both directions, with Undo and Redo")


TESTS = [round_trip, convert, asked_meanwhile, line_ends, restored_ends, recovery, project, large]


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
