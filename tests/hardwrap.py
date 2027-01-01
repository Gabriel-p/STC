"""Hard Wrap: lines broken at the ruler, those selected at once and others while typing.

Run with `python3 tests/hardwrap.py [test ...]`. What is broken where is in the
unit tests; these drive the window.
"""

import sys

from editor import CTRL, clock, desktop, put, selected, sleep, wait_for
from project import command
from workflow import ALT, SHIFT, configure, start, type_text
from window import bar_item, geometry

WORDS = "aaaa bbbb cccc dddd eeee ffff gggg hhhh"
WRAPPED = "aaaa bbbb cccc dddd\neeee ffff gggg hhhh"


def toggle(v, app, said):
    count = app.text().count(f"message {said}")
    command(v, "toggle hard wrap")
    app.wait(f"message {said}", count=count + 1)


def quotes(v):
    for _ in range(3):
        v.key("apostrophe")


def quit_stc(v, app):
    v.key(CTRL, "q")
    app.process.wait(timeout=10)


def typing(v, home):
    """While typing at the end and inside a line, with undo, several carets and after a restart."""
    configure(home, "ruler=20\n")
    f = home / "a.txt"
    f.write_text("")

    def becomes(want):
        app.save()
        assert f.read_text() == want, (f.read_text(), want)

    def again(text):
        v.key(CTRL, "a")
        v.key("Delete")
        type_text(v, text)

    with start(v, home, [f], "a.txt", fresh=True) as app:
        type_text(v, WORDS)
        becomes(WORDS)
        toggle(v, app, "Hard wrap on at column 20\n")
        becomes(WORDS)  # Nothing was selected.
        again(WORDS + " ")
        becomes(WRAPPED + " ")
        # An item's lines are below its text.
        again("- " + WORDS)
        becomes("- aaaa bbbb cccc\n  dddd eeee ffff\n  gggg hhhh")
        # Inside a line: the rest goes to the next one, the line after stays, and typing goes on where it was.
        again("aaaa dddd eeee ffff\ngggg")
        v.key("Up")
        v.key("Home")
        for _ in range(4):
            v.key("Right")
        type_text(v, " bbbb cc")
        becomes("aaaa bbbb cc dddd\neeee ffff\ngggg")
        type_text(v, "cccc ii")
        becomes("aaaa bbbb cccccc ii\ndddd eeee ffff\ngggg")
        # A sentence inside one that was broken before leaves one short line, not one for each word it pushes.
        again("aaaa ffff gggg hhhh\niiii")
        v.key("Up")
        v.key("Home")
        for _ in range(4):
            v.key("Right")
        type_text(v, " bbbb cccc dddd eeee")
        becomes("aaaa bbbb cccc dddd\neeee ffff gggg hhhh\niiii")
        # A line that was too long before: a space is enough, which stays before the caret, and so is a bracket.
        for keys, want in ((["BackSpace", "space"], "aaaa bbbb cccc dddd\neeee ffff gggg hhhh"),
                           (["Left"] * 20 + ["space"], "aaaa bbbb cccc dddd \neeee ffff gggg hhhh"),
                           (["Left"] * 20 + ["space", "i"], "aaaa bbbb cccc dddd\ni eeee ffff gggg\nhhhh"),
                           (["Home", "bracketleft"], "[aaaa bbbb cccc dddd\neeee ffff gggg hhhh")):
            toggle(v, app, "Hard wrap off\n")
            again(WORDS + (" " if keys[0] == "BackSpace" else ""))
            toggle(v, app, "Hard wrap on at column 20\n")
            for key in keys:
                v.key(key)
            app.save()
            assert f.read_text().rstrip(" ") == want, (keys, f.read_text(), want)
        # The break is undone before the letter that brought it.
        again("aaaa bbbb cccc dddd e")
        becomes("aaaa bbbb cccc dddd\ne")
        v.key(CTRL, "z")
        becomes("aaaa bbbb cccc dddd e")
        type_text(v, "e")
        becomes("aaaa bbbb cccc dddd\nee")
        # Two carets.
        again("aaaa bbbb cccc dddd\naaaa bbbb cccc dddd")
        command(v, "add caret above")
        type_text(v, " ee")
        becomes("aaaa bbbb cccc dddd\nee\naaaa bbbb cccc dddd\nee")
        again("")
        quit_stc(v, app)
    # Another file does not have it, this one still does.
    (home / "b.txt").write_text("")
    with start(v, home, [home / "b.txt"], "b.txt", name="next") as app:
        type_text(v, WORDS)
        app.save()
        assert (home / "b.txt").read_text() == WORDS
        v.key(ALT, "1")
        sleep(0.3)
        type_text(v, WORDS)
        becomes(WRAPPED)
        toggle(v, app, "Hard wrap off\n")
        again(WORDS)
        becomes(WORDS)
    print("typing: at the end, inside, items, undo, carets and after a restart")


