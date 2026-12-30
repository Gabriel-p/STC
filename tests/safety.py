"""Unsaved text when something fails, or when Undo and typing meet a save.

undo_in_save: what is on the disk and on the screen differ, so the tab must not
be clean, whether Undo comes during the save or long after it. no_folder: STC
cannot keep unsaved text, says so, and asks before quitting. The others: text
left by an earlier STC whose log cannot be written, a file there is no memory
for, a save and a copy there is none for, the mark in the bottom bar, and files
that only look like STC's temporary ones.
"""

import gzip
import os
import re
import resource
import signal
import sys
from pathlib import Path

from editor import APP, CTRL, desktop, sleep, wait_for
from project import command
from projects import focus
from python import FAKE, dirty, python_settings, titles
from workflow import ALT, SHIFT, configure, journals, start, type_text

import display
from display import wait_window


def same(app, v, path, clean):
    """The tab's mark tells whether the screen has what the disk has."""
    wait_for(lambda: dirty(v, path.name) != clean, f"{path.name}: dirty={dirty(v, path.name)}\n{app.text()[-1500:]}")
    text = app.clipboard().decode()
    assert (text == path.read_text()) == clean, (text, path.read_text())
    return text


def undo_in_save(v, home):
    configure(home)
    for i in range(4):
        path = home / f"plain{i}.txt"
        path.write_text("first\nsecond\n")
        with start(v, home, [path], path.name, fresh=True) as app:
            sleep(0.15)
            v.key("Delete")
            app.wait("edit us=")
            v.key(CTRL, "s")
            v.key(CTRL, "z")
            app.wait("saved bytes=")
            # Undo came during the save, or before or after it on a busy machine.
            sleep(0.3)
            clean = app.clipboard().decode() == path.read_text()
            same(app, v, path, clean)
            assert bool(journals(home)) != clean, journals(home)
            if not clean:
                # Redo comes back to what was saved, and the text on the screen survives a restart.
                v.key(CTRL, SHIFT, "z")
                same(app, v, path, True)
                v.key(CTRL, "z")
                same(app, v, path, False)
            v.key(CTRL, "q")
            assert app.process.wait(timeout=10) == 0
        with start(v, home, [], path.name) as app:
            same(app, v, path, clean)

    # The fake Ruff takes half a second, so the save is still running below.
    python_settings(home, type_checker="none", ruff_command=FAKE, format_on_save="true", sort_imports_on_save="false", format_timeout_ms="2000")
    v.env["FAKE_LSP_DELAY_MS"] = "500"
    path = home / "slow.py"
    path.write_text("v = 1\n")
    with start(v, home, [path], "slow.py", fresh=True) as app:
        app.wait("lsp Ruff ready")
        sleep(0.15)
        v.key("x")
        sleep(0.1)
        v.key(CTRL, "s")
        app.wait("message Formatting")
        sleep(0.1)
        v.key("End")
        v.key("y")
        app.wait("saved bytes=")
        assert path.read_text() == "xv = 1\n"
        assert same(app, v, path, False) == "xv = 1y\n"
        v.key(CTRL, "z")
        assert same(app, v, path, True) == "xv = 1\n"
        v.key(CTRL, "z")
        assert same(app, v, path, False) == "v = 1\n"
        # Other text in the place of what was saved: Undo cannot reach that any more.
        v.key(CTRL, "Home")
        v.key("w")
        assert same(app, v, path, False) == "wv = 1\n"
        v.key(CTRL, "z")
        assert same(app, v, path, False) == "v = 1\n"
        # Undone during the save, closing asks.
        v.key(CTRL, "Home")
        v.key("z")
        sleep(0.1)
        v.key(CTRL, "s")
        app.wait("message Formatting", count=2)
        sleep(0.1)
        v.key(CTRL, "z")
        app.wait("saved bytes=", count=2)
        assert same(app, v, path, False) == "v = 1\n"
        v.key(CTRL, "w")
        app.wait("dialog Save changes")
        sleep(0.2)
        v.key("Escape")
    del v.env["FAKE_LSP_DELAY_MS"]
    print("undo_in_save: a tab is clean only with the text that is on the disk")


def failed_save(v, home):
    configure(home)
    path = home / "locked/note.txt"
    path.parent.mkdir()
    path.write_text("one\n")
    with start(v, home, [path], "note.txt", fresh=True) as app:
        sleep(0.15)
        v.key("x")
        sleep(0.1)
        path.parent.chmod(0o500)
        v.key(CTRL, "s")
        app.wait("dialog Could not save")
        sleep(0.2)
        v.key("Return")
        sleep(0.2)
        same(app, v, path, False)
        v.key(CTRL, "z")  # Back to what was opened, which is still there.
        same(app, v, path, True)
        path.parent.chmod(0o700)
        v.key(CTRL, SHIFT, "z")
        same(app, v, path, False)
        app.save()
        same(app, v, path, True)
        v.key(CTRL, "z")
        same(app, v, path, False)
    print("failed_save: what was not saved is still marked, and Undo finds the text on the disk")


def no_folder(v, home):
    configure(home)
    recovery = home / ".local/state/stc/recovery"
    recovery.mkdir(parents=True)
    recovery.chmod(0o500)
    path = home / "notes.txt"
    path.write_text("one\n")
    try:
        with start(v, home, [path], "notes.txt") as app:
            app.wait("Unsaved text is not protected, so save often")
            app.wait("unkept Unsaved text is not protected")
            v.key("x")
            app.wait("edit us=")
            v.key(CTRL, "q")
            app.wait("dialog Save changes to 1 file")
            sleep(0.2)
            v.key("Escape")
            app.wait("answer 0")
            sleep(0.2)
            assert app.process.poll() is None and path.read_text() == "one\n"
            v.key(CTRL, "q")
            app.wait("dialog Save changes to 1 file", count=2)
            sleep(0.2)
            v.key(ALT, "s")
            assert app.process.wait(timeout=10) == 0
        assert path.read_text() == "xone\n"
        # Nothing is asked without changes.
        with start(v, home, [path], "notes.txt") as app:
            sleep(0.2)
            v.key(CTRL, "q")
            assert app.process.wait(timeout=10) == 0
    finally:
        recovery.chmod(0o700)
    with start(v, home, [path], "notes.txt") as app:
        sleep(0.3)
        assert "not protected" not in app.text()
    print("no_folder: STC says that it cannot keep unsaved text, and asks before quitting")


def locked_log(v, home):
    configure(home)
    path = home / "notes.txt"
    path.write_text("one\n")
    with start(v, home, [path], "notes.txt", fresh=True) as app:
        v.key("x")
        app.wait("edit us=")
        v.key(CTRL, "q")
        assert app.process.wait(timeout=10) == 0
    for text, key in (("yxone\n", "y"), ("zyxone\n", "z")):
        log = next((home / ".local/state/stc/recovery").rglob("*.log"))
        log.chmod(0o400)
        with start(v, home, [path], "notes.txt") as app:
            app.wait("recovered notes.txt")
            v.key(CTRL, "Home")
            v.key(key)
            app.wait("edit us=")
            if key == "z":  # As at a logout, which asks nothing.
                sleep(1.3)
                app.process.send_signal(signal.SIGTERM)
            else:
                v.key(CTRL, "q")
            app.process.wait(timeout=10)
            assert "not protected" not in app.text() and "dialog" not in app.text(), app.text()[-1500:]
        with start(v, home, [path], "notes.txt") as app:
            app.wait("recovered notes.txt")
            assert app.clipboard().decode() == text
            v.key(CTRL, "q")
            assert app.process.wait(timeout=10) == 0
    print("locked_log: edits after a recovery are kept although the old log takes none")


def unread_log(v, home):
    configure(home)
    path = home / "notes.txt"
    path.write_text("one\n")
    with start(v, home, [path], "notes.txt", fresh=True) as app:
        for key in "xyz":
            v.key(key)
            app.wait("edit us=")
            sleep(1.2)
        v.key(CTRL, "q")
        assert app.process.wait(timeout=10) == 0
    state = home / ".local/state/stc"

    def log():
        return next((state / "recovery").rglob("*.log"))

    whole = log().read_bytes()
    log().chmod(0o200)
    with start(v, home, [], "notes.txt") as app:
        app.wait("message notes.txt: The last edits cannot be read (permission denied). All of it is kept in ")
        v.key(CTRL, "q")
        assert app.process.wait(timeout=10) == 0
    log().chmod(0o600)
    assert log().read_bytes() == whole
    with start(v, home, [], "notes.txt") as app:
        app.wait("recovered notes.txt")
        assert app.clipboard().decode() == "xyzone\n"
        v.key(CTRL, "q")
        assert app.process.wait(timeout=10) == 0
    # One wrong byte in the first edit after the checkpoint.
    data = bytearray(log().read_bytes())
    data[8 + 17] ^= 1
    log().write_bytes(data)
    with start(v, home, [], "notes.txt") as app:
        app.wait("message The last edits of notes.txt could not be recovered: the file with them is damaged and kept as ")
        kept = list((state / "damaged").iterdir())
        assert len(kept) == 1 and kept[0].read_bytes() == data
        assert app.clipboard().decode() == "xone\n"
    print("unread_log: edits that cannot be read stay on the disk, and STC says so")


