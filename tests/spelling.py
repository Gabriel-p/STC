"""Spelling: marks and the count at the bottom, suggestions, and dictionaries.

marks counts misspelled words in each kind of file, English and Spanish mixed,
while text is typed and fixed. dictionaries turns dictionaries on and off from
the list, adds one from a file, and reads one put in the settings folder.
large types into a text of 2 MB while all of it is checked.
"""

import re
import sys

from editor import CTRL, desktop, sleep, wait_for
from project import command, latencies, p95
from projects import dialog
from display import wait_window  # noqa: I001
from workflow import ALT, SHIFT, configure, start, type_text


def shown(app):
    """The count at the bottom, or 0 when there is none."""
    found = re.findall(r"^misspelled shown (?:(\d+) misspelled words?|none)$", app.text(), re.M)
    return int(found[-1] or 0) if found else 0


def expect(app, count):
    wait_for(lambda: shown(app) == count, lambda: f"{shown(app)} shown, not {count}:\n{app.text()[-1500:]}", 10)


def marks(v, home):
    configure(home)
    (home / "a.py").write_text(
        '"""Reads the catalogue.\n\nLa funcion calcula la distancia.\n\nThis is importnt.\n"""\nlenght = 1  # the lenght, in pc; see `wrng`\nx = "strng"\n'
    )
    (home / "b.md").write_text("# A titel\n\nSome `code` and a [linc](http://x.org).\n\n```\nnott checked\n```\n")
    (home / "c.txt").write_text("Una oración correcta and a correct sentence.\n")
    (home / "d.cpp").write_text("// a mispeled comment in a language that is not checked\n")
    (home / "e.tex").write_text("% !TEX spellcheck = es_ES\nEl perfil of $xx$ una galaxia \\cite{knuht}.\n")
    with start(v, home, [home / name for name in ("b.md", "c.txt", "e.tex", "d.cpp", "a.py")], "a.py", fresh=True) as app:
        expect(app, 2)  # funcion and importnt; lenght is a name of the code.
        # Ctrl+F6 goes through them and around, and Ctrl+Shift+F6 back.
        v.key(CTRL, "F6")
        v.key(CTRL, "F6")
        v.key(CTRL, "period")
        app.wait("spell suggest word=importnt")
        v.key("Escape")
        v.key(CTRL, SHIFT, "F6")
        v.key(CTRL, "period")
        app.wait("spell suggest word=funcion")
        assert re.search(r"word=funcion count=\d+ first=función", app.text()), app.text()[-600:]
        sleep(0.2)
        v.key("Return")
        expect(app, 1)
        assert "La función calcula la distancia.\n" in app.clipboard().decode()
        # Typed words count once typing pauses, and undoing counts back.
        type_text(v, "# teh wrod\n")
        expect(app, 3)
        for _ in range(12):
            v.key(CTRL, "z")
        expect(app, 2)  # The fixed word came back too.
        for key, name, count in (("1", "b.md", 2), ("2", "c.txt", 0), ("3", "e.tex", 1), ("4", "d.cpp", 0)):
            v.key(ALT, key)
            wait_window(v, name)
            expect(app, count)
        assert "spell d.cpp" not in app.text(), "a file of another kind was checked"
        assert re.search(r"spell e\.tex words=\d+ misspelled=1 ", app.text()), "the comment in e.tex was not followed"
        # Ignored words, and turning it off.
        v.key(ALT, "3")
        wait_window(v, "e.tex")
        expect(app, 1)
        command(v, "toggle spell check")
        expect(app, 0)
        command(v, "toggle spell check")
        expect(app, 1)
        v.key(CTRL, "F6")
        v.key(CTRL, "period")
        app.wait("spell suggest word=of")
        sleep(0.2)
        v.key("End")
        v.key("Return")
        expect(app, 0)
        assert not (home / ".config/stc/dictionary.txt").exists()
    print("marks: Python, Markdown, LaTeX and plain text counted; fixed, ignored and turned off")


