#!/usr/bin/env python3
"""CSV and other tables: colours, separators, field names, lining up, checking and SQL, in a private X display."""

import re
import subprocess as sp
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "bench"))
sys.path.insert(0, str(Path(__file__).resolve().parent))
from brackets import KEYS  # noqa: E402
from display import titles  # noqa: E402
from workflow import APP, CTRL, SHIFT, configure, desktop, sleep, start, wait_for  # noqa: E402

STARS = '''id,name,"V, mag",B-V,note
1,Sirius,-1.46,0.00,"bright, near"
2,Canopus,-0.74,0.15,
3,Arcturus,-0.05,1.23,"called ""alpha"""
4,Vega,0.03,0.00,
5,Rigel,0.13,-0.03,far
'''


SIGNS = KEYS | {"_": (SHIFT, "underscore"), "<": ("less",), "*": (SHIFT, "asterisk"), "-": ("minus",), "/": ("slash",)}


def keys(v, text):
    for ch in text:
        v.key(*SIGNS.get(ch, (SHIFT, ch.lower()) if ch.isupper() else (ch,)))
    sleep(0.12)


def show(v, home, path):
    sp.run([APP, path], env=v.env, cwd=home, check=True, timeout=10, stderr=sp.DEVNULL)


def command(v, app, title, done):
    since = app.text().count(done)
    v.key(CTRL, SHIFT, "p")
    app.wait("palette 0")
    sleep(0.15)
    keys(v, title)
    sleep(0.1)
    v.key("Return")
    wait_for(lambda: app.text().count(done) > since, lambda: f"{title}: no {done!r}:\n{app.text()[-1500:]}")


def saved(v, app, path):
    count = app.text().count("saved bytes=")
    v.key(CTRL, "s")
    wait_for(lambda: app.text().count("saved bytes=") > count, "not saved")
    return path.read_text()


def query(v, app, text):
    prompts, done = app.text().count("prompt Query with SQL"), len(re.findall(r"csv query (?:rows|failed)", app.text()))
    v.key(CTRL, SHIFT, "p")
    app.wait("palette 0")
    sleep(0.15)
    keys(v, "query with sql")
    sleep(0.1)
    v.key("Return")
    wait_for(lambda: app.text().count("prompt Query with SQL") > prompts, "no prompt")
    sleep(0.3)
    keys(v, text)
    v.key("Return")
    wait_for(lambda: len(re.findall(r"csv query (?:rows|failed)", app.text())) > done, lambda: app.text()[-1500:])


def text_of_tab(v, app, home, name):
    """Saves the untitled tab shown and returns its text."""
    path = home / name
    dialogs = app.text().count("saved bytes=")
    v.key(CTRL, "s")
    wait_for(lambda: any("Save As" in t for t in titles(v)), "no dialog")
    sleep(1.2)  # A busy computer fills the dialog slowly, and it takes no keys until then.
    v.key(CTRL, "a")
    keys(v, str(path))
    v.key("Return")
    wait_for(lambda: app.text().count("saved bytes=") > dialogs, lambda: "not saved: " + app.text()[-800:])
    return path.read_text()


