"""Folding, Expand Selection, Paste and Indent, Paste from History and Go to Symbol in Project.

Run with `python3 tests/blocks.py [test ...]`. What is a block, a level or a
symbol is in the unit tests; these drive the window.
"""

import re
import sys

from editor import APP, CTRL, clock, desktop, put, selected, sleep, wait_for
from project import command
from window import geometry
from workflow import ALT, SHIFT, configure, start, type_text

PY = '''class Star:
    def mass(self):
        x = 1
        return x

    def age(self):
        return 2


def outside():
    return "a (b) c"
'''


def goto(v, line):
    v.key(CTRL, "g")
    type_text(v, str(line))
    v.key("Return")
    sleep(0.15)


def folds(app):
    return re.findall(r"^folds (.*)$", app.text(), re.M)[-1]


def copied(v):
    put(v, "nothing")
    v.key(CTRL, "c")
    for _ in range(40):  # On a busy computer the copy takes its time.
        sleep(0.05)
        text = selected(v, "clipboard").decode()
        if text != "nothing":
            break
    return text


def folding(v, home):
    """From the keys, the arrows and the sign; what is folded opens for the caret and is remembered."""
    configure(home)
    f = home / "star.py"
    f.write_text(PY)
    with start(v, home, [f], "star.py", fresh=True) as app:
        sleep(0.4)

        def said(want, count=None):
            wait_for(lambda: "\nfolds " in app.text() and folds(app) == want, lambda: f"{want}: {app.text()[-1500:]}")

        goto(v, 3)
        v.key(CTRL, SHIFT, "bracketleft")
        said("2")
        v.key(CTRL, SHIFT, "bracketleft")  # Then what is around it.
        said("1,2")
        v.key(CTRL, SHIFT, "bracketright")
        said("2")
        goto(v, 2)
        v.key(CTRL, SHIFT, "bracketright")
        said("none")
        command(v, "view fold all")
        said("2,6,10")  # The class stays open, as an outline.
        goto(v, 7)  # The caret goes into one.
        said("2,10")
        f_text = f.read_text()
        v.key(CTRL, "a")  # Text that is folded is still text.
        got = copied(v)
        assert got == f_text, got
        said("2,10")
        # Typing before a folded part keeps it folded, and saving saves all.
        goto(v, 1)
        type_text(v, "x\n")
        app.save()
        assert f.read_text() == "x\n" + f_text
        v.key(CTRL, "z")
        v.key(CTRL, "z")
        app.save()
        command(v, "view unfold all")
        said("none")
        # The arrow of line 2, whose place is that of its row.
        width, height = geometry(v, "star.py")
        top, row = 48, 22
        for x in range(290, 330):  # Somewhere between the numbers and the text.
            v.move(x, top + row)
            v.click(x, top + row)
            sleep(0.02)
            if app.text().rstrip().split("\nfolds ")[-1].startswith("2"):
                break
        said("2")
        arrow = x
        v.click(arrow, top + row)
        said("none")
        v.click(arrow, top + row)
        said("2")
        # The sign after the line.
        for x in range(arrow + 200, arrow + 300, 8):
            v.click(x, top + row)
            sleep(0.03)
            if folds(app) == "none":
                break
        said("none")
        command(v, "view fold all")
        said("2,6,10")
        v.key(CTRL, "q")
        app.process.wait(timeout=10)
    with start(v, home, [], "star.py") as app:
        sleep(0.4)
        command(v, "view unfold")  # The caret is on a folded line.
        wait_for(lambda: "\nfolds " in app.text(), lambda: app.text()[-1000:])
        left = folds(app)
        assert left in ("6,10", "2,10", "2,6"), left


def fold_kinds(v, home):
    """LaTeX, Markdown and reStructuredText fold too, plain text does not."""
    configure(home)
    files = {
        "a.tex": "\\documentclass{article}\n\\begin{document}\n\\section{One}\ntext\n\\begin{itemize}\n\\item x\n\\end{itemize}\n\\section{Two}\nmore\n\\end{document}\n",
        "b.md": "# One\n\ntext\n\n## Inner\n\nmore\n\n# Two\n\nend\n",
        "c.rst": "One\n===\n\ntext\n\nTwo\n===\n\nend\n",
        "d.txt": "one\n    two\n    three\n",
    }
    for name, text in files.items():
        (home / name).write_text(text)
    want = {"a.tex": "3,8", "b.md": "1,9", "c.rst": "1,6"}
    for name in files:
        with start(v, home, [home / name], name, fresh=True) as app:
            sleep(0.3)
            command(v, "view fold all")
            if name in want:
                wait_for(lambda: "\nfolds " in app.text(), lambda: f"{name}: {app.text()[-800:]}")
                assert folds(app) == want[name], (name, folds(app))
            else:
                app.wait("message Nothing to fold")