def no_memory(v, home):
    configure(home)
    path = home / "small.txt"
    path.write_text("one\n")
    big = home / "big.txt"
    big.write_bytes(b"0123456789abcde\n" * 65536 * 90)
    size = big.stat().st_size
    with start(v, home, [path, big], "big.txt", fresh=True) as app:
        app.wait("menus filled")
        sleep(0.6)
        with big.open("ab") as f:
            f.write(b"more\n")
        v.key(CTRL, SHIFT, "p")
        sleep(0.4)
        type_text(v, "revert")
        pages = int(Path(f"/proc/{app.process.pid}/statm").read_text().split()[0])
        limit = pages * os.sysconf("SC_PAGE_SIZE") + 30 * 1024 * 1024
        resource.prlimit(app.process.pid, resource.RLIMIT_AS, (limit, resource.RLIM_INFINITY))
        v.key("Return")
        app.wait("message big.txt: There is not enough memory to open it.")
        assert "Reloaded" not in app.text()
        held = [os.readlink(fd) for fd in Path(f"/proc/{app.process.pid}/fd").iterdir() if fd.is_symlink()]
        assert str(big) not in held, "the refused file is still open"
        resource.prlimit(app.process.pid, resource.RLIMIT_AS, (resource.RLIM_INFINITY, resource.RLIM_INFINITY))
        v.key(CTRL, "Home")
        v.key(SHIFT, "End")
        v.key(CTRL, "c")
        sleep(0.2)
        from editor import selected
        assert selected(v, "clipboard") == b"0123456789abcde", "the text that was open is gone"
    assert big.stat().st_size == size + 5
    print("no_memory: a file that does not fit is refused, and the text that was open stays")


def held(app, room):
    """Lets STC take that many bytes more than it has, or any."""
    limit = resource.RLIM_INFINITY
    if room is not None:
        limit = int(Path(f"/proc/{app.process.pid}/statm").read_text().split()[0]) * os.sysconf("SC_PAGE_SIZE") + room
    resource.prlimit(app.process.pid, resource.RLIMIT_AS, (limit, resource.RLIM_INFINITY))


def low_memory(v, home):
    configure(home)
    big = home / "big.txt"
    line = b"0123456789abcde\n"
    big.write_bytes(line * 65536 * 96)
    size = big.stat().st_size
    with start(v, home, [big], "big.txt", fresh=True) as app:
        app.wait("menus filled")
        sleep(0.8)
        held(app, 32 << 20)
        v.key("x")
        app.wait("message Unsaved changes to big.txt are not protected against a crash: there is not enough memory", 15)
        app.wait("unkept Unsaved changes to big.txt")
        v.key("y")
        v.key(CTRL, "s")
        app.wait("dialog Could not save")
        sleep(0.2)
        v.key("Return")
        sleep(0.2)
        assert "There is not enough memory to save it." in app.text(), app.text()[-600:]
        assert app.process.poll() is None and big.stat().st_size == size
        assert dirty(v, "big.txt")
        v.key(CTRL, "q")  # It cannot be kept for the next start either.
        app.wait("dialog Unsaved changes cannot be kept")
        sleep(0.2)
        v.key("Escape")
        sleep(0.2)
        assert app.process.poll() is None
        assert app.text().count("message Unsaved changes to big.txt are not protected") == 1, "said more than once"
        held(app, None)
        app.wait("unkept none", 25)  # Without a key.
        v.key(CTRL, "s")
        app.wait("saved bytes=", 15)
        sleep(0.2)
        assert not dirty(v, "big.txt")
        v.key(CTRL, "q")
        assert app.process.wait(timeout=15) == 0
    with big.open("rb") as f:
        assert f.read(6) == b"xy0123" and big.stat().st_size == size + 2
    print("low_memory: what cannot be copied stays open, marked and unsaved until there is room")


def marked(v, home):
    """The mark in the bottom bar stays while the recovery folder takes nothing."""
    configure(home)
    path = home / "notes.txt"
    path.write_text("one\n")
    with start(v, home, [path], "notes.txt", fresh=True) as app:
        app.wait("menus filled")
        sleep(0.3)
        own = next(p.parent for p in (home / ".local/state/stc/recovery").rglob("lock"))
        own.chmod(0o500)
        try:
            v.key("x")
            app.wait("unkept Unsaved changes to notes.txt", 5)
            v.key("y")
            sleep(2.5)
            assert app.text().count("message Unsaved changes to notes.txt") == 1, app.text()[-600:]
            assert "unkept none" not in app.text()
        finally:
            own.chmod(0o700)
        app.wait("unkept none", 20)
        app.process.kill()
        app.process.wait()
    with start(v, home, [path], "notes.txt") as app:
        sleep(0.4)
        assert app.clipboard() == b"xyone\n", app.clipboard()
    print("marked: text that cannot be kept is marked until it is")


def queued_saves(v, home):
    """Ctrl+S during a save writes the text of that moment, and not what is typed before its turn."""
    configure(home, "trim_trailing_white_space_on_save=true\nensure_newline_at_eof_on_save=true\n")
    large = home / "large.txt"
    line = "one two three\n"
    count = 6 << 20
    limit = 90 if "asan" in str(APP) else 20
    large.write_text(line * count)
    with start(v, home, [large], "large.txt", fresh=True) as app:
        app.wait("menus filled")
        app.wait("message Large file", 20)
        sleep(0.5)
        v.key("x")
        app.wait("edit us=")
        v.key(CTRL, "s")
        v.key("y")
        v.key(CTRL, "s")
        v.key("z")
        app.wait("saved bytes=", limit, count=2)
        sleep(0.5)
        with large.open() as f:
            assert f.readline() == "xyone two three\n"
        assert large.stat().st_size == len(line) * count + 2
        assert dirty(v, "large.txt")
        # Without typing on, the second is for the text that is being written.
        app.save(timeout=limit)
        saves = app.saves()
        v.key("w")
        v.key(CTRL, "s")
        v.key(CTRL, "s")
        app.wait("saved bytes=", limit, count=saves + 1)
        sleep(1)
        assert app.saves() == saves + 1 and not dirty(v, "large.txt")

    # With Ruff, which is still starting. The newer text is there after a restart too.
    python_settings(home, type_checker="none", ruff_command=FAKE, format_on_save="true", sort_imports_on_save="false", format_timeout_ms="4000",
                    trim_trailing_white_space_on_save="true", ensure_newline_at_eof_on_save="true")
    v.env["FAKE_LSP_DELAY_MS"] = "900"
    path = home / "queued.py"
    for undone in (False, True):
        path.write_text("v = 1")
        with start(v, home, [path], "queued.py", fresh=True) as app:
            v.key("x")
            app.wait("edit us=")
            v.key(CTRL, "s")
            app.wait("save waits for Ruff")
            v.key("y")
            sleep(0.05)
            v.key(CTRL, "s")
            v.key(CTRL, SHIFT, "s")  # Its dialog comes after both saves.
            app.wait("message Save As opens once queued.py is saved.")
            if undone:  # And typed over: that step of the history is gone.
                v.key(CTRL, "z")
            v.key("z")
            app.wait("saved bytes=", 10, count=2)
            app.wait("dialog file")
            sleep(0.3)
            v.key("Escape")
            sleep(0.2)
            assert path.read_text() == "xyv = 1\n", path.read_text()
            assert "message Saved queued.py · not formatted: you typed on, and the newer text is not saved" in app.text(), app.text()[-2000:]
            assert "did not answer" not in app.text()
            assert dirty(v, "queued.py")
            now = app.clipboard().decode()
            assert now == ("xzv = 1" if undone else "xyzv = 1"), now
            v.key(CTRL, "q")
            assert app.process.wait(timeout=10) == 0
        with start(v, home, [], "queued.py") as app:
            assert app.clipboard().decode() == now
            assert dirty(v, "queued.py")
    v.env.pop("FAKE_LSP_DELAY_MS")

    # A step of the history that is on the disk is clean, also when Undo comes later.
    python_settings(home, type_checker="none", ruff_command=FAKE, format_on_save="true", sort_imports_on_save="false", format_timeout_ms="4000")
    v.env["FAKE_LSP_DELAY_MS"] = "700"
    path.write_text("v = 1\n")
    with start(v, home, [path], "queued.py", fresh=True) as app:
        v.key("x")
        app.wait("edit us=")
        v.key(CTRL, "s")
        app.wait("save waits for Ruff")
        v.key("End")
        v.key("y")
        sleep(0.05)
        v.key(CTRL, "s")
        v.key("Home")
        v.key("z")
        app.wait("saved bytes=", 10, count=2)
        same(app, v, path, False)
        v.key(CTRL, "z")
        same(app, v, path, True)
        assert path.read_text() == "xv = 1y\n"
        v.key(CTRL, "z")
        same(app, v, path, False)
    # Also when all is typed in one go, which Undo takes for one step.
    path.write_text("v = 1\n")
    with start(v, home, [path], "queued.py", fresh=True) as app:
        v.key("x")
        app.wait("edit us=")
        v.key(CTRL, "s")
        app.wait("save waits for Ruff")
        v.key("y")
        sleep(0.05)
        v.key(CTRL, "s")
        type_text(v, "zz")
        app.wait("saved bytes=", 10, count=2)
        sleep(0.2)
        for key, text, clean in ((None, "xyzz", False), ("z", "xy", True), ("z", "x", False), ("Z", "xy", True), ("Z", "xyzz", False), ("z", "xy", True)):
            if key:
                v.key(CTRL, SHIFT, "z") if key == "Z" else v.key(CTRL, "z")
            got = same(app, v, path, clean)
            assert got == text + "v = 1\n", (key, got, text)
        v.key(CTRL, "z")
        v.key("w")  # In the place of the saved step.
        same(app, v, path, False)
        v.key(CTRL, "z")
        same(app, v, path, False)
    v.env.pop("FAKE_LSP_DELAY_MS")
    print("queued_saves: each save has the text of its Ctrl+S")


