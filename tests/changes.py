"""The old text of a change, Revert Change, Who Changed This Line and the local history.

Run with `python3 tests/changes.py [test ...]`.
"""

import gzip
import os
import re
import subprocess as sp
import sys
import time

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
            # That one is only on the disk, so the next save keeps it first.
            type_text(v, "e")
            app.save()
            app.wait("history kept notes.txt", count=2)
            texts = [gzip.open(p).read() for p in kept.rglob("*.gz")]
            assert b"abcdoriginal\n" in texts and b"abcdeoriginal\n" in texts, texts
    finally:
        kept.chmod(0o700)
    print("history_full: a version that is not kept is said")


def history_limits(v, home):
    """Old versions go by the days in the settings, and not for a save that is cancelled."""
    configure(home, "\n[files]\nlocal_history_days=365\n")
    f = home / "notes.txt"
    folder = home / ".local/state/stc/history"
    f.write_text("original\n")
    from display import wait_window

    def kept():
        return sorted(gzip.open(p).read() for p in folder.rglob("*.gz"))

    with start(v, home, [f], "notes.txt", fresh=True) as app:
        app.wait("menus filled")
        type_text(v, "x")
        app.save()
        app.wait("history kept notes.txt")
        past = time.time() - 60 * 24 * 3600
        for copy in folder.rglob("*.gz"):
            os.utime(copy, (past, past))
        type_text(v, "y")
        sleep(0.2)
        f.write_text("external\n")
        v.key(CTRL, "s")
        app.wait("dialog “notes.txt” changed on disk")
        all_three = [b"external\n", b"original\n", b"xoriginal\n"]
        assert kept() == all_three, kept()
        wait_window(v, "STC")
        sleep(0.3)
        v.key("Escape")
        app.wait("answer 0")
        sleep(0.3)
        assert f.read_text() == "external\n" and kept() == all_three, kept()
        app.process.kill()
    print("history_limits: nothing goes before its time or before the answer")


def history_labels(v, home):
    """Which version is the one of now is told for large files and for those with a byte order mark; what cannot be read is said."""
    from display import wait_window

    configure(home)
    row = "one two three four\n"
    cases = (("big.txt", row.encode() * 115000, ["as it is now", "2,2 MB"]),
             ("bom.txt", b"\xef\xbb\xbfone\ntwo\n", ["as it is now", "since then +1 −1 lines"]),
             ("wide.txt", "\ufeffone\ntwo\n".encode("utf-16-le"), ["as it is now", "since then +1 −1 lines"]),
             ("plain.txt", b"one\ntwo\n", ["as it is now", "since then +1 −1 lines"]))
    for name, data, want in cases:
        f = home / name
        f.write_bytes(data)
        with start(v, home, [f], name, fresh=True) as app:
            sleep(0.3)
            type_text(v, "x")
            app.save()
            app.wait(f"history kept {name}")
            command(v, "file local history")
            app.wait("history listed 2\n")
            got = [line.split(" · ")[0] for line in re.findall(r"^version (.*)", app.text(), re.M)]
            assert [g.replace("2.2", "2,2").replace("\xa0", " ") for g in got] == want, (name, got)
    f = home / "closed.txt"
    f.write_text("original\n")
    with start(v, home, [f], "closed.txt", fresh=True) as app:
        sleep(0.3)
        f.chmod(0o200)
        type_text(v, "x")
        v.key(CTRL, "s")
        app.wait("dialog “closed.txt” cannot be read any more")
        wait_window(v, "STC")
        sleep(0.3)
        v.key(ALT, "o")
        app.wait("message closed.txt is saved, but the local history lacks the text from before: permission denied.")
        app.wait("history kept closed.txt")
        f.chmod(0o600)
        assert f.read_text() == "xoriginal\n"
    print("history_labels: large files, byte order marks, and an original that cannot be read")