def selections(v, home):
    """Expand Selection goes outwards and Shrink Selection the same way back, with several carets."""
    configure(home)
    f = home / "star.py"
    f.write_text(PY)
    with start(v, home, [f], "star.py", fresh=True) as app:
        sleep(0.3)
        goto(v, 11)
        v.key("End")
        for _ in range(4):
            v.key("Left")  # On the b in brackets.
        steps = []
        for _ in range(4):
            v.key(CTRL, SHIFT, "a")
            steps.append(copied(v))
        assert steps == ["b", "a (b) c", '"a (b) c"', 'return "a (b) c"'], steps
        for want in reversed(steps[:-1]):
            v.key(CTRL, ALT, SHIFT, "a")
            assert copied(v) == want, want
        v.key(CTRL, SHIFT, "a")
        v.key("Left")  # Moving starts anew.
        v.key(CTRL, ALT, SHIFT, "a")
        app.wait("message The selection was not expanded")
        goto(v, 3)
        for _ in range(7):
            v.key(CTRL, SHIFT, "a")
        assert copied(v) == PY.rstrip("\n") or copied(v) == PY


def at_many_places(v, home):
    """Eight thousand selections grow and shrink at once."""
    configure(home)
    f = home / "many.py"
    f.write_text("def f():\n" + "    Xyz = g(a, 1)\n" * 8000)
    with start(v, home, [f], "many.py", fresh=True) as app:
        app.wait("menus filled")
        v.key(CTRL, "f")
        sleep(0.2)
        type_text(v, "X")
        app.wait("find 1 of ")  # On a busy computer not all are counted.
        v.key(ALT, "Return")
        app.wait("| 8000 selections")

        def copies(want):
            put(v, "nothing")
            v.key(CTRL, "c")
            whole = "\n".join([want] * 8000)
            wait_for(lambda: selected(v, "clipboard").decode() == whole, lambda: f"not {want}: {selected(v, 'clipboard')[:80]}", 20)

        steps = ["X", "Xyz", "Xyz = g(a, 1)", "    Xyz = g(a, 1)\n"]
        copies(steps[0])
        slowest = 0
        for want in steps[1:3]:
            begin = clock()
            v.key(CTRL, SHIFT, "a")
            copies(want)
            slowest = max(slowest, clock() - begin)
        for want in reversed(steps[:2]):
            v.key(CTRL, ALT, SHIFT, "a")
            copies(want)
        assert slowest < (8 if "asan" in str(APP) else 0.8), slowest  # It took over 2 s.
        # Two in one statement become one.
        v.key("Escape")
        goto(v, 2)
        v.key("End")
        v.key(ALT, SHIFT, "Down")
        for _ in range(4):
            v.key(CTRL, SHIFT, "a")
        put(v, "nothing")
        wait_for(lambda: selected(v, "clipboard") == b"nothing", "the clipboard was not set")
        v.key(CTRL, "c")
        wait_for(lambda: selected(v, "clipboard").count(b"Xyz") in (2, 8000), lambda: str(selected(v, "clipboard")[:200]), 20)
    print("at_many_places: from a letter to the line, and back")


