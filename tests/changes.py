"""The old text of a change, Revert Change, Who Changed This Line and the local history.

Run with `python3 tests/changes.py [test ...]`.
"""

import re
import subprocess as sp
import sys

from blocks import goto
from editor import CTRL, clock, desktop, selected, sleep, wait_for
from project import command
from workflow import ALT, configure, start, type_text

OLD = "one\ntwo\nthree\nfour\nfive\nsix\nseven\n"
NEW = "one\n2\nthree\nfour\nadded\nfive\nseven\n"


def git(folder, *args):
    sp.run(["git", "-c", "user.name=Ada Lovelace", "-c", "user.email=ada@example.com", *args], cwd=folder, check=True, capture_output=True)


def repository(home, text=OLD, name="a.txt", said="First words"):
    root = home / "repo"
    root.mkdir(exist_ok=True)
    git(root, "init", "-q")
    (root / name).write_bytes(text.encode())
    git(root, "add", ".")
    git(root, "commit", "-qm", said)
    return root / name


def drawn(app):
    return re.findall(r"^inline diff (.*)$", app.text(), re.M)[-1]


def shows(app, want):
    wait_for(lambda: "\ninline diff" in app.text() and drawn(app) == want, lambda: f"{want}: {app.text()[-1500:]}")


def inline(v, home):
    """The old lines stand over the new ones, follow the text and go when the change does."""
    f = repository(home)
    f.write_text(NEW)
    configure(home)
    with start(v, home, [f], "a.txt", fresh=True) as app:
        app.wait("\nchanges ")
        goto(v, 2)
        v.key(CTRL, "k")
        v.key(CTRL, "slash")
        shows(app, "2:-1+1")
        goto(v, 5)
        command(v, "changes show or hide")
        shows(app, "2:-1+1 5:-0+1")
        goto(v, 7)  # "six" was removed above it.
        command(v, "changes show or hide")
        shows(app, "2:-1+1 5:-0+1 7:-1+0")
        # They move with the text, and are no part of it.
        goto(v, 1)
        type_text(v, "zero\n")
        sleep(0.8)
        assert drawn(app).endswith("3:-1+1 6:-0+1 8:-1+0"), drawn(app)
        assert app.clipboard().decode() == "zero\n" + NEW
        # Typing the old text again removes the change, and what showed it.
        goto(v, 3)
        v.key("End")
        v.key("BackSpace")
        type_text(v, "two")
        sleep(0.8)
        assert drawn(app).endswith("6:-0+1 8:-1+0") and "3:" not in drawn(app), drawn(app)
        # Another tab in between.
        v.key(CTRL, "n")
        sleep(0.2)
        v.key(CTRL, "w")
        sleep(0.3)
        assert drawn(app).endswith("8:-1+0"), drawn(app)
        goto(v, 4)  # A line as it was hides the rest.
        command(v, "changes show or hide")
        shows(app, "none")
        command(v, "changes show or hide")
        app.wait("message This line was not changed")
        app.save()
        assert f.read_text() == "zero\n" + NEW.replace("2", "two")


def reverting(v, home):
    """One change, the changes of a selection, one step of undo, and other line ends."""
    f = repository(home)
    f.write_text(NEW)
    configure(home, "mini_diff=false\n")
    with start(v, home, [f], "a.txt", fresh=True) as app:
        sleep(0.5)

        def becomes(want, said):
            app.wait("message " + said)
            app.save()
            assert f.read_bytes() == want.encode(), f.read_bytes()

        goto(v, 5)
        v.key(CTRL, "k")
        v.key(CTRL, "z")
        becomes(NEW.replace("added\n", ""), "The change was undone")
        v.key(CTRL, "z")
        app.save()
        assert f.read_text() == NEW
        goto(v, 7)
        command(v, "changes revert")
        app.wait("message The change was undone", count=2)
        app.save()
        assert f.read_text() == NEW.replace("five\n", "five\nsix\n"), f.read_text()
        goto(v, 1)
        command(v, "changes revert")
        app.wait("message This line was not changed")
        v.key(CTRL, "a")
        command(v, "changes revert")
        becomes(OLD, "2 changes were undone")
        command(v, "changes revert")
        app.wait("message No line was changed")
    f = repository(home, OLD.replace("\n", "\r\n"), "dos.txt")
    f.write_bytes(NEW.replace("\n", "\r\n").encode())
    with start(v, home, [f], "dos.txt", fresh=True) as app:
        sleep(0.5)
        v.key(CTRL, "a")
        command(v, "changes revert")
        app.wait("message 3 changes were undone")
        app.save()
        assert f.read_bytes() == OLD.replace("\n", "\r\n").encode(), f.read_bytes()