def closing_in_save(v, home):
    """Close Tab, Quit and Save As during a save come one after the other, and none takes the text of an earlier Ctrl+S."""
    python_settings(home, type_checker="none", ruff_command=FAKE, format_on_save="true", sort_imports_on_save="false", format_timeout_ms="4000")
    v.env["FAKE_LSP_DELAY_MS"] = "900"
    path, other, copy = home / "closing.py", home / "other.txt", home / "copy.py"
    asks = "dialog Save changes to “closing.py” before closing?"

    def begin(app, more="y"):
        v.key("x")
        app.wait("edit us=")
        v.key(CTRL, "s")
        app.wait("save waits for Ruff")
        if more:
            v.key(more)
            sleep(0.05)

    def lines(app):
        """What happened, in order."""
        return [line.split(" bytes")[0].split(" to “")[0] for line in re.findall(r"^(?:dialog|answer|saved).*", app.text(), re.M)]

    def fresh():
        path.write_text("v = 1\n")
        other.write_text("o\n")
        copy.unlink(missing_ok=True)
        return start(v, home, [other, path], "closing.py", fresh=True)

    # The question comes after the save, about the newer text only.
    for answer, disk in (("d", "xv = 1\n"), ("s", "xyv = 1\n")):
        for wait in (0.0, 1.2):
            with fresh() as app:
                begin(app)
                sleep(wait)
                v.key(CTRL, "w")
                if not wait:
                    app.wait("message closing.py closes once it is saved.")
                    assert asks not in app.text()
                app.wait(asks, 8)
                assert path.read_text() == "xv = 1\n"
                sleep(0.2)
                v.key(ALT, answer)
                wait_for(lambda: path.read_text() == disk, lambda: path.read_text(), 8)
                wait_for(lambda: not dirty(v, "closing.py") and not any("closing.py" in t for t in titles(v)), lambda: str(titles(v)), 8)
                sleep(0.2)
                assert path.read_text() == disk and not journals(home)
    # Without newer text there is no question, and two closed at once both go.
    with fresh() as app:
        begin(app, "")
        command(v, "close all tabs")
        wait_for(lambda: path.read_text() == "xv = 1\n" and not any("closing.py" in t or "other.txt" in t for t in titles(v)), lambda: str(titles(v)), 8)
        assert "dialog Save" not in app.text()
    # A save that fails leaves the tab.
    with fresh() as app:
        begin(app)
        path.write_text("another\n")
        v.key(CTRL, "w")
        app.wait("dialog “closing.py” changed on disk", 8)
        sleep(0.3)
        v.key("Escape")
        sleep(0.8)
        assert asks not in app.text() and dirty(v, "closing.py")
        assert app.clipboard() == b"xyv = 1\n"
    # Save As goes before Close and before Quit; without a copy neither goes on.
    for how in ("w", "q"):
        for copied in (True, False):
            with fresh() as app:
                begin(app, "")
                v.key(CTRL, SHIFT, "s")
                app.wait("message Save As opens once closing.py is saved.")
                v.key(CTRL, how)
                app.wait("dialog file", 8)
                sleep(0.5)
                assert lines(app) == ["saved", "dialog file"], lines(app)
                assert app.process.poll() is None
                if copied:
                    v.key(CTRL, "a")
                    type_text(v, str(copy))
                    sleep(0.2)
                    v.key("Return")
                    wait_for(lambda: copy.exists() and copy.read_text() == "xv = 1\n", "no copy", 8)
                    if how == "q":
                        assert app.process.wait(timeout=10) == 0
                    else:
                        wait_for(lambda: any("other.txt" in t for t in titles(v)), lambda: str(titles(v)), 8)
                else:
                    v.key("Escape")
                    app.wait("message Save As was cancelled, so " + ("STC" if how == "q" else "closing.py") + " stays open.")
                    # And a save later on does not go on with it.
                    sleep(0.3)
                    v.key("z")
                    app.save()
                    sleep(0.5)
                    assert app.process.poll() is None and any("closing.py" in t for t in titles(v)), titles(v)
    v.env.pop("FAKE_LSP_DELAY_MS")

    # Quit asks for the name of new text. Cancelled there, a save later on is only a save.
    configure(home, "hot_exit=false\n")
    other.write_text("o\n")
    with start(v, home, [other], "other.txt", fresh=True) as app:
        v.key(CTRL, "n")
        sleep(0.3)
        type_text(v, "new")
        v.key(CTRL, "q")
        app.wait("dialog Save changes to 1 file")
        sleep(0.3)
        v.key(ALT, "s")
        app.wait("dialog file")
        sleep(0.5)
        v.key("Escape")
        sleep(0.3)
        v.key(ALT, "1")
        sleep(0.3)
        v.key("y")
        app.save()
        sleep(1)
        assert app.process.poll() is None, "it quit after a save"
        assert "dialog Save changes" not in app.text().split("saved bytes")[-1], "it asks to quit after a save"
    print("closing_in_save: the save, then Save As, then Close Tab or Quit")