def as_opened(v, home):
    """A file git does not know keeps its marks through saves, until it is opened or read again."""
    f, new = home / "plain.txt", home / "new.txt"
    f.write_text(OLD)
    configure(home)

    def last(app, name="plain.txt"):
        return (re.findall(rf"^changes {name} against=(.*) us=", app.text(), re.M) or [""])[-1]

    def becomes(app, want, name="plain.txt"):
        wait_for(lambda: last(app, name) == want, lambda: f"{last(app, name)!r}, not {want!r}: {app.text()[-1500:]}")

    with start(v, home, [f], "plain.txt", fresh=True) as app:
        # Saved before the first comparison may have been made.
        v.key("x")
        app.wait("edit us=")
        app.save()
        becomes(app, "opened added=0 modified=1 removed=0")
        goto(v, 3)
        type_text(v, "y")
        app.save()
        sleep(0.8)
        becomes(app, "opened added=0 modified=2 removed=0")
        assert f.read_text() == "xone\ntwo\nythree\nfour\nfive\nsix\nseven\n"
        # The old text and Revert Change are of the opened version too.
        command(v, "changes show or hide")
        shows(app, "3:-1+1")
        command(v, "changes revert")
        app.wait("message The change was undone")
        app.save()
        sleep(0.8)
        assert f.read_text() == "x" + OLD
        becomes(app, "opened added=0 modified=1 removed=0")
        # Read again from the disk, with what another program wrote, it starts anew.
        sleep(0.1)
        f.write_text("zero\n" + OLD)
        command(v, "file revert")
        app.wait("message Reloaded plain.txt")
        becomes(app, "disk added=0 modified=0 removed=0")
        goto(v, 1)
        type_text(v, "z")
        app.save()
        becomes(app, "opened added=0 modified=1 removed=0")
        # What another program writes while the text has changes is not what was opened.
        for how in ("overwrite", "cancel", "unsaved", "delete"):
            v.key(CTRL, "w")
            sleep(0.3)
            f.write_text(OLD)
            sp.run([app.process.args[0], f], env=v.env, cwd=home, timeout=10, check=True)
            becomes(app, "disk added=0 modified=0 removed=0")
            v.key("x")
            wait_for(lambda: last(app).endswith(" added=0 modified=1 removed=0"), lambda: last(app))
            f.unlink()
            if how != "delete":
                f.write_text(OLD.replace("one", "other"))
            asked = app.text().count("dialog “plain.txt” changed on disk")
            if how in ("overwrite", "cancel"):
                v.key(CTRL, "s")
                app.wait("dialog “plain.txt” changed on disk", count=asked + 1)
                sleep(0.3)
                v.key(*((ALT, "o") if how == "overwrite" else ("Escape",)))
                sleep(0.6)
            elif how == "delete":
                app.save()
            if how in ("overwrite", "delete"):
                becomes(app, "opened added=0 modified=1 removed=0")
                assert f.read_text() == "x" + OLD
            done = app.text().count("message The change was undone")
            command(v, "changes revert")
            app.wait("message The change was undone", count=done + 1)
            assert app.clipboard().decode() == OLD, how
            app.save() if how in ("overwrite", "delete") else None
            if how not in ("overwrite", "delete"):
                command(v, "file revert")  # Asks nothing where Undo-like steps left no change.
                sleep(0.5)
                if "dialog Discard" in app.text().split("message The change was undone")[-1]:
                    v.key(ALT, "d")
                    sleep(0.5)
        v.key(CTRL, "w")
        sleep(0.3)
        f.write_text("z" + OLD)
        sp.run([app.process.args[0], f], env=v.env, cwd=home, timeout=10, check=True)
        becomes(app, "disk added=0 modified=0 removed=0")
        # Closed and opened again.
        v.key(CTRL, "w")
        sleep(0.3)
        sp.run([app.process.args[0], f], env=v.env, cwd=home, timeout=10, check=True)
        becomes(app, "disk added=0 modified=0 removed=0")
        # A new file has nothing to compare with before its first save.
        sp.run([app.process.args[0], new], env=v.env, cwd=home, timeout=10, check=True)
        app.wait("message new.txt is a new file")
        type_text(v, "a\nb\n")
        app.save()
        becomes(app, "disk added=0 modified=0 removed=0", "new.txt")
        type_text(v, "c\n")
        app.save()
        becomes(app, "opened added=1 modified=0 removed=0", "new.txt")
        # Once git knows it, git's version counts.
        git(home, "init", "-q")
        git(home, "add", "new.txt")
        type_text(v, "d\n")
        app.save()
        becomes(app, "git added=1 modified=0 removed=0", "new.txt")
    print("as_opened: marks last through saves until the file is opened again")