def columns(v, home):
    """Each column in its colour; the caret and the pointer name the field; lining up and back; checking."""
    configure(home)
    f = home / "stars.csv"
    f.write_text(STARS)
    with start(v, home, [f], "stars.csv", fresh=True) as app:
        app.wait("mode CSV · comma")
        sleep(0.4)
        shot = v.pixels((0, 0, 700, 300))
        seen = {}
        for i in range(0, len(shot), 4):
            c = (shot[i + 2] << 16) | (shot[i + 1] << 8) | shot[i]
            seen[c] = seen.get(c, 0) + 1
        near = lambda c: sum(n for s, n in seen.items() if all(abs((s >> k & 255) - (c >> k & 255)) <= 10 for k in (0, 8, 16)))
        for colour in (0x6699CC, 0xF9AE58, 0x99C794, 0xC695C6, 0x5FB4B4):
            assert near(colour) > 8, (hex(colour), near(colour))
        # The caret's field, by the names in the first line, one of them quoted.
        v.key(CTRL, "Home")
        v.key("Down")
        app.wait("at Field 1: id")
        for _ in range(9):
            v.key("Right")
        app.wait("at Field 3: V, mag")
        v.key("End")
        app.wait("at Field 5: note")
        command(v, app, "csv: align", "message Columns lined up")
        assert saved(v, app, f) == (
            'id,name    ,"V, mag",B-V  ,note\n1 ,Sirius  ,-1.46   ,0.00 ,"bright, near"\n2 ,Canopus ,-0.74   ,0.15 ,\n'
            '3 ,Arcturus,-0.05   ,1.23 ,"called ""alpha"""\n4 ,Vega    ,0.03    ,0.00 ,\n5 ,Rigel   ,0.13    ,-0.03,far\n'), f.read_text()
        command(v, app, "csv: align", "message The columns are lined up already")
        v.key(CTRL, "z")
        assert saved(v, app, f) == STARS
        v.key(CTRL, SHIFT, "z")
        command(v, app, "csv: shrink", "message Spaces around the fields taken out")
        assert saved(v, app, f) == STARS
        command(v, app, "csv: find errors", "message CSV: 6 rows of 5 fields, no errors.")
        v.key(CTRL, "End")
        keys(v, "6,x")
        app.wait("at Field 2: name")
        command(v, app, "csv: find errors", "message CSV: 1 line with errors in 7 rows.")
        app.wait("palette 3 items=1")
        v.key("Return")
        sleep(0.2)
        # The pointer over that line.
        tips = app.text().count("hover tip")
        v.shot(home.parent / "tables.png") if "shot" in sys.argv else None
        for y in range(180, 330, 9):
            v.move(330, y)
            sleep(0.55)
            if "This line has 2 fields, the first has 5." in app.text():
                break
        assert app.text().count("hover tip") > tips and "This line has 2 fields, the first has 5." in app.text(), app.text()[-1500:]
    print("columns: coloured, named, lined up, shrunk and checked")


def separators(v, home):
    """Tables are found by their text; the choice of a separator lasts; a tab stays a tab."""
    configure(home, "trim_trailing_white_space_on_save=true\n")
    (home / "cat.dat").write_text("# made by hand\na;b;c\n" + "1;2,5;3\n" * 8)
    (home / "letter.txt").write_text("Dear all,\nthis, that and\nmore, or less, of it.\n" * 4)
    (home / "gaia.txt").write_text("  source   ra    dec\n  12  10.5   -3.25\n   7   8.125  4\n")
    (home / "t.tsv").write_text("a\tb\tc\n1\t\t\n")
    with start(v, home, [home / "cat.dat"], "cat.dat", fresh=True) as app:
        app.wait("csv recognized semicolon")
        app.wait("mode CSV · semicolon")
        show(v, home, home / "letter.txt")
        app.wait("minimap group=0 letter.txt at")
        assert app.text().count("csv recognized") == 1, app.text()[-1500:]
        show(v, home, home / "t.tsv")
        app.wait("mode CSV · tab")
        v.key(CTRL, "End")
        keys(v, "2")
        v.key("Tab")
        keys(v, "x")
        v.key("Tab")
        assert saved(v, app, home / "t.tsv") == "a\tb\tc\n1\t\t\n2\tx\t"
        show(v, home, home / "gaia.txt")
        app.wait("minimap group=0 gaia.txt at")
        assert app.text().count("csv recognized") == 1, app.text()[-1500:]
        command(v, app, "csv: choose", "palette 3")
        sleep(0.15)
        keys(v, "spaces")
        sleep(0.1)
        v.key("Return")
        app.wait("mode CSV · spaces")
        command(v, app, "csv: align", "message Columns lined up")
        assert saved(v, app, home / "gaia.txt") == "source ra    dec\n12     10.5  -3.25\n7      8.125 4\n"
        v.key(CTRL, "q")
        assert app.process.wait(timeout=10) == 0
    with start(v, home, [], "gaia.txt") as app:
        app.wait("mode CSV · spaces")
        command(v, app, "syntax: plain", "mode Plain text")
        v.key(CTRL, "q")
        assert app.process.wait(timeout=10) == 0
    with start(v, home, [], "gaia.txt") as app:
        app.wait("minimap group=0 gaia.txt at")
        assert "mode CSV" not in app.text(), app.text()[-1500:]
    configure(home)
    settings = home / ".config/stc/settings-user.ini"
    settings.write_text("[editor]\n[CSV]\nautodetect=false\n")
    with start(v, home, [home / "cat.dat"], "cat.dat", fresh=True) as app:
        app.wait("minimap group=0 cat.dat at")
        assert "csv recognized" not in app.text()
    configure(home)
    print("separators: found, chosen, kept, and off")


