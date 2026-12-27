"""Unsaved text when something fails, or when Undo and typing meet a save.

undo_in_save: what is on the disk and on the screen differ, so the tab must not
be clean, whether Undo comes during the save or long after it. no_folder: STC
cannot keep unsaved text, says so, and asks before quitting. The others: text
left by an earlier STC whose log cannot be written, a file there is no memory
for, a save and a copy there is none for, the mark in the bottom bar, and files
that only look like STC's temporary ones.
"""

import os
import re
import resource
import signal
import sys
from pathlib import Path

from editor import CTRL, desktop, sleep, wait_for
from python import FAKE, dirty, python_settings
from workflow import ALT, SHIFT, configure, journals, start, type_text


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
    for test in (undo_in_save, failed_save, no_folder, locked_log, unread_log, no_memory, low_memory, low_replace, marked, long_names, lookalikes):
        if only and test.__name__ not in only:
            continue
        with desktop() as (v, home):
            v.env.update(STC_TRACE="1")
            test(v, home)
    print("Safety tests passed")


if __name__ == "__main__":
    run()