def beyond_git(v, home):
    """The opened text is known also when git knew the file, and does not any more."""
    configure(home)
    f = repository(home)
    copy = home / "copy.txt"
    for case in ("at once", "a little later", "changed before", "removed"):
        copy.unlink(missing_ok=True)
        f.write_text(OLD)
        git(home / "repo", "add", "a.txt")
        with start(v, home, [f], "a.txt", fresh=True) as app:
            app.wait("against=git")
            app.wait("menus filled")
            target, before = copy, OLD
            if case == "removed":
                target = f
                v.key("x")
                app.wait("edit us=")
                sleep(0.5)
                git(home / "repo", "rm", "-q", "--cached", "a.txt")
            else:
                if case == "changed before":
                    before = "w" + OLD
                    v.key("w")
                    app.wait("edit us=")
                command(v, "file save as")
                app.wait("dialog file")
                sleep(0.6)
                v.key(CTRL, "a")
                type_text(v, str(copy))
                sleep(0.2)
                v.key("Return")
                app.wait("saved bytes=")
                if case == "a little later":
                    sleep(0.045)
                v.key("x")
            sleep(0.5)
            app.save()
            assert target.read_text() == before[:-len(OLD)] + "x" + OLD
            # The mark is still there, and Revert Change goes back.
            wait_for(lambda: re.findall(r"^changes \S+ against=(.*) us=", app.text(), re.M)[-1] == "opened added=0 modified=1 removed=0", lambda: app.text()[-1500:])
            command(v, "changes revert")
            app.wait("message The change was undone")
            assert app.clipboard().decode() == before, case
    print("beyond_git: Save As and git rm --cached keep the opened text")


def history_old(v, home):
    """The text that a save replaces is kept, however long ago the file was changed, and can be restored."""
    from safety import save_over

    configure(home)
    old, draft = home / "old.txt", home / "draft.txt"
    kept = home / ".local/state/stc/history"
    past = time.time() - 400 * 24 * 3600

    def restore_oldest(app, versions):
        command(v, "file local history")
        app.wait(f"history listed {versions}\n")
        sleep(0.4)
        for _ in range(versions - 1):
            v.key("Down")
        v.key("Return")
        sleep(0.4)
        v.key("Down")
        v.key("Return")
        app.wait("message The text is that of ")
        app.save()

    for over in (False, True):
        old.write_text("original\n")
        draft.write_text("replacement\n")
        os.utime(old, (past, past))
        with start(v, home, [draft if over else old], "draft.txt" if over else "old.txt", fresh=True) as app:
            app.wait("menus filled")
            if over:
                save_over(v, old)
            else:
                v.key("x")
                app.save()
            app.wait("history kept old.txt")
            assert old.read_text() == ("replacement\n" if over else "xoriginal\n")
            restore_oldest(app, 2)
            assert old.read_text() == "original\n", old.read_text()
            app.wait("history kept old.txt", count=2)
            app.process.kill()

    # The same with a history that has the text, but none since.
    for copy in kept.rglob("*.gz"):
        os.utime(copy, (past, past))
    with start(v, home, [old], "old.txt") as app:
        app.wait("menus filled")
        type_text(v, "new ")
        app.save()
        app.wait("history kept old.txt")
        wait_for(lambda: len(list(kept.rglob("*.gz"))) == 2, lambda: str(list(kept.rglob("*.gz"))))
        restore_oldest(app, 2)
        assert old.read_text() == "original\n", old.read_text()
        app.process.kill()
    print("history_old: after Ctrl+S, Save As, and a long time without a save")