def blaming(v, home):
    """The commit of a line that has moved since, and lines that no commit has."""
    f = repository(home)
    f.write_text(OLD.replace("five", "V"))
    git(f.parent, "commit", "-qam", "Roman numbers")
    configure(home)
    with start(v, home, [f], "a.txt", fresh=True) as app:
        sleep(0.4)
        type_text(v, "new\n")
        goto(v, 6)
        v.key(CTRL, "k")
        v.key(CTRL, "g")
        app.wait("Ada Lovelace: Roman numbers")
        assert "hover shown" in app.text()
        goto(v, 5)
        app.wait("hover closed")
        command(v, "git who changed")
        app.wait("Ada Lovelace: First words")
        goto(v, 1)
        command(v, "git who changed")
        app.wait("message Not committed yet")
    lone = home / "alone.txt"
    lone.write_text("x\n")
    with start(v, home, [lone], "alone.txt", fresh=True) as app:
        sleep(0.3)
        command(v, "git who changed")
        app.wait("message This file is not in a git repository")


def history(v, home):
    """A version for each save and the one before the first; opened beside, restored, and forgotten."""
    configure(home)
    f = home / "notes.txt"
    f.write_text("before STC\n")
    with start(v, home, [f], "notes.txt", fresh=True) as app:
        sleep(0.3)
        for n in range(2):
            type_text(v, f"line {n}\n")
            app.save()
            app.wait("history kept notes.txt", count=n + 1)
        app.save()  # The same text is not kept again.
        app.wait("history kept notes.txt", count=3)
        now = f.read_text()
        assert now == "line 0\nline 1\nbefore STC\n"

        def listed(count, times):
            command(v, "file local history")
            app.wait(f"history listed {count}\n", count=times)
            sleep(0.3)

        listed(3, 1)
        v.key("Down")
        v.key("Return")  # The second one.
        sleep(0.3)
        v.key("Down")
        v.key("Return")  # Restore.
        app.wait("message The text is that of Today")
        app.save()
        assert f.read_text() == "line 0\nbefore STC\n", f.read_text()
        app.wait("history kept notes.txt", count=4)
        listed(4, 1)
        for _ in range(3):
            v.key("Down")
        v.key("Return")  # The oldest: the file as STC found it.
        sleep(0.3)
        v.key("Return")  # Beside.
        app.wait("history opened bytes=11")
        sleep(0.3)
        v.key(CTRL, "1")
        command(v, "file delete local history")
        app.wait("confirm Delete the local history")
        sleep(0.4)
        v.key(ALT, "d")
        app.wait("message The local history of notes.txt was deleted")
        sleep(0.3)
        command(v, "file local history")
        app.wait("message No versions of notes.txt yet")
    kept = home / ".local/state/stc/history"
    assert not list(kept.rglob("*.gz")), list(kept.rglob("*"))
    configure(home, "", "")
    (home / ".config/stc/settings-user.ini").write_text("[files]\nlocal_history=false\n")
    with start(v, home, [f], "notes.txt", fresh=True) as app:
        sleep(0.3)
        type_text(v, "x")
        app.save()
        sleep(0.3)
    assert not kept.exists() or not list(kept.rglob("*.gz"))


def history_full(v, home):
    """A version that cannot be kept is said once, until it works again."""
    configure(home)
    f = home / "notes.txt"
    f.write_text("original\n")
    kept = home / ".local/state/stc/history"
    kept.mkdir(parents=True)
    kept.chmod(0o500)
    says = "message notes.txt is saved, but the local history cannot keep a copy: permission denied."
    try:
        with start(v, home, [f], "notes.txt") as app:
            sleep(0.3)
            type_text(v, "a")
            app.save()
            app.wait(says)
            assert f.read_text() == "aoriginal\n"
            assert "history kept" not in app.text()
            type_text(v, "b")
            app.save()
            sleep(0.5)
            assert app.text().count(says) == 1
            kept.chmod(0o700)
            type_text(v, "c")
            app.save()
            app.wait("history kept notes.txt")
            kept.chmod(0o500)
            for folder in kept.iterdir():
                folder.chmod(0o500)
            type_text(v, "d")
            app.save()
            app.wait(says, count=2)
            for folder in kept.iterdir():
                folder.chmod(0o700)
    finally:
        kept.chmod(0o700)
    print("history_full: a version that is not kept is said")


TESTS = [inline, reverting, blaming, history, history_full]


def run():
    names = sys.argv[1:]
    for test in TESTS:
        if names and test.__name__ not in names:
            continue
        with desktop() as (v, home):
            begin = clock()
            v.env.update(STC_TRACE="1")
            test(v, home)
            print(f"{test.__name__}: passed in {clock() - begin:.1f} s", flush=True)


if __name__ == "__main__":
    run()