def one_at_a_time(v, home):
    """What Quit, Close Tab and Revert wait for comes one after the other, and Cancel ends it."""
    configure(home, "hot_exit=false\n")
    task, first, second = home / "task.txt", home / "first.txt", home / "second.txt"

    def count(app, what):
        return len(re.findall("^" + re.escape(what), app.text(), re.M))

    def name(app, path, choosers):
        """Gives a name in the only chooser there is."""
        app.wait("dialog file", count=choosers)
        sleep(1)
        assert count(app, "dialog file") == choosers and count(app, "dialog Save changes") == 1, app.text()[-1500:]
        assert sum("Save As" in t for t in titles(v)) == 1, titles(v)
        if path is None:
            v.key("Escape")
            return
        v.key(CTRL, "a")
        type_text(v, str(path))
        sleep(0.2)
        v.key("Return")

    # A file with a name and a new text, or two new texts.
    for named in (True, False):
        for cancelled in (False, True):
            task.write_text("one\n")
            for p in (first, second):
                p.unlink(missing_ok=True)
            with start(v, home, [task], "task.txt", fresh=True) as app:
                app.wait("menus filled")
                if named:
                    v.key("x")
                    app.wait("edit us=")
                else:
                    v.key(CTRL, "n")
                    sleep(0.4)
                    type_text(v, "draft a")
                v.key(CTRL, "n")
                sleep(0.4)
                type_text(v, "draft b")
                v.key(CTRL, "q")
                app.wait("dialog Save changes to 2 files")
                sleep(0.4)
                v.key(ALT, "s")
                if not named:
                    name(app, first, 1)
                name(app, None if cancelled else second, 1 if named else 2)
                if not cancelled:
                    assert app.process.wait(timeout=10) == 0
                    assert second.read_text() == "draft b"
                else:
                    sleep(1)
                    # And a save later on does not go on with it.
                    v.key(CTRL, "Page_Up")
                    sleep(0.3)
                    v.key("z")
                    if named or count(app, "saved bytes") > 0:
                        app.save()
                    sleep(1)
                    assert app.process.poll() is None and not second.exists()
                    assert count(app, "dialog Save changes") == 1
                assert first.read_text() == "draft a" if not named and not cancelled else True
                assert task.read_text().endswith("one\n") and ("x" in task.read_text()) == named

    python_settings(home, type_checker="none", ruff_command=FAKE, format_on_save="true", sort_imports_on_save="false", format_timeout_ms="6000")
    v.env["FAKE_LSP_DELAY_MS"] = "2200"
    path, other, copy = home / "steps.py", home / "other.txt", home / "copy.py"
    asks = "dialog Save changes to “steps.py” before closing?"

    def fresh():
        path.write_text("v = 1\n")
        other.write_text("o\n")
        copy.unlink(missing_ok=True)
        return start(v, home, [other, path], "steps.py", fresh=True)

    def begin(app, more=""):
        v.key("x")
        app.wait("edit us=")
        v.key(CTRL, "s")
        app.wait("save waits for Ruff")
        if more:
            v.key(more)
            sleep(0.05)

    # Save in the question of Close Tab, and Save As while that runs.
    for copied in (True, False):
        with fresh() as app:
            v.key("x")
            app.wait("edit us=")
            v.key(CTRL, "w")
            app.wait(asks)
            sleep(0.3)
            v.key(ALT, "s")
            app.wait("save waits for Ruff")
            v.key(CTRL, SHIFT, "s")
            app.wait("message Save As opens once steps.py is saved.")
            app.wait("dialog file", 10)
            sleep(0.6)
            assert path.read_text() == "xv = 1\n"
            if copied:
                v.key(CTRL, "a")
                type_text(v, str(copy))
                sleep(0.2)
                v.key("Return")
                wait_for(lambda: copy.exists() and copy.read_text() == "xv = 1\n", "no copy", 10)
                wait_for(lambda: any("other.txt" in t for t in titles(v)), lambda: str(titles(v)), 10)
            else:
                v.key("Escape")
                app.wait("message Save As was cancelled, so steps.py stays open.")
                sleep(0.5)
                assert any("steps.py" in t for t in titles(v)), titles(v)
    # Cancel at the question of Close Tab that came after the save, with Quit behind it.
    with fresh() as app:
        begin(app, "y")
        v.key(CTRL, "w")
        v.key(CTRL, "q")
        app.wait(asks, 10)
        sleep(0.4)
        v.key("Escape")
        sleep(1)
        assert app.process.poll() is None and dirty(v, "steps.py")
        app.save()
        sleep(1)
        assert app.process.poll() is None and path.read_text() == "xyv = 1\n"
    # Revert asks when the save has ended, and does what was answered.
    for answer, screen in (("d", "xv = 1\n"), ("c", "xyv = 1\n")):
        with fresh() as app:
            begin(app, "y")
            command(v, "file revert to disk")
            app.wait("message steps.py can be reverted once it is saved.")
            assert "dialog Discard" not in app.text()
            app.wait("dialog Discard unsaved changes to “steps.py”?", 10)
            sleep(0.3)
            assert path.read_text() == "xv = 1\n"
            v.key(ALT, answer) if answer == "d" else v.key("Escape")
            sleep(0.6)
            assert app.clipboard().decode() == screen and dirty(v, "steps.py") == (answer != "d")
    # Also when that save failed. The question about it waits for the dialog that is open.
    with fresh() as app:
        begin(app, "y")
        path.write_text("another\n")
        command(v, "file revert to disk")
        app.wait("message steps.py can be reverted once it is saved.")
        v.key(CTRL, "o")
        app.wait("dialog file")
        sleep(3)
        assert "dialog “steps.py” changed" not in app.text(), "two dialogs at once"
        v.key("Escape")
        app.wait("dialog “steps.py” changed on disk")
        sleep(0.3)
        v.key("Escape")
        app.wait("dialog Discard unsaved changes")
        sleep(0.3)
        v.key(ALT, "d")
        sleep(0.6)
        assert app.clipboard().decode() == "another\n" and not dirty(v, "steps.py")
    v.env.pop("FAKE_LSP_DELAY_MS")
    print("one_at_a_time: one dialog at a time, in order, until the end or Cancel")


def slow_format(v, home, hot_exit):
    """Ruff takes 1.8 s, so that there is time to do things during a save."""
    python_settings(home, type_checker="none", ruff_command=FAKE, format_on_save="true", sort_imports_on_save="false", format_timeout_ms="6000")
    settings = home / ".config/stc/settings-user.ini"
    settings.write_text(settings.read_text().replace("[editor]\n", f"[editor]\nhot_exit={hot_exit}\n", 1))
    v.env["FAKE_LSP_DELAY_MS"] = "1800"


def quit_as_answered(v, home):
    """Quit saves the texts that its question was about, and Cancel drops the saves that have not begun."""
    slow_format(v, home, "false")
    path, other = home / "q.py", home / "other.txt"
    asks, again = "dialog Save changes to 2 files before closing?", "dialog Save changes to 1 file before closing?"

    def begin(app):
        """An edit in each, Quit and Save. The first one is being formatted then."""
        app.wait("menus filled")
        v.key("f")
        app.wait("edit us=")
        v.key(CTRL, "Page_Up")
        sleep(0.4)
        v.key("x")
        sleep(0.3)
        v.key(CTRL, "q")
        app.wait(asks)
        sleep(0.3)
        v.key(ALT, "s")
        app.wait("message Formatting q.py")

    def to_other():
        v.key(CTRL, "Page_Down")
        sleep(0.25)

    for case in ("typed", "first", "cancelled", "saved", "queued", "undone"):
        path.write_text("v = 1\n")
        other.write_text("other\n")
        with start(v, home, [path, other], "other.txt", fresh=True) as app:
            begin(app)
            if case == "first":
                v.key("z")
            elif case == "queued":
                v.key("z")
                v.key(CTRL, "s")
                sleep(0.1)
            if case not in ("first", "queued"):
                to_other()
                v.key("z") if case != "undone" else v.key(CTRL, "z")
                sleep(0.1)
                assert path.read_text() == "v = 1\n", "it was formatted too soon for this test"
            if case in ("typed", "first"):
                app.wait(again, 10)
                sleep(0.3)
                late, texts = (other, ("xv = 1\n", "fother\n")) if case == "typed" else (path, ("xv = 1\n", "fother\n"))
                assert (path.read_text(), other.read_text()) == texts
                assert dirty(v, late.name) and not dirty(v, (path if late is other else other).name)
                v.key("Escape")
                sleep(0.4)
                # What was saved is a step that Undo comes back to.
                v.key(CTRL, "z")
                sleep(0.4)
                assert app.clipboard().decode() == late.read_text() and not dirty(v, late.name)
                v.key("w")
                app.save()
                assert late.read_text().count("w") == 1 and app.process.poll() is None
            elif case == "cancelled":
                v.key(CTRL, "w")
                app.wait("dialog Save changes to “other.txt” before closing?")
                sleep(0.3)
                v.key("Escape")
                wait_for(lambda: path.read_text() == "xv = 1\n", lambda: path.read_text(), 10)
                sleep(1)
                assert app.process.poll() is None and other.read_text() == "other\n" and dirty(v, "other.txt")
                assert again not in app.text()
                app.save()
                sleep(0.5)
                assert app.process.poll() is None and other.read_text() == "fzother\n"
            elif case == "saved":
                # A save of its own is newer than the answer, which must not come after it.
                v.key(CTRL, "s")
                wait_for(lambda: other.read_text() == "fzother\n", lambda: other.read_text())
                sleep(0.2)
                v.key("y")
                app.wait(again, 10)
                sleep(0.3)
                assert path.read_text() == "xv = 1\n" and other.read_text() == "fzother\n" and dirty(v, "other.txt")
                v.key(ALT, "s")
                assert app.process.wait(timeout=10) == 0
                assert other.read_text() == "fzyother\n"
            else:
                assert app.process.wait(timeout=10) == 0
                want = ("xv = 1\n", "other\n") if case == "undone" else ("xzv = 1\n", "fother\n")
                assert (path.read_text(), other.read_text()) == want
    v.env.pop("FAKE_LSP_DELAY_MS")
    print("quit_as_answered: what is typed after the answer is not saved without asking")


