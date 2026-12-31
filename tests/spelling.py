"""Spelling: marks and the count at the bottom, suggestions, and dictionaries.

marks counts misspelled words in each kind of file, English and Spanish mixed,
while text is typed and fixed. dictionaries turns dictionaries on and off from
the list, adds one from a file, and reads one put in the settings folder.
large types into a text of 2 MB while all of it is checked.
"""

import re
import subprocess as sp
import sys

from editor import APP, CTRL, desktop, sleep, wait_for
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
        assert "ignored_words=of\n" in (home / ".config/stc/settings-user.ini").read_text()
    print("marks: Python, Markdown, LaTeX and plain text counted; fixed, ignored and turned off")


def click_menu(v, home):
    """A right click on a misspelled word lists what it may be, with Add and Ignore, which stay in the settings. On an address it opens it."""
    configure(home, "font_size=11\n")
    ini = home / ".config/stc/settings-user.ini"
    (home / ".config/stc/dictionary.txt").write_text("# From 0.7.8\nqaplah\n")
    f = home / "a.txt"
    f.write_text("importnt\n" * 40 + "wrod qaplah kxjhv\n")
    # The desktop's browser writes what it is given.
    apps = home / ".local/share/applications"
    apps.mkdir(parents=True)
    browser = home / "browser"
    browser.write_text(f"#!/bin/sh\necho \"$1\" >>{home}/opened\n")
    browser.chmod(0o755)
    (apps / "browser.desktop").write_text(f"[Desktop Entry]\nType=Application\nName=Browser\nExec={browser} %u\nMimeType=x-scheme-handler/https;x-scheme-handler/http;\n")
    (home / ".config/mimeapps.list").write_text("[Default Applications]\nx-scheme-handler/https=browser.desktop\nx-scheme-handler/http=browser.desktop\n")

    def menu(*path):
        """Opens it, presses the keys and returns how many items there were above Undo."""
        since = app.text().count("menu top=")
        v.click(330, 330, 3)
        wait_for(lambda: app.text().count("menu top=") > since, lambda: app.text()[-800:])
        sleep(0.3)
        for key in path:
            v.key(key)
            sleep(0.12)
        return re.findall(r"^menu top=(\d+)(?: (.*))?$", app.text(), re.M)[-1]

    def page(name, line):
        """A tab of its own with every line the same, wherever the click lands."""
        (home / name).write_text(line * 40)
        sp.run([APP, home / name], env=v.env, check=True, timeout=10, stderr=sp.DEVNULL)
        wait_window(v, name)
        app.wait(f"minimap group=0 {name} at")

    with start(v, home, [f], "a.txt", fresh=True) as app:
        expect(app, 42)
        app.wait("menus filled")
        # The heading cannot be chosen, so Down goes to the first suggestion.
        menu("Down", "Return")
        expect(app, 41)
        found = int(re.search(r"word=importnt count=(\d+)", app.text())[1])
        assert found and "menu top=" + str(found + 4) in app.text(), app.text()[-500:]
        assert app.clipboard().decode().count("important\n") == 1
        v.key(CTRL, "z")
        expect(app, 42)
        # Undo is the first item after them, and Add and Ignore are the two above it.
        menu(*["Down"] * (found + 1), "Return")
        app.wait('message Added "importnt": it is in added_words')
        expect(app, 2)
        assert ini.read_text() == "[editor]\nfont_size=11\nadded_words=importnt\n", ini.read_text()
        page("b.txt", "zzyzzxq\n")
        expect(app, 40)
        menu("Up", "Escape")
        count = int(re.search(r"word=zzyzzxq count=(\d+)", app.text())[1])
        menu(*["Down"] * (count + 2), "Return")
        app.wait('message Ignored "zzyzzxq": it is in ignored_words')
        expect(app, 0)
        assert "added_words=importnt\nignored_words=zzyzzxq\n" in ini.read_text(), ini.read_text()
        # A word taken out of the settings is wrong again.
        ini.write_text("[editor]\nadded_words=importnt\n")
        expect(app, 40)
        page("c.txt", "https://x.org/a_(b)?c=1.\n")
        assert menu("Down", "Return") == ("2", "https://x.org/a_(b)?c=1"), app.text()[-300:]
        wait_for(lambda: (home / "opened").exists(), lambda: app.text()[-500:], 5)
        wait_for(lambda: (home / "opened").read_text() == "https://x.org/a_(b)?c=1\n", lambda: (home / "opened").read_text(), 5)
        page("d.txt", "Right words\n")
        assert menu("Escape") == ("0", ""), app.text()[-300:]
        v.key(CTRL, "q")
        app.process.wait(timeout=10)
    with start(v, home, [f], "a.txt", name="again") as app:
        expect(app, 2)  # Only the two that are in no list.
    print("click_menu: suggestions, added and ignored words kept, and an address opened")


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
        sleep(0.5)  # The dialog is still closing.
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
    names = sys.argv[1:] or ["marks", "click_menu", "dictionaries", "large"]
    for name in names:
        with desktop() as (v, home):
            v.env.update(STC_TRACE="1")
            globals()[name](v, home)
    print("Spelling checks passed")


if __name__ == "__main__":
    run()