def history_outside(v, home):
    """What another program wrote since the last save is kept too when a save replaces it."""
    import shutil

    import display
    from display import wait_window
    from safety import save_over

    configure(home)
    old, draft = home / "old.txt", home / "draft.txt"
    folder = home / ".local/state/stc/history"
    past = time.time() - 400 * 24 * 3600

    def kept():
        """The oldest first."""
        return [gzip.open(p).read() for p in sorted(folder.rglob("*.gz"), key=lambda p: int(p.name.split("-")[0]))]

    def first(encoding="utf-8"):
        shutil.rmtree(folder, ignore_errors=True)
        old.write_bytes("año\n".encode(encoding))
        draft.write_text("replacement\n")
        with start(v, home, [old], "old.txt", fresh=True) as app:
            app.wait("menus filled")
            v.key("x")
            app.save()
            app.wait("history kept old.txt")
            app.process.kill()
        bom = b"\xef\xbb\xbf" if encoding == "utf-8-sig" else b""
        assert kept() == [bom + "año\n".encode(), bom + "xaño\n".encode()], kept()
        return kept()

    for way in ("saved", "over", "aged"):
        had = first()
        old.write_text("external\n")
        if way == "aged":
            for copy in folder.rglob("*.gz"):
                os.utime(copy, (past, past))
        # The history is still there, so this is not a fresh start.
        with start(v, home, [old if way == "saved" else draft], "old.txt" if way == "saved" else "draft.txt") as app:
            app.wait("menus filled")
            if way == "saved":
                v.key("y")
                app.save()
            else:
                save_over(v, old)
            app.wait("history kept old.txt")
            new = b"yexternal\n" if way == "saved" else b"replacement\n"
            assert old.read_bytes() == new
            assert kept() == (had[1:] if way == "aged" else had) + [b"external\n", new], (way, kept())
            if way == "saved":  # A save over what STC wrote adds one copy.
                v.key("z")
                app.save()
                app.wait("history kept old.txt", count=2)
                assert len(kept()) == 5, kept()
            app.process.kill()

    # While it is open: read again, or replaced after the question.
    for way in ("reloaded", "overwritten"):
        first()
        with start(v, home, [old], "old.txt") as app:
            app.wait("menus filled")
            if way == "overwritten":
                v.key("m")
                app.wait("edit us=")
            old.write_text("external\n")
            display.focus(v.d, v.root, 1, 0)  # Away and back, as after work in the other program.
            display.sync(v.d, 0)
            sleep(0.3)
            wait_window(v, "old.txt")
            app.wait("message Reloaded old.txt" if way == "reloaded" else "message old.txt changed on disk", 10)
            v.key("y")
            v.key(CTRL, "s")
            if way == "overwritten":
                app.wait("dialog “old.txt” changed on disk")
                wait_window(v, "STC")
                sleep(0.3)
                v.key(ALT, "o")
            app.wait("history kept old.txt")
            assert kept()[-2:] == [b"external\n", old.read_bytes()] and len(kept()) == 4, (way, kept())
            app.process.kill()

    # A file that nobody else changed gives no copy more, whatever it is written as.
    for encoding in ("latin-1", "utf-8-sig"):
        first(encoding)
        with start(v, home, [old], "old.txt") as app:
            app.wait("menus filled")
            v.key("y")
            app.save()
            app.wait("history kept old.txt")
            assert len(kept()) == 3, (encoding, kept())
            app.process.kill()
    print("history_outside: after Ctrl+S, Save As, Overwrite and a reload")


TESTS = [as_opened, beyond_git, inline, reverting, blaming, history, history_old, history_outside, history_full, history_limits, history_labels]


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