def selection(v, home):
    """What is selected when it is turned on, as one undo step."""
    configure(home, "ruler=20\n")
    f = home / "a.md"
    text = f"# Title of {WORDS}\n\n{WORDS}\nshort\n\n```\n{WORDS}\n```\n\n{WORDS}\n"
    f.write_text(text)
    with start(v, home, [f], "a.md", fresh=True) as app:
        v.key(CTRL, "a")
        toggle(v, app, "Hard wrap on at column 20 · 2 lines more\n")
        app.save()
        assert f.read_text() == text.replace(f"\n\n{WORDS}", f"\n\n{WRAPPED}"), f.read_text()
        v.key(CTRL, "z")
        app.save()
        assert f.read_text() == text
        toggle(v, app, "Hard wrap off\n")
        # Only the first paragraph, up to the start of the line below it.
        v.key(CTRL, "Home")
        v.key("Down")
        v.key("Down")
        v.key(SHIFT, "Down")
        toggle(v, app, "Hard wrap on at column 20 · 1 line more\n")
        app.save()
        assert f.read_text() == text.replace(WORDS, WRAPPED).replace(f"Title of {WRAPPED}", f"Title of {WORDS}").replace(
            f"```\n{WRAPPED}", f"```\n{WORDS}").replace(f"\n\n{WRAPPED}\n", f"\n\n{WORDS}\n").replace(
            f"\n\n{WORDS}\nshort", f"\n\n{WRAPPED}\nshort"), f.read_text()
    print("selection: the whole text, one paragraph, and undone at once")


def applied(v, home):
    """To the selected lines only, from the key and from the menu of a right click, without turning it on."""
    configure(home, "ruler=20\n")
    f, code = home / "a.txt", home / "b.py"
    text = f"{WORDS}\n{WORDS}\n{WORDS}\n"
    f.write_text(text)
    code.write_text("aaaa = bbbb + cccc + dddd + eeee\n")

    def becomes(want):
        app.save()
        assert f.read_text() == want, f.read_text()

    with start(v, home, [code, f], "a.txt", fresh=True) as app:
        v.key(ALT, "q")
        app.wait("message Select the text whose long lines")
        v.key(SHIFT, "Down")
        v.key(ALT, "q")
        app.wait("message Hard wrap applied at column 20 · 1 line more\n")
        becomes(text.replace(WORDS, WRAPPED, 1))
        v.key(CTRL, "z")
        becomes(text)
        # It is not on, so what is typed stays in its line.
        v.key(CTRL, "End")
        type_text(v, WORDS)
        becomes(text + WORDS)
        assert "hard wrap shown" not in app.text()
        # Below the text: the selection stays. Select All is above the item, and nothing else between.
        v.key(CTRL, "a")
        v.click(500, 330, 3)
        app.wait("editor menu")
        sleep(0.3)
        for _ in range(7):
            v.key("Down")
        v.key("Return")
        app.wait("message Hard wrap applied at column 20 · 4 lines more\n")
        becomes(text.replace(WORDS, WRAPPED) + WRAPPED)
        v.key(CTRL, "a")
        v.key(ALT, "q")
        app.wait("message No selected line goes past column 20\n")
        v.key(ALT, "1")
        sleep(0.2)
        v.key(CTRL, "a")
        v.key(ALT, "q")
        app.wait("message No line broken at column 20: in Python only comments")
    print("applied: to the selected lines, once")


def shown(v, home):
    """The bar at the bottom says so while it is on for the tab in front, and a click there turns it off."""
    configure(home, "ruler=20\n")
    for name in ("a.txt", "b.txt"):
        (home / name).write_text("x\n")
    with start(v, home, [home / "a.txt", home / "b.txt"], "b.txt", fresh=True) as app:
        toggle(v, app, "Hard wrap on at column 20\n")
        app.wait("hard wrap shown Hard Wrap: 20\n")
        v.key(ALT, "1")
        app.wait("hard wrap shown none\n")
        v.key(ALT, "2")
        app.wait("hard wrap shown Hard Wrap: 20\n", count=2)
        sleep(0.3)
        _, height = geometry(v, "b.txt")
        v.click(bar_item(app, "wrap"), height - 13)
        app.wait("message Hard wrap off\n")
        app.wait("hard wrap shown none\n", count=2)
    print("shown: in the bar at the bottom")


def pasted(v, home):
    """What is pasted while it is on, into a tab without a file and at two carets, undone at once."""
    configure(home, "ruler=20\n")

    def text():
        put(v, b"")  # Copying no text would leave what is there.
        v.key(CTRL, "a")
        v.key(CTRL, "Insert")
        sleep(0.1)
        return selected(v, "clipboard").decode()

    with start(v, home, [], "untitled", fresh=True) as app:
        toggle(v, app, "Hard wrap on at column 20\n")
        put(v, f"{WORDS}\n\n{WORDS}".encode())
        v.key(CTRL, "v")
        app.wait("hard wrap pasted more=2")
        v.key(CTRL, "z")
        wait_for(lambda: text() == "", text)
        v.key(CTRL, "y")
        v.key(CTRL, "End")
        type_text(v, " iiii")
        wait_for(lambda: text() == f"{WRAPPED}\n\n{WRAPPED}\niiii", text)
        v.key("Delete")
        type_text(v, "1\n2")
        v.key(CTRL, "Home")
        v.key(CTRL, ALT, "Down")
        put(v, f"{WORDS} ".encode())
        v.key(CTRL, "v")
        app.wait("hard wrap pasted", count=2)
        wait_for(lambda: text() == f"{WRAPPED}\n1\n{WRAPPED}\n2", text)
        toggle(v, app, "Hard wrap off\n")
        put(v, WORDS.encode())
        v.key(CTRL, "v")
        sleep(0.2)
        wait_for(lambda: text() == WORDS, text)
    print("pasted: broken at the ruler in a tab without a file, at two carets, and undone at once")