def reread_first(v, home):
    """Quit and Close Tab wait until a discarded text is gone."""
    path, other, big = home / "q.py", home / "other.txt", home / "big.txt"
    discards = "dialog Discard unsaved changes to "

    def again(name, text=None):
        with start(v, home, [], name, name="again") as app:
            app.wait("menus filled")
            sleep(0.8)
            assert not dirty(v, name), "the discarded text is back"
            assert text is None or app.clipboard().decode() == text

    for hot_exit, key, answer in (("true", "q", "d"), ("false", "q", "d"), ("true", "w", "d"), ("true", "w", None), ("true", "q", None)):
        slow_format(v, home, hot_exit)
        path.write_text("v = 1\n")
        other.write_text("o\n")
        with start(v, home, [other, path], "q.py", fresh=True) as app:
            app.wait("menus filled")
            v.key("x")
            app.wait("edit us=")
            v.key(CTRL, "s")
            app.wait("save waits for Ruff")
            v.key("y")
            sleep(0.05)
            command(v, "file revert to disk")
            app.wait("message q.py can be reverted once it is saved.")
            v.key(CTRL, key)
            app.wait(discards, 10)
            sleep(0.3)
            assert path.read_text() == "xv = 1\n"
            if answer is None:  # That ends Close Tab and Quit too.
                v.key("Escape")
                sleep(1)
                assert app.process.poll() is None and dirty(v, "q.py") and app.clipboard().decode() == "xyv = 1\n"
            else:
                v.key(ALT, answer)
                if key == "q":
                    assert app.process.wait(timeout=10) == 0
                else:
                    wait_for(lambda: any("other.txt" in t for t in titles(v)), lambda: str(titles(v)))
                    assert app.process.poll() is None
            assert "dialog Save changes" not in app.text(), "it asks about a text that was discarded"
            assert path.read_text() == "xv = 1\n"
        if hot_exit == "true" and key == "q" and answer:
            again("q.py", "xv = 1\n")
    v.env.pop("FAKE_LSP_DELAY_MS")
    # Without a save, in a file that takes a while to read.
    configure(home)
    big.write_text("one two three four\n" * (5 << 20))
    for key in ("q", "w"):
        with start(v, home, [other, big], "big.txt", fresh=True) as app:
            app.wait("menus filled")
            app.wait("message Large file", 20)
            sleep(0.6)
            v.key("x")
            app.wait("edit us=", 10)
            sleep(0.3)
            command(v, "file revert to disk")
            app.wait(discards)
            sleep(0.3)
            v.key(ALT, "d")
            app.wait("answer 1")
            sleep(0.02)
            v.key(CTRL, key)
            if key == "q":
                assert app.process.wait(timeout=20) == 0
            else:
                wait_for(lambda: any("other.txt" in t for t in titles(v)), lambda: str(titles(v)), 20)
            assert "dialog Save changes" not in app.text(), "it asks about a text that was discarded"
            print("  waited for the file:", "is read from the disk" in app.text())
        if key == "q":
            again("big.txt")
    print("reread_first: a discarded text does not come back")


def discarded_text(v, home):
    """While a file is read again after Discard, nothing saves the old text, and Run and Build wait for the new one."""
    keys = "save_all=ctrl+alt+a\nrevert=ctrl+alt+r\n"  # The palette would take as long as the file.
    configure(home, keymap=keys)
    proj = home / "work"
    proj.mkdir()
    script, notes, result = proj / "check.py", proj / "notes.txt", proj / "result.txt"
    script.write_text("from pathlib import Path\nhere = Path(__file__).parent\n"
                      "with open(here / 'notes.txt') as f:\n    (here / 'result.txt').write_text(f.readline())\n")
    first = "one two three four\n"
    size = notes.write_text(first * (5 << 20))
    not_saved = "message notes.txt is still being read from the disk. The text you discarded is not saved."

    def revert(app):
        """Leaves STC while it reads."""
        edits, asked = app.text().count("edit us="), app.text().count("dialog Discard")
        v.key(CTRL, "Home")
        v.key("x")
        app.wait("edit us=", 10, edits + 1)
        sleep(0.3)
        v.key(CTRL, ALT, "r")
        app.wait("dialog Discard unsaved changes to", 10, asked + 1)
        sleep(0.3)
        v.key(ALT, "d")
        app.wait("answer 1", 10, asked + 1)
        sleep(0.02)

    def on_disk():
        with notes.open() as f:
            assert f.readline() == first and notes.stat().st_size == size

    with start(v, home, [script, notes], "notes.txt", fresh=True) as app:
        app.wait("menus filled")
        app.wait("message Large file", 20)
        sleep(0.6)
        for n, how in enumerate(("save", "all"), 1):
            revert(app)
            if how == "all":
                v.key(CTRL, ALT, "a")
            else:
                v.key(CTRL, "s")
            app.wait(not_saved, count=n)  # Otherwise the file was read before that.
            app.wait("message Reloaded notes.txt", 20, n)
            sleep(0.3)
            on_disk()
            assert not dirty(v, "notes.txt")
        # Run waits, and reads what is on the disk.
        revert(app)
        v.key(CTRL, "Page_Up")
        v.key("F5")
        app.wait(not_saved, count=3)
        wait_for(lambda: result.exists() and result.read_text(), "not run", 20)
        assert result.read_text() == first
        assert app.text().count("message Reloaded notes.txt") == 3
        on_disk()
        result.unlink()
        v.key(CTRL, "w")
        wait_for(lambda: any("check.py" in t for t in titles(v)), lambda: str(titles(v)))
        v.key(CTRL, "Next")
        wait_for(lambda: any("notes.txt" in t for t in titles(v)), lambda: str(titles(v)))
        # Text typed meanwhile stays, unsaved, and nothing runs with it.
        revert(app)
        v.key("z")
        v.key(CTRL, "Page_Up")
        v.key("F5")
        app.wait("message Run cancelled: notes.txt was not saved.", 20)
        sleep(0.5)
        assert not result.exists() and app.text().count("message Reloaded notes.txt") == 3
        on_disk()
        v.key(CTRL, "Next")
        wait_for(lambda: dirty(v, "notes.txt"), "what was typed is gone")
        # A second Revert waits for the first, then asks about the newer text.
        revert(app)
        v.key("y")
        v.key(CTRL, ALT, "r")
        app.wait("message notes.txt can be reverted once it is read from the disk.")
        app.wait("dialog Discard unsaved changes to", 20, 6)
        sleep(0.3)
        v.key(ALT, "d")
        app.wait("message Reloaded notes.txt", 20, 4)
        sleep(0.3)
        assert not dirty(v, "notes.txt")
        # Save As opens once the text is there.
        revert(app)
        v.key(CTRL, SHIFT, "s")
        app.wait("message Save As opens once notes.txt is read from the disk.")
        app.wait("message Reloaded notes.txt", 20, 5)
        wait_for(lambda: any("Save As" in t for t in titles(v)), lambda: str(titles(v)))
        v.key("Escape")
        sleep(0.3)
        on_disk()
    # A build waits too. The document has a long comment after its end.
    doc, tool, log = proj / "doc.tex", home / "bin/fake-latexmk", home / "built"
    doc.write_text("\\documentclass{article}\n\\begin{document}\nText.\n\\end{document}\n" + ("% " + first) * (5 << 20))
    tool.parent.mkdir(exist_ok=True)
    tool.write_text(f"#!/bin/sh\nhead -n 1 {doc} >> {log}\nexit 1\n")
    tool.chmod(0o755)
    (home / ".config/stc/settings-user.ini").write_text(f"[LaTeX]\nlatexmk_command={tool}\nbuild_panel=never\n[keys]\n{keys}")
    with start(v, home, [proj, doc], "doc.tex", fresh=True) as app:
        app.wait("menus filled")
        app.wait("message Large file", 20)
        sleep(0.6)
        revert(app)
        v.key(CTRL, "b")
        app.wait("message doc.tex is still being read from the disk.")
        wait_for(lambda: log.exists() and log.read_text(), "not built", 20)
        assert "message Reloaded doc.tex" in app.text()
        assert log.read_text() == "\\documentclass{article}\n", log.read_text()
    print("discarded_text: not saved, run or built")


def asked_in_save(v, home):
    """What is typed before STC asks about a file that changed is not part of the save."""
    configure(home)
    path = home / "asked.txt"
    count = 6 << 20
    path.write_text("one two three\n" * count)
    with start(v, home, [path], "asked.txt", fresh=True) as app:
        app.wait("menus filled")
        app.wait("message Large file", 20)
        sleep(0.5)
        v.key("x")
        app.wait("edit us=")
        path.write_text("other\n")
        v.key(CTRL, "s")
        v.key("y")
        app.wait("dialog “asked.txt” changed on disk", 10)
        sleep(0.3)
        v.key(ALT, "o")
        app.wait("saved bytes=", 20)
        sleep(0.3)
        with path.open() as f:
            got = f.readline()
        typed = "edit us=" in app.text().split("dialog “asked.txt”")[0].split("message Saving")[1]
        print("  typed before the question:", typed)
        assert got == "xone two three\n", got
        assert dirty(v, "asked.txt") == typed
    print("asked_in_save: the text of Ctrl+S is what replaces the file")


