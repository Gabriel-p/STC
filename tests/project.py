"""Milestone 3 workflows: project folders, Go to File, the side bar and Find in Files.

The exit test is navigate_while_indexing: STC opens the 50,000-file fixture
with a slowed scan, and the side bar, Go to File and typing are used before
the index completes. find_and_cancel then starts, supersedes and cancels
project searches while typing, and checks unsaved text is searched.
"""

import os
import re
import shutil
import subprocess as sp
import sys
from pathlib import Path

from editor import APP, CTRL, clock, desktop, put, sleep, wait_for
from workflow import ALT, SHIFT, configure, start, type_text

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "bench"))
from display import wait_window  # noqa: E402

FIXTURE = Path(__file__).resolve().parents[1] / "bench/fixtures/project"


def latencies(text, since=0):
    return [int(n) / 1000 for n in re.findall(r"edit us=(\d+)", text[since:])]


def p95(values):
    values = sorted(values)
    return values[max(0, int(len(values) * 0.95 + 0.5) - 1)]


def command(v, name):
    """Runs a command through the command palette."""
    v.key(CTRL, SHIFT, "p")
    sleep(0.2)
    type_text(v, name)
    sleep(0.15)
    v.key("Return")
    sleep(0.2)


def navigate_while_indexing(v, home):
    configure(home)
    shutil.copy(FIXTURE.parent / "source/small.py", home / "small.py")
    # 500 folders at 40 ms each on four threads: about five seconds of scanning.
    v.env["STC_SCAN_DELAY_US"] = "40000"
    try:
        with start(v, home, [FIXTURE, home / "small.py"], "small.py (project)", fresh=True) as app:
            assert "index files=" not in app.text(), "the index finished before the test began"
            sleep(0.4)  # Some folders are read.
            # Go to File answers from the partial index.
            v.key(CTRL, "p")
            sleep(0.1)
            type_text(v, "module")
            app.wait("query=module")
            partial = re.findall(r"palette us=(\d+) frame=\d+ rows=(\d+) query=module\n", app.text())
            assert partial and int(partial[-1][1]) > 0, "no rows from the partial index"
            v.key("Escape")
            # Typing stays responsive while folders are read.
            mark = len(app.text())
            v.key(CTRL, "End")
            for i in range(40):
                v.key("x" if i % 2 == 0 else "BackSpace")
                sleep(0.02)
            sleep(0.2)
            during = latencies(app.text(), mark)
            # The side bar: open a folder from the keyboard and preview a file.
            command(v, "focus side bar")
            type_text(v, "unit000")  # The tree's type-ahead search.
            sleep(0.2)
            v.key("Return")
            app.wait("tree fill rel=unit000 rows=100")
            v.key("Down")
            app.wait("preview module_000_40.py")
            wait_window(v, "module_000_40.py")
            indexing = "index files=" not in app.text()
            app.wait("index files=50001 ", 30)
            assert indexing, "the index finished before the side bar was used"
            assert len(during) >= 30 and max(during) < 100, during
            # A previewed file is replaced by the next preview.
            v.key("Down")
            app.wait("preview module_000_41.py")
            sleep(0.3)
            assert app.text().count("load module_000_40.py") == 1
            # Complete index: the fixture's top hits, then Escape restores.
            v.key(CTRL, "p")
            sleep(0.1)
            type_text(v, "probez")
            app.wait("query=probez")
            sleep(0.4)
            wait_window(v, "probez_000_20.py")
            v.key("Escape")
            wait_window(v, "module_000_41.py")
            v.key(CTRL, "p")
            sleep(0.1)
            type_text(v, "probeq:2")
            app.wait("query=probeq:2")
            v.key("Return")
            wait_window(v, "probeq_000_00.py")
            # Ignored and excluded files are not offered.
            v.key(CTRL, "p")
            sleep(0.1)
            type_text(v, "ignored")
            app.wait("rows=0 query=ignored")
            v.key("Escape")
            # Go to Symbol in the original file.
            v.key(ALT, "1")
            wait_window(v, "small.py")
            v.key(CTRL, "r")
            sleep(0.1)
            type_text(v, "sample000003")
            sleep(0.2)
            v.key("Return")
            app.wait("goto symbol line=")
            line = re.findall(r"goto symbol line=(\d+)", app.text())[-1]
            source = (home / "small.py").read_text().splitlines()
            assert source[int(line) - 1].startswith("def sample_000003"), line
            palette = [int(n) / 1000 for n in re.findall(r"palette us=(\d+)", app.text())]
            print(
                f"navigate_while_indexing: typing during scan p95 {p95(during):.1f} ms "
                f"max {max(during):.1f} ms over {len(during)} keys; palette updates "
                f"p95 {p95(palette):.1f} ms over {len(palette)}"
            )
    finally:
        v.env.pop("STC_SCAN_DELAY_US", None)