def dictionaries(v, home):
    configure(home, "font_size=11\n")
    config = home / ".config/stc"
    ini = config / "settings-user.ini"
    (home / "a.txt").write_text("Una frase, a sentence und ein Satz mit qaplah.\n")
    # As a Sublime package is: a folder with the two files.
    mine = config / "dictionaries/Klingon"
    mine.mkdir(parents=True)
    (mine / "tlh.aff").write_text("SET UTF-8\n")
    (mine / "tlh.dic").write_text("1\nqaplah\n")
    other = home / "downloads"
    other.mkdir()
    (other / "Deutsch.aff").write_text("SET ISO8859-1\n")
    (other / "Deutsch.dic").write_text("4\nund\nein\nSatz\nmit\n")
    (other / "half.dic").write_text("1\nword\n")
    with start(v, home, [home / "a.txt"], "a.txt", fresh=True) as app:
        wait_for(lambda: shown(app) >= 3, "nothing marked", 10)
        before = shown(app)
        # The list, with those in use first. Choosing one adds it.
        command(v, "choose dictionaries")
        app.wait(" in use 2")
        type_text(v, "tlh")
        v.key("Return")
        app.wait("message Spelling dictionaries: en_US, es_ES, tlh.")
        expect(app, before - 1)
        assert ini.read_text().startswith("[editor]\nfont_size=11\ndictionaries=en_US;es_ES;tlh\n"), ini.read_text()
        # One from a file is copied beside the settings.
        command(v, "add dictionary")
        app.wait("dialog dictionary")
        dialog(v, "Add Dictionary", other / "half.dic")
        app.wait("message half.aff is missing.")
        command(v, "add dictionary")
        app.wait("dialog dictionary", count=2)
        dialog(v, "Add Dictionary", other / "Deutsch.dic")
        app.wait("message Spelling dictionaries: en_US, es_ES, tlh, Deutsch.")
        expect(app, 0)
        assert (config / "dictionaries/Deutsch.dic").exists() and (config / "dictionaries/Deutsch.aff").exists()
        # Choosing one in use takes it away.
        command(v, "choose dictionaries")
        app.wait(" in use 4")
        type_text(v, "tlh")
        v.key("Return")
        expect(app, 1)
        assert "dictionaries=en_US;es_ES;Deutsch\n" in ini.read_text()
        # One that is not there is said, and the others go on.
        ini.write_text("[editor]\ndictionaries=en_US;es_ES;Deutsch;xx_YY\n")
        command(v, "preferences settings")
        app.wait("settings opened")
        v.key(CTRL, "p")
        sleep(0.1)
        type_text(v, "a.txt")
        sleep(0.2)
        v.key("Return")
        app.wait("message There is no spelling dictionary xx_YY.")
    with start(v, home, [home / "a.txt"], "a.txt", name="again") as app:
        ini.write_text("[editor]\n[Plain text]\nspell_check=false\n")
    with start(v, home, [home / "a.txt"], "a.txt", name="off") as app:
        sleep(1.5)
        assert "spell a.txt" not in app.text() and not shown(app), app.text()
    print("dictionaries: chosen in the list, added from a file, removed, missing and off")


def large(v, home):
    """Typing goes on at its speed while a text of 2 MB is checked."""
    configure(home)
    line = "The quick brown fox salta sobre el perro and misspeled wrds follow it to the river bank.\n"
    (home / "big.txt").write_text(line * 23000)
    with start(v, home, [home / "big.txt"], "big.txt", fresh=True) as app:
        since = len(app.text())
        for ch in "typed while it is checked " * 5:
            type_text(v, ch)
        wait_for(lambda: "spell big.txt" in app.text(), "not checked", 15)
        for ch in "and typed after it ":
            type_text(v, ch)
        times = latencies(app.text(), since)
        assert len(times) > 100 and p95(times) < 30, (len(times), p95(times))
        wait_for(lambda: shown(app) >= 46000, lambda: app.text()[-800:], 15)
        found = re.findall(r"spell big\.txt words=(\d+) misspelled=(\d+) us=(\d+) scan_us=\d+ mark_us=(\d+)", app.text())
        assert int(found[-1][3]) < 30000, found
        print(f"large: {found[-1][0]} words checked in {int(found[-1][2]) / 1000:.0f} ms aside, marks drawn in {int(found[-1][3]) / 1000:.1f} ms; "
              f"typing p95 {p95(times):.1f} ms over {len(times)} keys")


def run():
    names = sys.argv[1:] or ["marks", "dictionaries", "large"]
    for name in names:
        with desktop() as (v, home):
            v.env.update(STC_TRACE="1")
            globals()[name](v, home)
    print("Spelling checks passed")


if __name__ == "__main__":
    run()