def pasting(v, home):
    """At the level of the caret, and from what was copied before."""
    configure(home)
    f = home / "a.py"
    f.write_text("def f():\n    if x:\n        y()\n\n\ndef g():\n")
    with start(v, home, [f], "a.py", fresh=True) as app:
        sleep(0.3)

        def becomes(want):
            app.save()
            assert f.read_text() == want, f.read_text()

        put(v, "            for i in z:\n                print(i)\n")
        goto(v, 7)
        v.key(CTRL, SHIFT, "v")
        app.wait("pasted indented")
        head = "def f():\n    if x:\n        y()\n\n\ndef g():\n"
        becomes(head + "    for i in z:\n        print(i)\n")
        v.key(CTRL, "z")  # One step.
        becomes(head)
        # In the line below y(), one level less by hand.
        goto(v, 4)
        type_text(v, "    ")
        v.key(CTRL, SHIFT, "v")
        app.wait("pasted indented", count=2)
        becomes("def f():\n    if x:\n        y()\n    for i in z:\n        print(i)\n\n\ndef g():\n")
        v.key(CTRL, "z")
        # The last copies, the newest first. What other programs copied is not among them.
        for line in (1, 3):
            goto(v, line)
            v.key(SHIFT, "End")
            copied(v)
        goto(v, 9)
        v.key(CTRL, "End")
        before = app.text().count("palette ")
        v.key(CTRL, "k")
        v.key(CTRL, "v")
        sleep(0.3)
        v.key("Down")
        v.key("Return")
        sleep(0.3)
        app.save()
        assert f.read_text().endswith("def f():"), f.read_text()
        v.key(CTRL, "v")  # And it is on the clipboard again.
        sleep(0.3)
        app.save()
        assert f.read_text().endswith("def f():def f():"), f.read_text()


def copied_parts(v, home):
    """From the history each selection gets its part of a copy, as right after the copy."""
    configure(home)
    source, target = home / "a.txt", home / "b.txt"
    lines = [(CTRL, "a"), (CTRL, SHIFT, "l")]
    # Two rows each: from "aa" to "bb", and the same two rows further down.
    pairs = [(CTRL, "Home"), (SHIFT, "Down"), (SHIFT, "End"), (CTRL, "d")]
    ways = (("one\ntwo\n\n", lines, ["one", "two", ""]), ("\none\ntwo", lines, ["", "one", "two"]),
            ("one\n\nthree", lines, ["one", "", "three"]), ("aa\nbb\n-\naa\nbb\n", pairs, ["aa\nbb", "aa\nbb"]))
    for text, keys, parts in ways:
        source.write_text(text)
        rows = [f"{i} X\n" for i in range(len(parts))]
        target.write_text("".join(rows))
        want = "".join(row.replace("X", part) for row, part in zip(rows, parts))
        with start(v, home, [target, source], "a.txt", fresh=True) as app:
            app.wait("menus filled")
            for k in keys:
                v.key(*k)
                sleep(0.05)
            app.wait(f"| {len(parts)} selections")
            v.key(CTRL, "c")
            sleep(0.2)
            v.key("Escape")
            v.key(CTRL, "End")
            v.key(SHIFT, "Up")
            v.key(SHIFT, "Up")
            v.key(CTRL, "c")  # Another copy, of one selection.
            sleep(0.2)
            v.key(CTRL, "Page_Up")
            sleep(0.4)

            def select_all_x():
                v.key(CTRL, "Home")
                for k in (("End",), (SHIFT, "Left"), (ALT, "F3")):
                    v.key(*k)
                sleep(0.3)

            select_all_x()
            v.key(CTRL, "k")
            v.key(CTRL, "v")
            sleep(0.4)
            v.key("Down")
            v.key("Return")
            sleep(0.4)
            app.save()
            assert target.read_text() == want, (text, target.read_text())
            v.key(CTRL, "z")  # One step, and it is on the clipboard now.
            sleep(0.2)
            app.save()
            assert target.read_text() == "".join(rows), target.read_text()
            select_all_x()
            v.key(CTRL, "v")
            sleep(0.4)
            app.save()
            assert target.read_text() == want, (text, target.read_text())
    print("copied_parts: empty ones, and of several lines")