def find_and_cancel(v, home):
    configure(home)
    shutil.copy(FIXTURE.parent / "source/small.py", home / "small.py")
    v.env["STC_SEARCH_DELAY_US"] = "800"  # About five seconds for 50,000 files on 8 threads.
    try:
        with start(v, home, [FIXTURE, home / "small.py"], "small.py (project)", fresh=True) as app:
            app.wait("index files=50001 ", 20)
            # A search superseded by the next one.
            v.key(CTRL, SHIFT, "f")
            sleep(0.2)
            type_text(v, "VALUE")
            v.key("Return")
            app.wait("search started files=50001")
            sleep(0.2)
            v.key(CTRL, SHIFT, "f")
            sleep(0.1)
            v.key(CTRL, "a")
            type_text(v, "probe")
            v.key("Return")
            app.wait("search superseded")
            app.wait("search started files=50001", count=2)
            # Typing in a file while the second search runs.
            v.key(ALT, "1")
            wait_window(v, "small.py")
            mark = len(app.text())
            v.key(CTRL, "End")
            for i in range(40):
                v.key("x" if i % 2 == 0 else "BackSpace")
                sleep(0.02)
            sleep(0.1)
            running = "search done" not in app.text()[mark:]
            during = latencies(app.text(), mark)
            # Cancel it from the command palette.
            command(v, "cancel find in files")
            app.wait("search done")
            done = re.findall(
                r"search done files=(\d+) matches=(\d+) ms=(\d+) cancelled=(\d) searched=(\d+)", app.text()
            )[-1]
            assert 0 < int(done[4]) < 50001, done
            assert running, "the search ended before typing finished"
            assert done[3] == "1", done
            assert len(during) >= 30 and max(during) < 100, during
            # A full search, without the delay, finds the 40 probe files.
            v.env.pop("STC_SEARCH_DELAY_US", None)
        with start(v, home, [FIXTURE, home / "small.py"], "small.py (project)", fresh=True) as app:
            app.wait("index files=50001 ", 20)
            v.key(CTRL, SHIFT, "f")
            sleep(0.2)
            type_text(v, "VALUE")
            v.key("Return")
            app.wait("search done")
            full = re.findall(r"search done files=(\d+) matches=(\d+) ms=(\d+)", app.text())[-1]
            assert full[:2] == ("50000", "50000"), full
            # F6 opens the first result with the match selected.
            v.key("F6")
            wait_window(v, "module_000_40.py")
            app.wait("load module_000_40.py")
            sleep(0.3)
            # Unsaved text is searched instead of the file on disk.
            type_text(v, "UNSAVEDTOKEN ")
            v.key(CTRL, SHIFT, "f")
            sleep(0.1)
            v.key(CTRL, "a")
            type_text(v, "UNSAVEDTOKEN")
            v.key("Return")
            app.wait("search done", count=2)
            unsaved = re.findall(r"search done files=(\d+) matches=(\d+)", app.text())[-1]
            assert unsaved == ("1", "1"), unsaved
            print(
                f"find_and_cancel: full search {full[2]} ms; typing during a search p95 "
                f"{p95(during):.1f} ms max {max(during):.1f} ms; cancelled after "
                f"{done[4]} of 50,001 files"
            )
    finally:
        v.env.pop("STC_SEARCH_DELAY_US", None)


def ignore_rules_and_tree(v, home):
    configure(home)
    proj = home / "proj"
    shutil.rmtree(proj, ignore_errors=True)
    (proj / "src/sub").mkdir(parents=True)
    (proj / "build").mkdir()
    (proj / ".git").mkdir()
    (proj / ".gitignore").write_text("build/\n*.tmp\n")
    (proj / "src/.gitignore").write_text("!keep.tmp\n")
    (proj / "src/app.py").write_text("def main():\n    return 1\n")
    (proj / "src/keep.tmp").write_text("kept\n")
    (proj / "src/drop.tmp").write_text("dropped\n")
    (proj / "src/sub/deep.tex").write_text("\\section{Deep}\n")
    (proj / "build/out.py").write_text("generated\n")
    (proj / ".git/HEAD").write_text("ref\n")
    (proj / "paper.aux").write_text("aux\n")
    (proj / "fig.pdf").write_bytes(b"%PDF-1.4\x00")
    (proj / "loop").symlink_to(".")
    (proj / "again").symlink_to("src")
    with start(v, home, [proj, proj / "src/app.py"], "app.py (proj)", fresh=True) as app:
        # .gitignore, src/.gitignore, app.py, keep.tmp and deep.tex, once.
        app.wait("index files=5 ")
        # The tree hides excluded files and shows ignored ones dimmed.
        app.wait("tree fill rel= rows=6")  # again, build, loop, src, .gitignore, fig.pdf
        v.key(CTRL, "p")
        sleep(0.1)
        type_text(v, "deep")
        app.wait("rows=1 query=deep")
        v.key("Return")
        wait_window(v, "deep.tex")
        # A file created outside STC appears in the tree and in Go to File.
        command(v, "reveal in side bar")
        app.wait("tree fill rel=src rows=")
        before = app.text().count("tree refresh rel=src ")
        (proj / "src/fresh.py").write_text("x = 1\n")
        wait_for(lambda: app.text().count("tree refresh rel=src ") > before, "no tree refresh", 6)
        app.wait("index files=6 ", 8)
        v.key(CTRL, "p")
        sleep(0.1)
        type_text(v, "fresh")
        app.wait("rows=1 query=fresh")
        v.key("Escape")
        # CLI reuse: a folder and a file:line go to the running instance.
        other = home / "other"
        other.mkdir(exist_ok=True)
        (other / "notes.py").write_text("a = 1\nb = 2\nc = 3\n")
        sp.run([APP, other], env=v.env, cwd=home, timeout=10, check=True)
        wait_window(v, "(other)")
        app.wait("index files=1 ")
        sp.run([APP, str(other / "notes.py") + ":3"], env=v.env, cwd=home, timeout=10, check=True)
        wait_window(v, "notes.py (other)")
        print("ignore_rules_and_tree: ignore rules, symlinks, live tree and CLI reuse")