def right_click(v, home):
    """The menu of a right click finds the errors, which stay marked until they are corrected, and sets the separator."""
    configure(home)
    f = home / "bad.csv"
    f.write_text('a,b,c\n1,2,3\n4,5\n6,"7,8\n9,10,11\n')
    note = home / "note.txt"
    note.write_text("x#y\n1#2\nplain\n")
    marks = lambda: int((re.findall(r"csv marks (\d+)", app.text()) or ["-1"])[-1])  # noqa: E731

    def menu(*path, shown="editor menu csv"):
        since = app.text().count(shown)
        v.click(500, 330, 3)
        wait_for(lambda: app.text().count(shown) > since, lambda: app.text()[-800:])
        sleep(0.3)
        for key in path:
            v.key(key)
            sleep(0.12)

    with start(v, home, [f], "bad.csv", fresh=True) as app:
        app.wait("mode CSV · comma")
        app.wait("menus filled")
        menu("Up", "Right", "Return")
        app.wait("message CSV: 2 lines with errors in 5 rows.")
        app.wait("palette 3 items=2")
        assert marks() == 2
        v.key("Down")  # The second error, shown while the list is open.
        app.wait("problem shown line=4")
        v.key("Return")
        sleep(0.2)
        v.key("End")
        keys(v, '",9')
        wait_for(lambda: marks() == 1, lambda: marks())
        v.key("Up")
        v.key("End")
        keys(v, ",6")
        wait_for(lambda: marks() == 0, lambda: marks())
        assert saved(v, app, f) == 'a,b,c\n1,2,3\n4,5,6\n6,"7,8",9\n9,10,11\n', f.read_text()
        # Not in a text file, also if it is shown as a table.
        guessed = home / "guess.txt"
        guessed.write_text("a,b,c\n" + "1,2,3\n" * 9)
        show(v, home, guessed)
        app.wait("csv recognized comma")
        app.wait("minimap group=0 guess.txt at")
        menu("Escape", shown="editor menu\n")
        # The selected text of a plain file becomes its separator, which makes it a table.
        show(v, home, note)
        app.wait("minimap group=0 note.txt at")
        menu("Escape", shown="editor menu\n")
        v.key(CTRL, "Home")
        v.key("Right")
        v.key(SHIFT, "Right")
        v.key(CTRL, SHIFT, "p")
        sleep(0.3)
        keys(v, "use selected text as separator")
        sleep(0.3)
        v.key("Return")
        app.wait("mode CSV · #")
        menu("Escape")
        # Elsewhere the menu has no commands for tables.
        (home / "a.py").write_text("x = 1\n")
        show(v, home, home / "a.py")
        app.wait("minimap group=0 a.py at")
        menu("Escape", shown="editor menu\n")
        assert "unknown command" not in app.text(), app.text()
    print("right_click: errors listed, marked and cleared as they are corrected; a separator from the selection")


def queries(v, home):
    """SQL over the shown text, by name or by place, into a new tab with the same separator."""
    configure(home)
    f = home / "stars.csv"
    f.write_text(STARS)
    with start(v, home, [f], "stars.csv", fresh=True) as app:
        app.wait("mode CSV · comma")
        query(v, app, "select name, a3, \"B-V\" where a3 < 0 order by a3 desc")
        app.wait("message Query: 3 rows.")
        got = text_of_tab(v, app, home, "out1.csv")
        assert got == 'name,"V, mag",B-V\nArcturus,-0.05,1.23\nCanopus,-0.74,0.15\nSirius,-1.46,0.00\n', got
        show(v, home, f)
        query(v, app, "select count(*), median(a3), a9")
        app.wait("message The query failed: there is no column a9: the table has 5.")
        query(v, app, "note, nr from t where note is not null")
        app.wait("message Query: 3 rows.", count=2)
        got = text_of_tab(v, app, home, "out2.txt")
        assert re.findall(r"^mode (.*)", app.text(), re.M)[-1] == "CSV · comma", app.text()[-800:]
        assert got == 'note,NR\n"bright, near",1\n"called ""alpha""",3\nfar,5\n', got
        assert f.read_text() == STARS
    print("queries: columns by name and place, errors, results in a new tab")


TESTS = [columns, separators, right_click, queries]


def run():
    wanted = set(sys.argv[1:])
    for test in TESTS:
        if wanted and test.__name__ not in wanted:
            continue
        with desktop() as (v, home):
            v.env.update(STC_TRACE="1")
            print(test.__name__, flush=True)
            test(v, home)
    print("Table tests passed")


if __name__ == "__main__":
    run()