def indented_at_many_places(v, home):
    """Paste and Indent at 20,000 places, with a caret after each of them."""
    configure(home)
    f = home / "many.txt"
    count = 20000
    # In a line with more, on a blank line, and in the indentation of code.
    f.write_text("a X b\n    X\n" * (count // 2))
    with start(v, home, [f], "many.txt", fresh=True) as app:
        app.wait("menus filled")
        v.key(CTRL, "f")
        sleep(0.2)
        type_text(v, "X")
        app.wait("find 1 of ")
        v.key(ALT, "Return")
        app.wait(f"| {count} selections", 20)
        sleep(0.5)
        put(v, "abc")
        sleep(0.2)
        begin = clock()
        v.key(CTRL, SHIFT, "v")
        app.wait("pasted indented", 60)
        taken = clock() - begin
        app.wait(f"| {count} selections", 20)
        edits = app.text().count("edit us=")
        v.key("y")
        wait_for(lambda: app.text().count("edit us=") > edits, "no edit", 40)
        app.save()
        assert f.read_text() == "a abcy b\n    abcy\n" * (count // 2), f.read_text()[:200]
        assert taken < (15 if "asan" in str(APP) else 1.5), taken  # It took 2.7 s.
    # The main caret is still the main one: after Escape only that is left.
    f.write_text("X X X\nend\n")
    with start(v, home, [f], "many.txt", fresh=True) as app:
        app.wait("menus filled")
        v.key(SHIFT, "Right")
        v.key(ALT, "F3")
        sleep(0.2)
        put(v, "abc")
        v.key(CTRL, SHIFT, "v")
        app.wait("pasted indented")
        v.key("Escape")
        v.key("y")
        app.save()
        assert f.read_text() == "abcy abc abc\nend\n", f.read_text()
    print("indented_at_many_places: %.2f s, and each caret is after its text" % taken)


def indented_on_blank_lines(v, home):
    """Paste and Indent on thousands of blank lines, and the level it finds for them."""
    configure(home)
    f = home / "blank.py"
    count = 8000
    for unit in ("", " "):
        f.write_text((unit + "\n") * count)
        with start(v, home, [f], "blank.py", fresh=True) as app:
            app.wait("menus filled")
            if unit:
                v.key(CTRL, "f")
                sleep(0.2)
                v.key("space")
                app.wait("find 1 of ")
                v.key(ALT, "Return")
            else:
                v.key(CTRL, "a")
                v.key(CTRL, SHIFT, "l")
            app.wait(" selections", 20)
            sleep(0.6)
            put(v, "abc")
            sleep(0.2)
            begin = clock()
            v.key(CTRL, SHIFT, "v")
            app.wait("pasted indented", 60)
            taken = clock() - begin
            app.save()
            got = f.read_text()
            assert got.count("abc\n") >= count - 1 and set(got.split("\n")) <= {"abc", ""}, got[:80]
            assert taken < (12 if "asan" in str(APP) else 1), taken  # It took 3 s.
            v.key(CTRL, "z")  # One step.
            sleep(0.2)
            app.save()
            assert f.read_text().count("\n") == count and "abc" not in f.read_text()
    # Two runs of blank lines, with other levels above them.
    f.write_text("def f():\n\n\n\nx = 1\n\n\n")
    with start(v, home, [f], "blank.py", fresh=True) as app:
        app.wait("menus filled")
        goto(v, 2)
        for _ in range(5):
            v.key(ALT, SHIFT, "Down")
            sleep(0.05)
        app.wait("| 6 selections")
        put(v, "y()")
        sleep(0.2)
        v.key(CTRL, SHIFT, "v")
        app.wait("pasted indented")
        app.save()
        assert f.read_text().startswith("def f():\n    y()\n    y()\n    y()\n    y()x = 1\ny()\ny()"), f.read_text()
    print("indented_on_blank_lines: %.2f s" % taken)


def symbols(v, home):
    """Names of every Python, LaTeX and BibTeX file of the project, also unsaved ones."""
    configure(home)
    root = home / "work"
    (root / "pkg").mkdir(parents=True)
    (root / ".git").mkdir()
    (root / "pkg/one.py").write_text("import x\n\n\nclass Cluster:\n    def distance(self):\n        pass\n")
    (root / "two.py").write_text("def isochrone():\n    pass\n")
    (root / "paper.tex").write_text("\\section{Results}\ntext \\label{sec:results}\n")
    (root / "notes.txt").write_text("def nothing():\n")
    with start(v, home, [root, root / "two.py"], "two.py", fresh=True) as app:
        app.wait("index ", timeout=10)
        sleep(0.5)
        v.key(CTRL, SHIFT, "r")
        app.wait("project symbols 5 in 3 files")
        type_text(v, "distance")
        sleep(0.2)
        v.key("Return")
        app.wait("one.py:5")
        sleep(0.3)
        v.key("End")
        type_text(v, "\n\n    def fresh(self):\n    pass")
        v.key(CTRL, SHIFT, "r")
        app.wait("project symbols 6 in 3 files")
        type_text(v, "sec:results")
        sleep(0.2)
        v.key("Return")
        app.wait("paper.tex:2")


def bookmarks(v, home):
    """They stay with their lines: edited, moved, undone, replaced at once, read again and after a restart."""
    configure(home)
    f = home / "a.txt"
    lines = [f"line {i}" for i in range(1, 13)]
    f.write_text("\n".join(lines))

    def said(app, want):
        wait_for(lambda: re.findall(r"^bookmarks (.*)$", app.text(), re.M)[-1:] == [want], lambda: f"{want}: {app.text()[-1500:]}")

    def went(app, want):
        wait_for(lambda: re.findall(r"^bookmark at (.*)$", app.text(), re.M)[-1:] == [want], lambda: f"{want}: {app.text()[-1500:]}")

    with start(v, home, [f], "a.txt", fresh=True) as app:
        sleep(0.4)
        v.key("F2")
        app.wait("message This file has no bookmarks.")
        for line, all_of_them in ((3, "3"), (6, "3,6")):
            goto(v, line)
            v.key(CTRL, "F2")
            said(app, all_of_them)
        for keys, line in ((("F2",), "3"), (("F2",), "6"), ((SHIFT, "F2"), "3"), ((SHIFT, "F2"), "6")):
            v.key(*keys)
            went(app, line)
        goto(v, 3)
        for keys, want in (((CTRL, SHIFT, "k"), "5"), ((CTRL, "z"), "3,6"), ((CTRL, "y"), "5"), ((CTRL, "z"), "3,6")):
            v.key(*keys)
            said(app, want)
        goto(v, 3)  # Undo leaves the caret after the line it brings back.
        for keys, want in (((CTRL, SHIFT, "Down"), "4,6"), ((CTRL, SHIFT, "Down"), "5,6"), ((CTRL, "z"), "4,6"), ((CTRL, "z"), "3,6")):
            v.key(*keys)
            said(app, want)
        # The last line has no line end.
        goto(v, 12)
        v.key(CTRL, "F2")
        said(app, "3,6,12")
        for keys, want in (((CTRL, SHIFT, "Up"), "3,6,11"), ((CTRL, "z"), "3,6,12")):
            v.key(*keys)
            said(app, want)
        goto(v, 11)
        for keys, want in (((CTRL, SHIFT, "Down"), "3,6,11"), ((CTRL, "z"), "3,6,12")):
            v.key(*keys)
            said(app, want)
        # Another version of the whole text: line 3 changed, two lines more above it and line 5 gone.
        put(v, "\n".join(["a", "b", *lines[:2], "three", lines[3], *lines[5:]]))
        v.key(CTRL, "a")
        v.key(CTRL, "v")
        said(app, "5,7,13")
        v.key(CTRL, "z")
        said(app, "3,6,12")
        goto(v, 1)
        type_text(v, "new\n")  # Not saved.
        v.key(CTRL, "q")
        app.process.wait(timeout=10)
    with start(v, home, [], "a.txt") as app:
        said(app, "4,7,13")
        app.save()
        f.write_text("\n".join(["", "", *lines]))  # Two lines more than before the restart, and no "new".
        command(v, "revert to disk")
        said(app, "5,8,14")
        v.key(CTRL, SHIFT, "F2")
        said(app, "none")


def bookmark_carets(v, home):
    """A caret on each bookmarked line, and the column after going to a line."""
    configure(home)
    f = home / "a.py"
    f.write_text("".join(f"    line {i}\n" for i in range(1, 101)))
    with start(v, home, [f], "a.py", fresh=True) as app:
        sleep(0.4)
        v.key(ALT, SHIFT, "F2")
        app.wait("message This file has no bookmarks.")
        for line in (3, 50, 90):
            goto(v, line)
            v.key(CTRL, "F2")
        v.key(ALT, SHIFT, "F2")
        app.wait("carets at 3 bookmarks")
        type_text(v, "x")
        v.key("Escape")
        # Down goes on from the start of that line, and not from the column the caret had before.
        goto(v, 20)
        v.key("Down")
        type_text(v, "y")
        v.key(CTRL, "s")
        want = "".join("y" * (i == 21) + "    " + "x" * (i in (3, 50, 90)) + f"line {i}\n" for i in range(1, 101))
        wait_for(lambda: f.read_text() == want, lambda: f.read_text())


TESTS = [folding, fold_kinds, bookmarks, bookmark_carets, selections, at_many_places, pasting, copied_parts, indented_at_many_places, indented_on_blank_lines, symbols]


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