def replace_with_recheck(v, home):
    configure(home)
    proj = home / "rep"
    shutil.rmtree(proj, ignore_errors=True)
    proj.mkdir()
    (proj / "a.py").write_text("foo = 1\nfoo()\n")
    (proj / "b.py").write_text("x = foo\n")
    (proj / "c.py").write_text("unrelated\n")
    with start(v, home, [proj, proj / "c.py"], "c.py (rep)", fresh=True) as app:
        app.wait("index files=3 ")
        v.key(CTRL, SHIFT, "f")
        sleep(0.2)
        type_text(v, "foo")
        v.key("Tab")
        v.key("Tab")
        type_text(v, "bar")
        v.key("Return")  # Replace: searches first, then asks.
        app.wait("search done files=2 matches=3")
        app.wait("dialog Replace 3 matches in 2 files?")
        v.key("Escape")  # Cancel the first time.
        app.wait("answer 0")
        # The file changes on disk after the search: its match is rechecked.
        (proj / "b.py").write_text("x = qux\n")
        v.key(CTRL, SHIFT, "f")
        sleep(0.2)
        v.key("Tab")
        v.key("Tab")
        v.key("Return")
        app.wait("dialog Replace 3 matches in 2 files?", count=2)
        v.key(ALT, "r")
        app.wait("replaced 2 skipped=1")
        command(v, "save all")
        wait_for(lambda: (proj / "a.py").read_text() == "bar = 1\nbar()\n", "a.py not replaced", 6)
        assert (proj / "b.py").read_text() == "x = qux\n"
        assert (proj / "c.py").read_text() == "unrelated\n"
        print("replace_with_recheck: replaced 2, skipped the changed match")


def replace_preview(v, home):
    """Replace shows the files and what becomes of their lines, and leaves out those without a mark."""
    configure(home)
    proj = home / "pre"
    shutil.rmtree(proj, ignore_errors=True)
    proj.mkdir()
    texts = {"a.py": "foo = foo\n", "b.py": "x = foo\n", "c.py": "foo\nfoo\nfoo\n", "d.py": "nothing\n"}
    for name, text in texts.items():
        (proj / name).write_text(text)

    def ask(count):
        v.key(CTRL, SHIFT, "f")
        sleep(0.2)
        v.key("Tab")
        v.key("Tab")
        v.key("Return")
        app.wait("dialog Replace 6 matches in 3 files?", count=count)
        app.wait("replace preview a.py lines=1", count=count)
        wait_window(v, "Replace in Files")

    with start(v, home, [proj, proj / "d.py"], "d.py (pre)", fresh=True) as app:
        app.wait("index files=4 ")
        v.key(CTRL, SHIFT, "f")
        sleep(0.2)
        type_text(v, "foo")
        v.key("Tab")
        v.key("Tab")
        type_text(v, "bar")
        v.key("Escape")
        ask(1)
        app.wait("replace chosen files=3 matches=6")
        v.key("Down")
        app.wait("replace preview b.py lines=1")
        v.key("space")
        app.wait("replace chosen files=2 matches=5")
        # None at all leaves nothing to replace.
        v.key(ALT, "a")
        app.wait("replace chosen files=3 matches=6", count=2)
        v.key(ALT, "a")
        app.wait("replace chosen files=0 matches=0")
        v.key(ALT, "r")
        sleep(0.3)
        assert "answer" not in app.text()
        v.key(ALT, "a")
        app.wait("replace chosen files=3 matches=6", count=3)
        v.key("Tab")  # Alt+A left the focus on the box for all files.
        v.key("space")
        app.wait("replace chosen files=2 matches=5", count=2)
        v.key("Escape")
        app.wait("answer 0")
        # What was chosen is kept while the search is the same. Several rows change at once.
        ask(2)
        app.wait("replace chosen files=2 matches=5", count=3)
        v.key(SHIFT, "Down")
        app.wait("replace preview b.py lines=1", count=2)
        v.key("space")
        app.wait("replace chosen files=3 matches=6", count=4)
        v.key("space")
        app.wait("replace chosen files=1 matches=3")
        v.key(ALT, "r")
        app.wait("answer 1")
        app.wait("message Replaced 3 matches in 1 file · 2 files left out. Review and save the changed files.")
        command(v, "save all")
        wait_for(lambda: (proj / "c.py").read_text() == "bar\nbar\nbar\n", "c.py not replaced", 6)
        assert all((proj / name).read_text() == texts[name] for name in ("a.py", "b.py", "d.py"))
    print("replace_preview: files looked at, left out, remembered and replaced")