def low_find_all(v, home):
    """Millions of matches are counted without a list of them, and too many are not taken."""
    configure(home)
    big, other = home / "big.txt", home / "other.txt"
    big.write_text("a a c d\n" * 1200000)
    other.write_text("one\n")
    with start(v, home, [other, big], "big.txt", fresh=True) as app:
        app.wait("menus filled")
        v.key(CTRL, "f")
        sleep(0.3)
        type_text(v, "a")
        sleep(1)
        for n, room in enumerate((None, 32 << 20)):  # GTK loads what a dialog needs the first time.
            v.key(CTRL, "f")
            sleep(0.3)
            held(app, room)
            v.key(ALT, "Return")
            app.wait("dialog 2,400,000 places are too many to edit at once", 30, count=n + 1)
            sleep(0.3)
            v.key("Return")
            app.wait("answer 0", count=n + 1)
            sleep(0.3)
        held(app, None)
        v.key("Escape")
        sleep(0.2)
        # Nor does Alt+F3 make a list of them.
        v.key(CTRL, "Home")
        v.key(SHIFT, "Right")
        sleep(0.5)
        held(app, 32 << 20)
        v.key(ALT, "F3")
        app.wait("dialog 2,400,000 places are too many to edit at once", 30, count=3)
        sleep(0.3)
        v.key("Return")
        app.wait("answer 0", count=3)
        held(app, None)
        sleep(0.2)
        assert not dirty(v, "big.txt") and "selections\n" not in app.text()
        v.key(ALT, "1")
        sleep(0.3)
        v.key("y")
        app.save()
        assert other.read_text() == "yone\n"
    print("low_find_all: they are counted first, and STC goes on")


def low_replace(v, home):
    """Replace All without memory for it changes nothing, and other tabs go on."""
    configure(home)
    big = home / "big.txt"
    text = "foo bar\n" * 600000
    big.write_text(text)
    other = home / "other.txt"
    other.write_text("one\n")
    with start(v, home, [other, big], "big.txt", fresh=True) as app:
        app.wait("menus filled")
        for regex in (False, True):
            v.key(CTRL, "h")
            sleep(0.3)
            if regex:
                v.key(SHIFT, "Tab")
                v.key(SHIFT, "Tab")
                v.key("space")
                v.key(CTRL, "h")
                sleep(0.2)
            else:
                type_text(v, "foo")
                v.key("Tab")
                type_text(v, "bazbazbaz")
            sleep(1.0)
            held(app, 32 << 20)
            v.key(CTRL, ALT, "Return")
            app.wait("message Nothing was replaced: there is not enough memory", 30, count=1 + regex)
            held(app, None)
            v.key("Escape")
            sleep(0.3)
            assert not dirty(v, "big.txt")
        assert app.clipboard().decode() == text
        v.key(CTRL, "Home")
        v.key("x")
        sleep(0.2)
        app.save()
        assert big.read_text() == "x" + text
        v.key(CTRL, "z")
        v.key(ALT, "1")
        sleep(0.3)
        v.key("y")
        app.save()
        wait_for(lambda: other.read_text() == "yone\n", other.read_text())
    print("low_replace: without memory nothing is replaced, and editing goes on")


def long_names(v, home):
    """A name as long as a name may be is saved, and a named pipe is not waited for."""
    configure(home)
    names = ["a" * 233 + ".txt", "b" * 234 + ".txt", "c" * 251 + ".txt", "ñ" * 125 + "x.txt"]
    for name in names:
        path = home / name
        path.write_text("one\n")
        with start(v, home, [path], name[:20] if name.isascii() else "STC", fresh=True) as app:
            sleep(0.2)
            v.key("x")
            app.save()
            assert path.read_text() == "xone\n", (len(name.encode()), app.text()[-300:])
            v.key("y")
            app.save()
            assert path.read_text() == "xyone\n"
    assert not [p.name for p in home.iterdir() if ".stc-" in p.name]
    pipe = home / "pipe.txt"
    os.mkfifo(pipe)
    path = home / "plain.txt"
    path.write_text("one\n")
    with start(v, home, [path, pipe], "STC", fresh=True) as app:
        app.wait("Select a readable, regular file.", 3)
    print("long_names: the longest names are saved, and a pipe is refused at once")


def save_over(v, path):
    """Save As over a file that is there."""
    v.key(CTRL, SHIFT, "s")
    focus(v, "Save As")
    sleep(0.5)
    v.key(CTRL, "a")
    type_text(v, str(path))
    sleep(0.4)
    v.key("Return")
    sleep(0.8)
    v.key(ALT, "r")


def one_text(v, home):
    """A file has one text in a window, also after Save As over one that is open in another tab."""
    configure(home)
    script = "from pathlib import Path\nPath(__file__).with_name('result.txt').write_text('%s')\n"
    proj = home / "one"
    proj.mkdir()
    first, second, result = proj / "first.py", proj / "second.py", proj / "result.txt"

    def write():
        first.write_text(script % "FIRST")
        second.write_text(script % "SECOND")
        result.unlink(missing_ok=True)

    def tabs(app):
        return re.findall(r"^open files (.*)", app.text(), re.M)[-1].split()

    # Without changes there: one tab is left, and F5 runs what it shows.
    write()
    with start(v, home, [first, second], "second.py", fresh=True) as app:
        app.wait("menus filled")
        sleep(0.5)
        save_over(v, first)
        app.wait("message Saved first.py · the tab with its old text is closed", 10)
        v.key(ALT, "1")
        v.key("F5")
        wait_for(lambda: result.exists() and result.read_text(), "not run", 10)
        assert result.read_text() == first.read_text().split("'")[-2] == "SECOND"
        v.key(CTRL, "w")  # The output.
        focus(v, "first.py")
        sleep(0.4)
        assert tabs(app) == ["1:first.py<"], tabs(app)
        assert app.clipboard().decode() == script % "SECOND"
        v.key(CTRL, "Home")
        type_text(v, "#")
        app.save()
        assert first.read_text() == "#" + script % "SECOND", first.read_text()
        v.key(CTRL, "z")
        app.save()
        assert first.read_text() == script % "SECOND" and second.read_text() == script % "SECOND"
        v.key(CTRL, "q")
        assert app.process.wait(timeout=10) == 0
    with start(v, home, [], "first.py") as app:
        sleep(0.6)
        assert tabs(app) == ["1:first.py<"], tabs(app)

    # In another pane its tab shows the saved text: the two are views of one.
    write()
    with start(v, home, [first], "first.py", fresh=True) as app:
        app.wait("menus filled")
        command(v, "layout new pane right")
        app.wait("groups=2")
        v.key(CTRL, "2")
        sleep(0.3)
        type_text(v, "new text")
        sleep(0.2)
        save_over(v, first)
        app.wait("message Saved first.py · the tab with its old text is closed", 10)
        sleep(0.4)
        assert tabs(app) == ["1:first.py<", "2:first.py<"] or tabs(app) == ["1:first.py", "2:first.py<"], tabs(app)
        type_text(v, " more")
        v.key(CTRL, "1")
        sleep(0.4)
        assert app.clipboard() == b"new text more", app.clipboard()
        app.save()
        assert first.read_text().strip() == "new text more"

    # With changes there nothing is saved, and both texts stay.
    write()
    with start(v, home, [first, second], "second.py", fresh=True) as app:
        app.wait("menus filled")
        v.key(ALT, "1")
        focus(v, "first.py")
        type_text(v, "#")
        app.wait("edit us=")
        v.key(ALT, "2")
        focus(v, "second.py")
        save_over(v, first)
        app.wait("dialog “first.py” has unsaved changes in another tab", 10)
        assert first.read_text() == script % "FIRST"
        sleep(0.3)
        v.key("Return")
        focus(v, "first.py")  # That tab is in front.
        sleep(0.3)
        assert app.clipboard().decode() == "#" + script % "FIRST"
        v.key(ALT, "2")
        focus(v, "second.py")
        sleep(0.2)
        assert app.clipboard().decode() == script % "SECOND" and not app.saves() and first.read_text() == script % "FIRST"

    # Typed into the other tab while the file is written: it gets a tab of its own.
    small, large = home / "small.txt", home / "large.txt"
    small.write_text("small\n")
    line = "one two three\n"
    large.write_text(line * (6 << 20))
    with start(v, home, [small, large], "large.txt", fresh=True) as app:
        app.wait("message Large file", 20)
        sleep(0.5)
        save_over(v, small)
        app.wait("message Saving", 10)
        focus(v, "large.txt")  # Until then the keys can go to the dialog that closes.
        v.key(ALT, "1")
        v.key("x")
        app.wait("message Saved small.txt · what you typed in its other tab is in untitled", 60)
        sleep(0.5)
        assert app.clipboard() == b"xsmall\n", app.clipboard()
        assert small.stat().st_size == large.stat().st_size == len(line) * (6 << 20)
        assert len(tabs(app)) == 2 and "untitled*<" in tabs(app)[0], tabs(app)
        app.process.kill()
    print("one_text: in one pane and in two, with changes, and typed during the save")