def pasted_code(v, home):
    """Lines of a text in quotes, or of several lines, that begin like a comment stay as they are. Comments are broken."""
    configure(home, "ruler=20\n\n[Python]\nformat_on_save=false\n")
    long, short = "alpha bravo charlie delta echo", "alpha bravo charlie delta"
    for name, sign, text in (("a.py", "#", f'text = f"{{d["# {long} golf"]}}"\n'), ("a.js", "//", f"const a = `\n// {long}\n`;\n"),
                             ("a.yaml", "#", f"value: |\n  # {long}\nb: 1\n")):
        path = home / name
        path.write_text("")
        with start(v, home, [path], name, fresh=True, name=name.replace(".", "")) as app:
            toggle(v, app, "Hard wrap on at column 20\n")
            put(v, f"{text}{sign} {short}\n".encode())
            v.key(CTRL, "v")
            app.wait("hard wrap pasted more=1")
            app.save()
            want = f"{text}{sign} alpha bravo\n{sign} charlie delta\n"
            assert path.read_text() == want, path.read_text()
            app.process.kill()
    print("pasted_code: only comments are broken, in Python, JavaScript and YAML")


def python(v, home):
    """Comments and docstrings, with the completions of code left alone."""
    (home / ".config/stc").mkdir(parents=True, exist_ok=True)
    (home / ".config/stc/settings-user.ini").write_text("[Python]\nruler=20\ntype_checker=none\nruff=false\nauto_match_enabled=false\n")
    f = home / "a.py"
    f.write_text("")
    with start(v, home, [f], "a.py", fresh=True) as app:
        toggle(v, app, "Hard wrap on at column 20\n")
        type_text(v, "value = aaaa + bbbb + cccc + dddd\n    # aaaa bbbb cccc dddd eeee\n")
        quotes(v)
        type_text(v, "aaaa bbbb cccc dddd")
        quotes(v)
        app.save()
        assert f.read_text() == ("value = aaaa + bbbb + cccc + dddd\n    # aaaa bbbb cccc\n    # dddd eeee\n"
                                 "    '''aaaa bbbb\n    cccc dddd'''"), f.read_text()
        # Below the first line of a docstring, where only its colour tells what it is.
        v.key("Return")
        for _ in range(3):
            v.key("apostrophe")
        type_text(v, "aa\nbbbb cccc dddd eeee ffff")
        app.save()
        assert f.read_text().endswith("\n    '''aa\n    bbbb cccc dddd\n    eeee ffff"), f.read_text()
    print("python: comments and docstrings, not code")


def refused(v, home):
    """Without a ruler and in tables it says why it stays off."""
    configure(home, "ruler=0\n")
    (home / "a.txt").write_text("")
    (home / "b.csv").write_text("a,b\n1,2\n")
    with start(v, home, [home / "a.txt", home / "b.csv"], "b.csv", fresh=True) as app:
        toggle(v, app, "The lines of a table cannot be broken.")
        v.key(ALT, "1")
        sleep(0.2)
        toggle(v, app, "Hard wrap breaks lines at the ruler, which is off")
        type_text(v, WORDS * 3)
        app.save()
        assert (home / "a.txt").read_text() == WORDS * 3
    print("refused: without a ruler and in a table")


def large(v, home):
    """A long LaTeX document, with one line per paragraph, at once."""
    configure(home, "spell_check=false\n")
    f = home / "a.tex"
    f.write_text((" ".join(["word"] * 100) + "\n\n") * 2500)  # 1.2 MB, 12,500 breaks.
    with start(v, home, [f], "a.tex", fresh=True) as app:
        v.key(CTRL, "a")
        begin = clock()
        command(v, "toggle hard wrap")
        app.wait("lines more", timeout=20)
        took = clock() - begin
        app.save()
        lines = f.read_text().split("\n")
        assert max(map(len, lines)) <= 88 and len(lines) > 15000, (len(lines), took)
        assert took < 5, took
    print(f"large: {len(lines)} lines in {took:.2f} s with the palette")


TESTS = [typing, selection, applied, shown, pasted, pasted_code, python, refused, large]


def run():
    wanted = set(sys.argv[1:])
    for test in TESTS:
        if wanted and test.__name__ not in wanted:
            continue
        with desktop() as (v, home):
            v.env.update(STC_TRACE="1")
            print(test.__name__, flush=True)
            test(v, home)
    print("Hard wrap tests passed")


if __name__ == "__main__":
    run()