def replace_after_change(v, home):
    """What a pattern asks of the text around a match, or a group in it, is checked again before replacing."""
    configure(home)
    proj = home / "ctx"
    shutil.rmtree(proj, ignore_errors=True)
    proj.mkdir()
    names = ("a.txt", "b.txt", "c.txt", "d.txt")

    def field(text):
        put(v, text)
        v.key(CTRL, "a")
        v.key(CTRL, "v")
        sleep(0.1)

    for name in names:
        (proj / name).write_text("foo bar\n")
    (proj / "e.py").write_text("unrelated\n")
    with start(v, home, [proj, proj / "e.py"], "e.py (ctx)", fresh=True) as app:
        app.wait("index files=5 ")
        v.key(CTRL, SHIFT, "f")
        sleep(0.3)
        v.click(35, 487)  # Regular expressions, the first of the options.
        sleep(0.2)
        v.key(CTRL, SHIFT, "f")
        sleep(0.2)
        field("foo(?= bar)")
        v.key("Tab")
        v.key("Tab")
        field("new")
        v.key("Return")
        app.wait("dialog Replace 4 matches in 4 files?")
        (proj / "a.txt").write_text("foo baz\n")  # No longer a match.
        (proj / "b.txt").write_text("foo bar\nmore\n")  # Changed, and one still.
        (proj / "c.txt").write_text("qux bar\n")
        v.key(ALT, "r")
        app.wait("replaced 2 skipped=2")
        command(v, "save all")
        wait_for(lambda: (proj / "d.txt").read_text() == "new bar\n", "d.txt not replaced", 6)
        sleep(0.3)
        got = [(proj / name).read_text() for name in names]
        assert got == ["foo baz\n", "new bar\nmore\n", "qux bar\n", "new bar\n"], got
        v.key(CTRL, SHIFT, "f")
        sleep(0.2)
        field("^|more")
        v.key("Return")
        app.wait("1 match in 1 file · empty matches are not listed")
    print("replace_after_change: only what still matches is replaced")


def right_file(v, home):
    """What is opened, typed and replaced goes to the file that was chosen, also if a tab has its old name or its number on the disk."""
    from python import dirty

    configure(home)
    base = home / "right"
    work = base / "work"

    def files():
        return {str(p.relative_to(base)): p.read_text() for p in sorted(base.rglob("*.txt"))}

    def fresh():
        shutil.rmtree(base, ignore_errors=True)
        work.mkdir(parents=True)
        (work / "other.txt").write_text("nothing\n")

    def choose(app, name):
        v.key(CTRL, "p")
        sleep(0.4)
        type_text(v, name)
        sleep(0.5)
        v.key("Return")
        wait_window(v, f"{name}.txt (work) - STC")
        sleep(0.4)

    def replace_all(app):
        v.key(CTRL, SHIFT, "f")
        sleep(0.4)
        for text in ("foo", "bar"):
            put(v, text)
            v.key(CTRL, "a")
            v.key(CTRL, "v")
            sleep(0.15)
            if text == "foo":
                v.key("Tab")
                v.key("Tab")
        v.key("Return")
        app.wait("dialog Replace 1 match in 1 file?")
        sleep(0.3)
        v.key(ALT, "r")
        app.wait("replaced 1 skipped=0")
        command(v, "save all")

    moved = "message archive.txt was moved, and its tab is active.txt now."
    question = "dialog Was “archive.txt” moved to “active.txt”?"
    # Moved into the folder or within it, by another program, while it is open.
    for way, old in (("open", base / "archive.txt"), ("changed", work / "archive.txt"), ("replace", base / "archive.txt")):
        fresh()
        new = work / "active.txt"
        old.write_text("foo\n")
        with start(v, home, [work, old, work / "other.txt"], "other.txt", fresh=True) as app:
            app.wait("menus filled")
            if way == "changed":
                v.key(ALT, "1")
                wait_window(v, "archive.txt")
                v.key("m")
                app.wait("edit us=")
                v.key(ALT, "2")
                wait_window(v, "other.txt")
            old.rename(new)
            app.wait("message archive.txt was deleted or moved on disk", 10)
            app.wait("index files=2 ", 10)
            if way == "replace":
                sleep(1.5)
                replace_all(app)
                app.wait(moved)
                wait_for(lambda: files() == {"work/active.txt": "bar\n", "work/other.txt": "nothing\n"}, lambda: str(files()))
            else:
                sleep(1.5)
                if way == "changed":  # STC asks before the changes go along.
                    v.key(CTRL, "p")
                    sleep(0.4)
                    type_text(v, "active")
                    sleep(0.5)
                    v.key("Return")
                    app.wait(question)
                    sleep(0.3)
                    v.key(ALT, "m")
                    wait_window(v, "active.txt (work) - STC")
                    sleep(0.4)
                    v.key(CTRL, "n")
                    app.wait("tabs=3\n")  # With this one, as the preview is gone.
                    v.key(CTRL, "w")
                    wait_window(v, "active.txt (work) - STC")
                else:
                    choose(app, "active")
                    assert question not in app.text()
                app.wait(moved)
                assert dirty(v, "active.txt") == (way == "changed")
                v.key("x")
                app.save()
                want = "mxfoo\n" if way == "changed" else "xfoo\n"
                assert files() == {"work/active.txt": want, "work/other.txt": "nothing\n"}, files()
            app.process.kill()

    # Of two hard links the one in the project is changed.
    fresh()
    (base / "archive.txt").write_text("foo\n")
    os.link(base / "archive.txt", work / "active.txt")
    with start(v, home, [work, base / "archive.txt", work / "other.txt"], "other.txt", fresh=True) as app:
        app.wait("index files=2 ")
        sleep(0.5)
        replace_all(app)
        app.wait("dialog “active.txt” has other hard links")
        sleep(0.3)
        v.key(ALT, "a")
        wait_for(lambda: files() == {"archive.txt": "foo\n", "work/active.txt": "bar\n", "work/other.txt": "nothing\n"}, lambda: str(files()))
        app.process.kill()

    # A new file gets the number that a deleted one had, as after a switch of branches.
    for changed in (False, True):
        fresh()
        old, new = work / "old.txt", work / "new.txt"
        old.write_text("OLD\n")
        with start(v, home, [work, old, work / "other.txt"], "other.txt", fresh=True) as app:
            app.wait("menus filled")
            if changed:
                v.key(ALT, "1")
                wait_window(v, "old.txt")
                v.key("x")
                app.wait("edit us=")
                v.key(ALT, "2")
                wait_window(v, "other.txt")
            old.rename(new)  # Written anew it is as if the disk had used the number again.
            sleep(0.02)
            new.write_text("NEW\n")
            app.wait("message old.txt was deleted or moved on disk", 10)
            sleep(2)
            choose(app, "new")
            assert app.clipboard() == b"NEW\n"
            v.key(CTRL, "Home")
            v.key("y")
            app.save()
            assert files() == {"work/new.txt": "yNEW\n", "work/other.txt": "nothing\n"}, files()
            v.key(ALT, "1")
            wait_window(v, "old.txt")
            assert app.clipboard() == (b"xOLD\n" if changed else b"OLD\n")
            app.process.kill()
    print("right_file: after a move, with hard links, and with the number of a deleted file")