def replaced_while_saved(v, home):
    """Ctrl+S in the tab whose file Save As from another one is replacing: one of the saves waits."""
    configure(home)
    small, large, folder = home / "in/small.txt", home / "large.txt", home / "in"
    folder.mkdir()
    old = "small 1\n" * 131072
    big = "one two three\n" * (6 << 20)
    large.write_text(big)

    def begin(app):
        app.wait("message Large file", 20)
        sleep(0.6)
        save_over(v, small)
        app.wait("message Saving large.txt", 10)
        focus(v, "large.txt")
        v.key(ALT, "1")
        v.key("x")
        v.key(CTRL, "s")

    small.write_text(old)
    with start(v, home, [small, large], "large.txt", fresh=True) as app:
        begin(app)
        try:
            app.wait("message small.txt is being replaced from another tab", 10)
            app.wait("message Saved small.txt · what you typed in its other tab is in untitled and not saved", 60)
            assert app.clipboard().decode() == "x" + old  # And STC still answers.
            type_text(v, "end")
            v.key(CTRL, "q")
            assert app.process.wait(timeout=20) == 0
        except BaseException:
            app.process.kill()
            raise
        assert app.saves() == 1 and "untitled 2" not in app.text(), app.text()[-3000:]
        assert small.read_text() == big
    with start(v, home, [], "STC") as app:
        app.wait("recovered untitled conflict=0", 20)
        focus(v, "* untitled")
        sleep(0.5)
        assert app.clipboard().decode() == "x" + old + "end"
        v.key(ALT, "2")
        focus(v, "small.txt")
        assert not dirty(v, "small.txt"), titles(v)
        app.process.kill()

    # If Save As fails, the save that waited goes on, with the text of its moment.
    # Save As waits for Ruff meanwhile, so that it fails only when it is time.
    taken, source = folder / "taken.py", home / "source.py"
    v.env["FAKE_LSP_DELAY_MS"] = "6000" if "asan" in str(APP) else "2500"
    try:
        python_settings(home, type_checker="none", ruff_command=FAKE, format_on_save="true", format_timeout_ms="20000")
        for more in ("", "y", "undo", "undone"):
            taken.write_text("v = 1\n")
            source.write_text("v = 2\n")
            with start(v, home, [taken, source], "source.py", fresh=True) as app:
                app.wait("lsp Ruff ready", 30)
                save_over(v, taken)
                app.wait("message Formatting source.py", 10)
                focus(v, "source.py")
                v.key(ALT, "1")
                focus(v, "taken.py")
                v.key("x")
                v.key(CTRL, "s")
                app.wait("message taken.py is being replaced from another tab", 10)
                if more:
                    v.key(CTRL, "z") if more == "undo" else v.key("y")
                    sleep(0.2)
                if more == "undone":
                    v.key(CTRL, "z")
                    sleep(0.2)
                folder.chmod(0o500)
                try:
                    app.wait("dialog Could not save “source.py”", 60)
                finally:
                    folder.chmod(0o700)
                sleep(0.3)
                v.key("Return")
                wait_for(lambda: app.saves() == 1, lambda: app.text()[-2000:], 30)
                assert taken.read_text() == "xv = 1\n" and source.read_text() == "v = 2\n", taken.read_text()
                focus(v, "taken.py")
                sleep(0.3)
                changed = more in ("y", "undo")
                assert dirty(v, "taken.py") == changed, (more, titles(v))
                # The message tells of newer text only if there is one.
                assert (", and the newer text is not saved" in app.text()) == changed, (more, app.text()[-1500:])
                assert app.clipboard().decode() == {"": "x", "y": "xy", "undo": "", "undone": "x"}[more] + "v = 1\n"
                if changed:  # Back to what is on the disk.
                    v.key(CTRL, "y" if more == "undo" else "z")
                    wait_for(lambda: not dirty(v, "taken.py"), lambda: str(titles(v)))
                    assert app.clipboard() == b"xv = 1\n"
                app.process.kill()
    finally:
        del v.env["FAKE_LSP_DELAY_MS"]

    # The other way round Save As waits for you.
    code, other = home / "code.py", home / "other.txt"
    code.write_text("v = 1\n")
    other.write_text("other\n")
    v.env["FAKE_LSP_DELAY_MS"] = "7000"
    try:
        python_settings(home, type_checker="none", ruff_command=FAKE, format_on_save="true", format_timeout_ms="20000")
        with start(v, home, [code, other], "other.txt", fresh=True) as app:
            v.key(ALT, "1")
            focus(v, "code.py")
            app.wait("lsp Ruff ready", 30)
            type_text(v, "x")
            v.key(CTRL, "s")
            app.wait("message Formatting code.py")
            v.key(ALT, "2")
            focus(v, "other.txt")
            save_over(v, code)
            app.wait("message code.py is being read or saved in another tab. Nothing was saved", 5)
            wait_for(lambda: app.saves() == 1, lambda: app.text()[-2000:], 20)
            assert code.read_text() == "xv = 1\n" and other.read_text() == "other\n"
            app.process.kill()
    finally:
        del v.env["FAKE_LSP_DELAY_MS"]
    print("replaced_while_saved: what was typed is kept, and saved if Save As fails")


def through_links(v, home):
    """Save As through a symbolic link of any name knows the tab with its file. The link stays."""
    configure(home)
    folder = home / "links"
    folder.mkdir()
    real, link, second = folder / "notes.txt", folder / "shortcut.txt", folder / "second.txt"
    link.symlink_to(real)
    for first, target in ((real, link), (link, real)):
        for changed in (True, False):
            real.write_text("original\n")
            second.write_text("replacement\n")
            with start(v, home, [first, second], "second.txt", fresh=True) as app:
                app.wait("menus filled")
                v.key(ALT, "1")
                focus(v, first.name)
                if changed:
                    v.key("x")
                    wait_for(lambda: dirty(v, first.name), "not changed")
                v.key(ALT, "2")
                focus(v, "second.txt")
                save_over(v, target)
                if changed:
                    app.wait(f"dialog “{target.name}” has unsaved changes in another tab", 10)
                    sleep(0.3)
                    v.key("Return")
                    focus(v, first.name)
                    assert app.clipboard() == b"xoriginal\n" and real.read_text() == "original\n", real.read_text()
                else:
                    app.wait(f"message Saved {target.name} · the tab with its old text is closed", 10)
                    sleep(0.4)
                    assert re.findall(r"^open files (.*)", app.text(), re.M)[-1] == f"1:{target.name}<", app.text()[-1500:]
                    assert app.clipboard() == b"replacement\n" and real.read_text() == "replacement\n"
                assert link.is_symlink() and not real.is_symlink()
                app.process.kill()
    print("through_links: both ways, with changes and without")


def recovered_tabs(v, home):
    """Changes that came back with the session count for Save All and F5, also in tabs that were not shown yet."""
    configure(home)
    files = [home / f"{name}.txt" for name in "abcd"]
    for path in files:
        path.write_text(path.name + "\n")
    with start(v, home, files, "d.txt", fresh=True) as app:
        app.wait("menus filled")
        for n in "1234":
            v.key(ALT, n)
            focus(v, files[int(n) - 1].name)
            type_text(v, "x")
        v.key(CTRL, "q")
        assert app.process.wait(timeout=10) == 0
    files[1].write_text("other\n")
    with start(v, home, [], "d.txt") as app:
        app.wait("menus filled")
        sleep(0.3)
        assert "recovered a.txt" not in app.text()
        command(v, "save all")
        app.wait("dialog “b.txt” changed on disk", 10)
        assert files[1].read_text() == "other\n"
        wait_window(v, "STC")
        sleep(0.3)
        v.key(ALT, "o")
        wait_for(lambda: [p.read_text() for p in files] == [f"x{p.name}\n" for p in files], lambda: [p.read_text() for p in files], 10)
        app.process.kill()

    values, main, result = home / "values.py", home / "main.py", home / "result.txt"
    values.write_text("value = 1\n")
    main.write_text("from pathlib import Path\n\nimport values\n\nPath(__file__).with_name('result.txt').write_text(str(values.value))\n")
    with start(v, home, [values, main], "main.py", fresh=True) as app:
        app.wait("menus filled")
        v.key(ALT, "1")
        focus(v, "values.py")
        v.key("End")
        type_text(v, "2")
        v.key(ALT, "2")
        focus(v, "main.py")
        v.key(CTRL, "q")
        assert app.process.wait(timeout=10) == 0
    assert values.read_text() == "value = 1\n"
    with start(v, home, [], "main.py") as app:
        app.wait("menus filled")
        v.key("F5")
        wait_for(lambda: result.exists() and result.read_text(), lambda: app.text()[-2000:], 15)
        assert result.read_text() == "12" and values.read_text() == "value = 12\n", (result.read_text(), values.read_text())
        app.process.kill()
    print("recovered_tabs: saved by Save All, after a question where the disk has another text, and before F5")