def looked_at(v, home):
    """A preview changes no tab, and another file with the number, size and date of a deleted one stays another one."""
    configure(home)
    work = home / "look"
    old, new = work / "archive.txt", work / "active.txt"
    history = home / ".local/state/stc/history"
    question = "dialog Was “archive.txt” moved to “active.txt”?"

    def files():
        return {p.name: p.read_text() for p in sorted(work.glob("*.txt")) if p.name != "other.txt"}

    def another(text):
        """The new file has the number and the date of the old one, as if the disk had used the number again."""
        was = old.stat()
        old.rename(new)
        new.write_text(text)
        os.utime(new, ns=(was.st_mtime_ns, was.st_mtime_ns))
        assert (new.stat().st_ino, new.stat().st_size) == (was.st_ino, was.st_size)

    for case in ("other, escape", "other, enter", "other, replace", "link, escape", "move, escape", "move, enter"):
        what, way = case.split(", ")
        shutil.rmtree(work, ignore_errors=True)
        shutil.rmtree(history, ignore_errors=True)
        work.mkdir()
        (work / "other.txt").write_text("nothing\n")
        old.write_text("OLD\n")
        os.utime(old, (1735689600, 1735689600))
        if what == "link":
            os.link(old, new)
        with start(v, home, [work, old, work / "other.txt"], "other.txt", fresh=True) as app:
            app.wait("menus filled")
            v.key(ALT, "1")
            wait_window(v, "archive.txt")
            v.key("x")
            app.wait("edit us=")
            v.key(ALT, "2")
            wait_window(v, "other.txt")
            text = {"other": "foo\n" if way == "replace" else "NEW\n"}.get(what, "OLD\n")
            if what == "other":
                another(text)
            elif what == "link":
                old.unlink()
            else:
                old.rename(new)
            app.wait("message archive.txt was deleted or moved on disk", 10)
            sleep(1.5)
            if way == "replace":
                v.key(CTRL, SHIFT, "f")
                sleep(0.4)
                for word in ("foo", "bar"):
                    put(v, word)
                    v.key(CTRL, "a")
                    v.key(CTRL, "v")
                    sleep(0.15)
                    if word == "foo":
                        v.key("Tab")
                        v.key("Tab")
                v.key("Return")
                app.wait("dialog Replace 1 match in 1 file?")
                sleep(0.3)
                v.key(ALT, "r")
                app.wait("replaced 1 skipped=0")
                text = "bar\n"
            else:
                v.key(CTRL, "p")
                sleep(0.4)
                type_text(v, "active")
                wait_window(v, "active.txt (look) - STC")
                sleep(0.4)
                v.key("Return" if way == "enter" else "Escape")
                if what == "move" and way == "enter":  # The default leaves the changes where they are.
                    app.wait(question)
                    sleep(0.3)
                    v.key("Return")
                    app.wait("answer 0")
                sleep(0.5)
                wait_window(v, "active.txt" if way == "enter" else "other.txt")
            command(v, "save all")
            wait_for(lambda: files() == {"active.txt": text, "archive.txt": "xOLD\n"}, lambda: f"{case}: {files()}")
            assert "was moved, and its tab" not in app.text() and (question in app.text()) == (case == "move, enter"), case
            app.process.kill()
    print("looked_at: previews, another file with everything of a deleted one, a second link, and a move")


def replace_in_many(v, home):
    """Keys go on while a replacement opens hundreds of files."""
    configure(home)
    work = home / "many"
    work.mkdir()
    for i in range(800):
        (work / f"f{i:03}.txt").write_text(f"foo {i}\n")
    (home / "small.txt").write_text("nothing\n")
    slow = 8 if "asan" in str(APP) else 1
    with start(v, home, [work, home / "small.txt"], "small.txt", fresh=True) as app:
        app.wait("index files=800 ")
        v.key(CTRL, SHIFT, "f")
        sleep(0.4)
        for word in ("foo", "bar"):
            put(v, word)
            v.key(CTRL, "a")
            v.key(CTRL, "v")
            sleep(0.15)
            if word == "foo":
                v.key("Tab")
                v.key("Tab")
        v.key("Return")
        app.wait("dialog Replace 800 matches in 800 files?", 20)
        sleep(0.3)
        v.key(ALT, "r")
        sleep(0.5)  # GTK shows the button pressed for 0.25 s.
        begin = clock()
        v.key(CTRL, "n")
        wait_for(lambda: "new file" in app.text(), "no new tab", 30)
        took = 1000 * (clock() - begin)
        assert "replaced " not in app.text() and took < 250 * slow, took
        command(v, "close folder")  # The files that are left open all the same.
        app.wait("replaced 800 skipped=0", 60)
        command(v, "save all")
        wait_for(lambda: all((work / f"f{i:03}.txt").read_text() == f"bar {i}\n" for i in range(800)), "not all saved", 120)
        app.process.kill()
    print(f"replace_in_many: a new tab {took:.0f} ms after the key")


def save_while_replacing(v, home):
    """Save All during a replacement also saves the files that are changed after it."""
    configure(home, "", "save_all=ctrl+alt+s\n")
    work = home / "batch"
    work.mkdir()
    for i in range(800):
        (work / f"f{i:03}.txt").write_text(f"foo {i}\n")
    (home / "small.txt").write_text("nothing\n")
    with start(v, home, [work, home / "small.txt"], "small.txt", fresh=True) as app:
        app.wait("index files=800 ")
        v.key(CTRL, SHIFT, "f")
        sleep(0.4)
        for word in ("foo", "bar"):
            put(v, word)
            v.key(CTRL, "a")
            v.key(CTRL, "v")
            sleep(0.15)
            if word == "foo":
                v.key("Tab")
                v.key("Tab")
        v.key("Return")
        app.wait("dialog Replace 800 matches in 800 files?", 20)
        sleep(0.3)
        v.key(ALT, "r")
        sleep(0.5)
        v.key(CTRL, ALT, "s")
        app.wait("message The files that are still being replaced are saved once that is done.", 20)
        assert "replaced 800" not in app.text()
        app.wait("replaced 800 skipped=0", 60)
        wait_for(lambda: all((work / f"f{i:03}.txt").read_text() == f"bar {i}\n" for i in range(800)), "not all saved", 120)
        app.process.kill()
    print("save_while_replacing: all 800 files")


def hidden_tabs(v, home):
    """Find in Files knows unsaved text that came back and was not shown yet, and Replace changes those tabs too."""
    configure(home)
    work = home / "hidden"
    work.mkdir()
    names = [f"{c}.txt" for c in "abc"]
    for name in names:
        (work / name).write_text(f"foo {name}\n")
    with start(v, home, [work, *(work / n for n in names)], "c.txt", fresh=True) as app:
        app.wait("menus filled")
        v.key(ALT, "1")
        wait_window(v, "a.txt")
        type_text(v, "needle ")
        v.key(ALT, "3")
        wait_window(v, "c.txt")
        v.key(CTRL, "q")
        assert app.process.wait(timeout=10) == 0
    with start(v, home, [], "c.txt") as app:
        app.wait("index files=3 ")
        for find, put_in, matches in (("needle", "thread", 1), ("foo", "bar", 3)):
            v.key(CTRL, SHIFT, "f")
            sleep(0.4)
            for word in (find, put_in):
                put(v, word)
                v.key(CTRL, "a")
                v.key(CTRL, "v")
                sleep(0.15)
                if word == find:
                    v.key("Tab")
                    v.key("Tab")
            v.key("Return")
            plural = "matches in 3 files" if matches > 1 else "match in 1 file"
            app.wait(f"dialog Replace {matches} {plural}?", 10)
            sleep(0.3)
            v.key(ALT, "r")
            app.wait(f"replaced {matches} skipped=0", 10)
        command(v, "save all")
        want = {"a.txt": "thread bar a.txt\n", "b.txt": "bar b.txt\n", "c.txt": "bar c.txt\n"}
        wait_for(lambda: {n: (work / n).read_text() for n in names} == want, lambda: {n: (work / n).read_text() for n in names}, 10)
        app.process.kill()
    print("hidden_tabs: found in the unsaved text, and replaced in all three")