def same_time(v, home):
    """Another program's text of the same size counts also if that program put the file's time back."""
    configure(home)
    path = home / "notes.txt"
    history = home / ".local/state/stc/history"

    def rewrite(file, text):
        was = file.stat()
        with file.open("r+") as f:
            f.write(text)
        os.utime(file, ns=(was.st_atime_ns, was.st_mtime_ns))
        now = file.stat()
        assert (was.st_ino, was.st_size, was.st_mtime_ns) == (now.st_ino, now.st_size, now.st_mtime_ns)

    def away():
        display.focus(v.d, v.root, 1, 0)
        display.sync(v.d, 0)
        sleep(0.3)

    for leaves in (True, False):
        path.write_text("OLD\n")
        with start(v, home, [path], "notes.txt", fresh=True) as app:
            app.wait("menus filled")
            type_text(v, "x")
            app.save()
            app.wait("history kept notes.txt")
            type_text(v, "y")
            sleep(0.3)
            rewrite(path, "xNEW\n")
            if leaves:
                away()
                wait_window(v, "notes.txt")
                app.wait("message notes.txt changed on disk")
            v.key(CTRL, "s")
            app.wait("dialog “notes.txt” changed on disk")
            assert path.read_text() == "xNEW\n"
            wait_window(v, "STC")
            sleep(0.3)
            v.key(ALT, "o")
            app.wait("history kept notes.txt", count=2)
            assert path.read_text() == "xyOLD\n"
            kept = sorted(gzip.open(p).read() for p in history.rglob("*.gz"))
            assert kept == [b"OLD\n", b"xNEW\n", b"xOLD\n", b"xyOLD\n"], kept
            app.process.kill()

    script, result = home / "script.py", home / "result.txt"
    text = "from pathlib import Path\n\nPath(__file__).with_name('result.txt').write_text('%s')\n"
    script.write_text(text % "FIRST")
    with start(v, home, [script], "script.py", fresh=True) as app:
        app.wait("menus filled")
        sleep(0.3)
        script.chmod(0o600)  # The same text.
        away()
        wait_window(v, "script.py")
        app.wait("verified script.py same=1")
        assert "Reloaded" not in app.text()
        rewrite(script, text % "OTHER")
        v.key("F5")
        wait_for(lambda: result.exists() and result.read_text(), lambda: app.text()[-2000:], 15)
        said = app.text()
        assert result.read_text() == "OTHER" and said.index("message Reloaded script.py") < said.index("repl opened"), said[-2000:]
        app.process.kill()
    print("same_time: told and kept before a save, and read again before F5; a new mode is no change")


def answer(v, app, dialog, key):
    app.wait(f"dialog {dialog}", 10)
    wait_window(v, "STC")
    sleep(0.3)
    v.key(*key)


def unsaved_edits(v, home, texts, front):
    """Leaves an "a" in the checkpoint of each file and a "b" in its log, as a start finds them."""
    for name, text in texts.items():
        (home / name).write_text(text)
    with start(v, home, [home / n for n in texts], front, fresh=True) as app:
        app.wait("menus filled")
        for letter in "ab":
            for n, name in enumerate(texts):
                if name == front:
                    continue
                v.key(ALT, str(n + 1))
                focus(v, name)
                v.key(letter)
            sleep(1.4)
        v.key(ALT, str(len(texts)))
        focus(v, front)
        v.key(CTRL, "q")
        assert app.process.wait(timeout=10) == 0


def partly_recovered(v, home):
    """Text without its last edits replaces a file only if you say so, also at the start after that."""
    configure(home)
    path = home / "notes.txt"
    unsaved_edits(v, home, {"notes.txt": "one\n", "z.txt": "z\n"}, "z.txt")
    (log,) = (home / ".local/state/stc/recovery").rglob("*.log")
    log.unlink()
    question = "The last edits of “notes.txt” could not be recovered"
    with start(v, home, [], "z.txt") as app:
        app.wait("menus filled")
        command(v, "save all")
        answer(v, app, question, ["Escape"])
        sleep(0.3)
        assert path.read_text() == "one\n"
        v.key(CTRL, "q")
        assert app.process.wait(timeout=10) == 0
    with start(v, home, [], "z.txt") as app:
        app.wait("menus filled")
        command(v, "save all")
        answer(v, app, question, [ALT, "s"])
        wait_for(lambda: path.read_text() == "aone\n", lambda: path.read_text(), 10)
        v.key(ALT, "1")
        focus(v, "notes.txt")
        v.key(CTRL, "Home")
        type_text(v, "c")
        app.save()  # Nothing is asked any more.
        assert path.read_text() == "caone\n", path.read_text()
        app.process.kill()
    print("partly_recovered: saved once that was asked for, in the second start")


def unread_run(v, home):
    """F5 does not run while the unsaved text of a tab cannot be read, however often, and does afterwards."""
    configure(home)
    result = home / "result.txt"
    unsaved_edits(v, home, {"values.txt": "1\n", "main.py": "from pathlib import Path\nh = Path(__file__).parent\n(h / 'result.txt').write_text((h / 'values.txt').read_text())\n"}, "main.py")
    (log,) = (home / ".local/state/stc/recovery").rglob("*.log")
    log.chmod(0)
    with start(v, home, [], "main.py") as app:
        app.wait("menus filled")
        for n in (1, 2):
            v.key("F5")
            app.wait("message Run cancelled: the text of values.txt could not be recovered.", 10, count=n)
        assert not result.exists() and (home / "values.txt").read_text() == "1\n"
        next((home / ".local/state/stc/recovery").rglob("*.log")).chmod(0o600)
        v.key("F5")
        wait_for(lambda: result.exists() and result.read_text(), lambda: app.text()[-2000:], 15)
        assert result.read_text() == (home / "values.txt").read_text() == "ba1\n" or result.read_text() == "ab1\n", result.read_text()
        app.process.kill()
    print("unread_run: cancelled twice, and run with the text once that could be read")


def write_only(v, home):
    """A file that STC may write and not read any more can have another text, so a save asks."""
    configure(home)
    path = home / "notes.txt"
    path.write_text("OLD\n")
    with start(v, home, [path], "notes.txt", fresh=True) as app:
        app.wait("menus filled")
        type_text(v, "x")
        was = path.stat()
        with path.open("r+") as f:
            f.write("NEW\n")
        os.utime(path, ns=(was.st_atime_ns, was.st_mtime_ns))
        path.chmod(0o200)
        v.key(CTRL, "s")
        answer(v, app, "“notes.txt” cannot be read any more", ["Escape"])
        sleep(0.3)
        path.chmod(0o600)
        assert path.read_text() == "NEW\n"
        v.key(CTRL, "s")
        answer(v, app, "“notes.txt” changed on disk", [ALT, "o"])
        wait_for(lambda: path.read_text() == "xOLD\n", lambda: path.read_text(), 10)
        app.wait("history kept notes.txt")
        kept = sorted(gzip.open(p).read() for p in (home / ".local/state/stc/history").rglob("*.gz"))
        assert b"NEW\n" in kept, kept
        app.process.kill()
    print("write_only: asked first, and the other text is in the local history")


def quit_in_recovery(v, home):
    """Quit right after Save All waits until large unsaved texts are read and saved."""
    configure(home)
    path, line = home / "large.txt", "a line of text\n"
    unsaved_edits(v, home, {"large.txt": line * 1500000, "z.txt": "z\n"}, "z.txt")
    with start(v, home, [], "z.txt") as app:
        app.wait("menus filled")
        command(v, "save all")
        v.key(CTRL, "q")
        assert app.process.wait(timeout=30) == 0
    with path.open() as f:
        assert len(f.readline()) == len(line) + 2
    print("quit_in_recovery: saved before the end")


def lookalikes(v, home):
    configure(home)
    path = home / "draft.txt"
    path.write_text("one\n")
    mine, left = home / ".draft.txt.stc-backup", home / ".draft.txt.stc-00c0ffee1234"
    for file in (mine, left):
        file.write_text("mine")
        os.utime(file, (0, 0))
    with start(v, home, [path], "draft.txt", fresh=True) as app:
        v.key("x")
        app.save()
        assert mine.read_text() == "mine" and not left.exists()
    assert not [p.name for p in home.iterdir() if re.search(r"\.stc-[0-9a-f]{12}$", p.name)]
    print("lookalikes: saving removes only what a killed save left")


def run():
    only = sys.argv[1:]
    for test in (undo_in_save, failed_save, no_folder, locked_log, unread_log, no_memory, low_memory, low_replace, low_find_all, queued_saves, closing_in_save, one_at_a_time, quit_as_answered, reread_first, discarded_text, asked_in_save, marked, long_names, one_text, replaced_while_saved, through_links, recovered_tabs, partly_recovered, unread_run, write_only, quit_in_recovery, same_time, lookalikes):
        if only and test.__name__ not in only:
            continue
        with desktop() as (v, home):
            v.env.update(STC_TRACE="1")
            test(v, home)
    print("Safety tests passed")


if __name__ == "__main__":
    run()