def exact_places(v, home):
    """Replace changes only the folder or file that Where names by its place, and not others of the same name."""
    configure(home)
    proj = home / "places"
    names = ("src/a.py", "examples/src/b.py", "README.md", "examples/README.md")
    for name in names:
        (proj / name).parent.mkdir(parents=True, exist_ok=True)
        (proj / name).write_text("blue\n")
    cases = ((f"{proj}/src", ["src/a.py"]), ("./src/", ["src/a.py"]), (f"{proj}/README.md", ["README.md"]),
             (f"-{proj}/src", ["README.md", "examples/README.md", "examples/src/b.py"]), ("src/", ["src/a.py", "examples/src/b.py"]))

    def texts():
        return {name: (proj / name).read_text() for name in names}

    def fill(app, where):
        v.key(CTRL, SHIFT, "f")
        sleep(0.4)
        app.settle()
        for word in ("blue", where, "green"):
            v.key(CTRL, "a")
            if word:
                put(v, word)
                v.key(CTRL, "v")
            else:
                v.key("BackSpace")
            app.settle()
            if word != "green":
                v.key("Tab")
        v.key("Return")

    for where, changed in cases:
        for name in names:
            (proj / name).write_text("blue\n")
        with start(v, home, [proj, proj / "README.md"], "README.md", fresh=True) as app:
            app.wait("index files=4 ")
            fill(app, where)
            many = f"{len(changed)} matches in {len(changed)} files" if len(changed) > 1 else "1 match in 1 file"
            app.wait(f"dialog Replace {many}?", 10)
            sleep(0.3)
            v.key(ALT, "r")
            app.wait(f"replaced {len(changed)} skipped=0", 10)
            command(v, "save all")
            want = {name: "green\n" if name in changed else "blue\n" for name in names}
            wait_for(lambda: texts() == want, lambda: (where, texts()), 10)
            app.process.kill()
    # The first of two folders is only that one too, however it is chosen.
    one, two = home / "one", home / "two"
    for folder in (one, two):
        folder.mkdir()
    for where, changed in ((f"{one}", [one]), ("./", [one]), (f"{two}", [two]), ("", [one, two])):
        for folder in (one, two):
            (folder / "a.txt").write_text("blue\n")
        with start(v, home, [one, one / "a.txt"], "a.txt", fresh=True) as app:
            app.wait("index files=1 ")
            command(v, "add folder to project")
            app.wait("dialog folder Add Folder to Project")
            wait_window(v, "Add Folder to Project")
            sleep(0.5)
            v.key(CTRL, "l")  # The box for a path.
            sleep(0.5)
            v.key(CTRL, "a")
            type_text(v, str(two))
            sleep(0.5)
            v.key("Delete")  # What the box completed.
            v.key("Return")
            app.wait(f"index folder={two} files=1")
            fill(app, where)
            app.wait(f"dialog Replace {'1 match in 1 file' if len(changed) == 1 else '2 matches in 2 files'}?", 10)
            sleep(0.3)
            v.key(ALT, "r")
            app.wait(f"replaced {len(changed)} skipped=0", 10)
            command(v, "save all")
            wait_for(lambda: [f for f in (one, two) if (f / "a.txt").read_text() == "green\n"] == changed, where, 10)  # noqa: B023
            app.process.kill()
    # A place that is not there any more is not looked for elsewhere.
    for name in names:
        (proj / name).write_text("blue\n")
    shutil.move(proj / "src", proj / "lib")
    (proj / "README.md").rename(proj / "OTHER.md")
    with start(v, home, [proj, proj / "OTHER.md"], "OTHER.md", fresh=True) as app:
        app.wait("index files=4 ")
        for where in ("./src/", "./README.md"):
            fill(app, where)
            app.wait(f"message Find in Files: there is no {where}.")
            sleep(0.3)
            assert "search done" not in app.text() and "dialog Replace" not in app.text()
            v.key("Escape")
        app.process.kill()
    print("exact_places: folders and files by their paths, one left out, a name anywhere, one of two folders, and what is gone")


def replace_as_typed(v, home):
    """A backslash in the replacement is only a letter, unless regular expressions are on."""
    configure(home)
    proj = home / "tex"
    shutil.rmtree(proj, ignore_errors=True)
    proj.mkdir()

    def field(text):
        put(v, text)
        v.key(CTRL, "a")
        v.key(CTRL, "v")
        sleep(0.1)

    def fill(find, replacement):
        v.key(CTRL, SHIFT, "f")
        sleep(0.2)
        field(find)
        v.key("Tab")
        v.key("Tab")
        field(replacement)
        v.key("Return")

    words = ("\\section", "\\textbf", "\\usepackage", "C:\\new")
    texts = {name: "".join(f"x foo{i} y\n" for i in range(len(words))) for name in ("a.tex", "b.tex")}
    for name, text in texts.items():
        (proj / name).write_text(text)
    (proj / "c.py").write_text("unrelated\n")
    (proj / "hard.txt").write_text("ab=1\n" + "a" * 40 + "\ncd=2\n")
    with start(v, home, [proj, proj / "c.py"], "c.py (tex)", fresh=True) as app:
        app.wait("index files=4 ")
        for i, word in enumerate(words):
            fill(f"FOO{i}", word)
            app.wait("dialog Replace 2 matches in 2 files?", count=i + 1)
            sleep(0.2)
            v.key(ALT, "r")
            app.wait("replaced 2 skipped=0", count=i + 1)
        command(v, "save all")
        want = "".join(f"x {word} y\n" for word in words)
        for name in texts:
            wait_for(lambda: (proj / name).read_text() == want, f"{name}: {(proj / name).read_text()!r}", 6)
        # As a regular expression that is an error, said before anything changes.
        v.key(CTRL, SHIFT, "f")
        sleep(0.2)
        v.click(35, 487)  # The first of the options.
        sleep(0.1)
        fill("x (.)", "\\section")
        app.wait("message Find in Files: Replacement: ")
        # A search that gave up somewhere is no ground for replacing.
        fill(r"(\w+)+=", "z")
        app.wait("1 not searched to the end (hard.txt: ")
        app.wait("message Nothing was replaced, because 1 file could not be searched to the end")
        assert app.text().count("dialog Replace") == len(words)
    print("replace_as_typed: LaTeX commands are written as typed, and errors stop a replacement")


def search_folders(v, home):
    """Where takes folders outside the project, several at once, with globs; context lines surround matches."""
    configure(home)
    proj, one, two = home / "proj", home / "one", home / "two words"
    for d in (proj / "src", one / "deep", two):
        d.mkdir(parents=True, exist_ok=True)
    (proj / "src/p.py").write_text("needle = 0\n")
    (one / "deep/a.py").write_text("".join(f"line {i}\n" for i in range(10)) + "needle = 1\nafter\n")
    (one / "a.txt").write_text("needle in text\n")
    (one / "a.log").write_text("needle in a log\n")
    (one / ".gitignore").write_text("*.log\n")
    (two / "b.py").write_text("needle = 2\n")

    def search(where, count, context=False):
        done = app.text().count("search done")
        v.key(CTRL, SHIFT, "f")
        sleep(0.2)
        v.key(CTRL, "a")
        type_text(v, "needle")
        v.key("Tab")
        v.key(CTRL, "a")
        type_text(v, where) if where else v.key("BackSpace")
        v.key("Return")
        wait_for(lambda: app.text().count("search done") > done, lambda: f"no search in {where}:\n{app.text()[-1500:]}", 10)
        got = re.findall(r"search done files=(\d+) matches=(\d+)", app.text())[-1]
        assert got == (str(count), str(count)), (where, got)

    with start(v, home, [proj, proj / "src/p.py"], "p.py", fresh=True) as app:
        app.wait("index files=")
        search("", 1)
        search("~/one", 2)  # Its own .gitignore hides the log.
        search("~/one/, *.py", 1)
        search(f"{one}, ~/two words/, *.py", 2)
        search(f"~/two words, <open folders>", 2)
        search("src/", 1)
        search(f"{proj}/src", 1)
        search("<current file>", 1)
        done = app.text().count("search done")
        v.key(CTRL, SHIFT, "f")
        sleep(0.2)
        v.key("Tab")
        v.key(CTRL, "a")
        type_text(v, "~/none")
        v.key("Return")
        app.wait("message Find in Files: there is no ~/none.")
        assert app.text().count("search done") == done
        # The results of an outside folder open from the results tab, and F6 skips context lines.
        v.key("Escape")
        search("~/one/deep", 1)
        v.key("F6")
        wait_window(v, "a.py")
        app.wait("load a.py")
        v.key(CTRL, SHIFT, "f")
        sleep(0.3)
        # The button with three lines adds the lines around each match; they are not matches.
        v.click(141, 487)
        search("~/one/deep, <project>", 2)
        v.click(370, 45)
        sleep(0.2)
        text = app.clipboard().decode()
        assert "10   line 9\n" in text and "12   after\n" in text and "line 7" not in text, text
        assert "11:  needle = 1\n" in text and "1:  needle = 0\n" in text, text
        v.key(CTRL, "q")
        assert app.process.wait(timeout=10) == 0
    print("search_folders: outside, several, mixed with globs, missing", flush=True)


def quit_while_streaming(v, home):
    """Quitting while Find in Files results are still being written exits cleanly."""
    configure(home)
    shutil.copy(FIXTURE.parent / "source/small.py", home / "small.py")
    for attempt in range(3):
        with start(v, home, [FIXTURE, home / "small.py"], "small.py (project)", fresh=True) as app:
            app.wait("index files=50001 ", 20)
            v.key(CTRL, SHIFT, "f")
            sleep(0.2)
            type_text(v, "VALUE")
            v.key("Return")
            app.wait("search started files=50001")
            sleep(0.05 * attempt)
            v.key(CTRL, "q")
            code = app.process.wait(timeout=10)
            assert code == 0, f"exit {code}:\n" + app.text()[-1500:]
    crashes = home / ".local/state/stc/crashes"
    assert not crashes.exists() or not any(crashes.iterdir()), list(crashes.iterdir())


def run():
    with desktop() as (v, home):
        v.env.update(STC_TRACE="1")
        tests = (ignore_rules_and_tree, replace_with_recheck, replace_preview, replace_after_change, right_file, looked_at, replace_in_many, save_while_replacing, hidden_tabs, exact_places, replace_as_typed, navigate_while_indexing, find_and_cancel, search_folders,
                 quit_while_streaming)
        for test in tests:
            if not sys.argv[1:] or test.__name__ in sys.argv[1:]:
                test(v, home)
    print("Project tests passed")


if __name__ == "__main__":
    run()
