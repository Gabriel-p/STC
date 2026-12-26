"""Settings: the user's file beside the defaults, files of earlier versions, errors in it and other programs writing it.

Run with `python3 tests/settings.py [test ...]`. Each test starts STC in a private
X server and home, drives it with XTest and reads its STC_TRACE lines.
"""

import re
import shutil
import subprocess as sp
import sys

from editor import CTRL, desktop, sleep, wait_for
from project import command
from projects import focus
from workflow import SHIFT, configure, start, type_text, wait_window


def folder(home):
    """An empty folder of settings."""
    config = home / ".config/stc"
    shutil.rmtree(config, ignore_errors=True)
    config.mkdir(parents=True)
    return config


def leave(v, app):
    v.key(CTRL, "q")
    assert app.process.wait(timeout=10) == 0


def go_to(v, line):
    v.key(CTRL, "g")
    sleep(0.2)
    type_text(v, str(line))
    v.key("Return")
    sleep(0.2)


def old_versions(v, home):
    """The one long file up to 0.7.1 keeps only what it changes, and works the same."""
    config = folder(home)
    file = config / "settings-user.ini"
    old = """# STC settings. Save this file to apply changes.
# Settings from [editor] hold for every file.

[editor]
font_size=12
tab_size=4

[sidebar]
# Size of the text in the side bar.
font_size=10

[keys]
# A line that is commented out or has no keys leaves its command without keys.
save=ctrl+s, ctrl+k ctrl+s
# toggle_comment=ctrl+/, ctrl+4
duplicate=ctrl+shift+d
"""
    file.write_text(old)
    code = home / "a.py"
    code.write_text("x = 1\ny = 2\n")
    with start(v, home, [code], "a.py", fresh=True) as app:
        note = "settings-user.ini now has only the settings you changed. The file as it was is kept as settings.ini.bak."
        app.wait("message " + note)
        app.wait("start guard cleared")
        assert app.text().rindex("message ") == app.text().index("message " + note), "the note was replaced at once"
        app.wait("side bar font=10")
        v.key(CTRL, "4")
        v.key(CTRL, "slash")
        app.save(((CTRL, "k"), (CTRL, "s")))
        assert "#" not in code.read_text(), code.read_text()
        leave(v, app)
    text = file.read_text()
    assert (config / "settings.ini.bak").read_text() == old
    assert text.endswith("\n[editor]\nfont_size=12\n\n[sidebar]\n# Size of the text in the side bar.\nfont_size=10\n\n"
                         "[keys]\nsave=ctrl+s, ctrl+k ctrl+s\ntoggle_comment=\n"), text
    with start(v, home, [code], "a.py", fresh=True) as app:
        app.wait("start guard cleared")
        assert "now has only" not in app.text() and "settings problems" not in app.text(), app.text()
        leave(v, app)
    assert file.read_text() == text and not (config / "settings.ini.bak2").exists()

    # keymap.ini of 0.6.5 and before moves into it.
    file.write_text("# mine\n[editor]\nfont_size=12\n\n[Python]\nformat_on_save=true")  # No final newline.
    old_keys = "# STC key bindings. Save this file to apply changes.\n\n[keys]\n# my note\nsave=ctrl+s, ctrl+k ctrl+s\nnext_result=f6\n"
    (config / "keymap.ini").write_text(old_keys)
    with start(v, home, [code], "a.py", fresh=True) as app:
        app.wait("Key bindings now live in settings-user.ini, under [keys]. The old keymap.ini is kept as keymap.ini.bak.")
        v.key(CTRL, "End")
        type_text(v, "z")
        app.save(((CTRL, "k"), (CTRL, "s")))
        leave(v, app)
    merged = file.read_text()
    assert merged.startswith("# mine\n[editor]\nfont_size=12\n\n[Python]\nformat_on_save=true\n"), merged
    assert merged.count("[keys]") == 1 and "# my note\nsave=ctrl+s, ctrl+k ctrl+s\n" in merged, merged
    assert (config / "keymap.ini.bak").read_text() == old_keys and not (config / "keymap.ini").exists()
    configure(home)
    print("old_versions: the long file is reduced to its changes, keymap.ini moves into it")


def windows(v):
    """The titles of the STC windows on the screen, without the folders."""
    out = sp.run(["xwininfo", "-root", "-tree"], env=v.env, capture_output=True, text=True).stdout
    return [re.sub(r"^(\* )?~?/(.*/)?", r"\1", title) for title in re.findall(r'"([^"]* - STC)"', out)]


def side_by_side(v, home):
    """One window for the settings: the defaults, which cannot be changed, and the user's file. What is saved holds in the others."""
    config = folder(home)
    (config / "settings-default.ini").write_text("[editor]\nfont_size=99\n")  # Of another version.
    code = home / "a.py"
    code.write_text("x = 1\n")
    with start(v, home, [code], "a.py", fresh=True) as app:
        app.wait("start guard cleared")
        assert not (config / "settings-user.ini").exists()
        command(v, "preferences: settings")
        app.wait("settings opened place=\n")
        app.wait("load settings-default.ini")
        app.wait("load settings-user.ini")
        app.wait("groups=2")
        focus(v, "settings-user.ini")
        sleep(0.5)
        assert sorted(windows(v)) == ["a.py - STC", "settings-user.ini - STC"], windows(v)
        assert app.text().count("sidebar shown") == 1, "the settings have a side bar"
        defaults = (config / "settings-default.ini").read_text()
        assert "font_size=11" in defaults and "\npython_run=f5, ctrl+f5\n" in defaults and "font_size=99" not in defaults
        # The keys that every program has are not listed, though they work.
        assert not re.search("^(undo|save|quit|find|select_tab_1|escape)=", defaults, re.M), defaults
        # The user's file has the focus: a setting typed there holds once saved, in the other window too.
        v.key(CTRL, "End")
        type_text(v, "[sidebar]\nfont_size=15\n[keys]\nduplicate=ctrl+shift+e\ngoto_line=ctrl+f\n")
        app.save()
        app.wait("side bar font=15", count=2)
        assert (config / "settings-user.ini").read_text().endswith("font_size=15\n[keys]\nduplicate=ctrl+shift+e\ngoto_line=ctrl+f\n")
        # Typing in the defaults does nothing.
        v.key(CTRL, "1")
        wait_window(v, "settings-default.ini")
        type_text(v, "nonsense")
        v.key(CTRL, "s")
        sleep(0.3)
        assert (config / "settings-default.ini").read_text() == defaults
        # Asked again from the other window, the same one goes to the place.
        wait_window(v, "a.py")
        command(v, "preferences: key bindings")
        app.wait("settings opened place=keys")
        focus(v, "settings-user.ini")
        assert len(windows(v)) == 2, windows(v)
        sleep(0.3)
        type_text(v, "# here ")
        # Closing it asks about what is not saved, and Escape stays.
        v.key(CTRL, "w")
        app.wait("dialog Save changes to 1 file before closing?")
        sleep(0.4)
        v.key("Escape")
        app.wait("answer 0")
        sleep(0.2)
        focus(v, "settings-user.ini")
        app.save()
        assert "\n# here [keys]\n" in (config / "settings-user.ini").read_text(), (config / "settings-user.ini").read_text()
        v.key(CTRL, "w")
        wait_for(lambda: windows(v) == ["a.py - STC"], lambda: str(windows(v)))
        # The first window was left as it was, with the new keys. Those of the user win over the built-in ones.
        wait_window(v, "a.py")
        sleep(0.2)
        v.key(CTRL, "Home")
        v.key(CTRL, SHIFT, "e")
        assert app.clipboard() == b"x = 1\nx = 1\n", app.clipboard()
        v.key(CTRL, "f")
        sleep(0.2)
        type_text(v, "1")
        v.key("Return")
        sleep(0.2)
        v.key("End")
        type_text(v, "0")
        app.save()
        assert code.read_text() == "x = 10\nx = 1\n", code.read_text()
        leave(v, app)
    configure(home)
    print("side_by_side: one window with the defaults, read-only, and the user's file, followed by the others")


def refused(v, home):
    """A file with an error is not saved: a window says what is wrong and the settings in force stay."""
    config = folder(home)
    file = config / "settings-user.ini"
    good = "[editor]\nfont_size=12\n\n[sidebar]\nfont_size=10\n"
    file.write_text(good)
    with start(v, home, [file], "settings-user.ini", fresh=True) as app:
        app.wait("start guard cleared")
        app.wait("side bar font=10")
        go_to(v, 5)
        v.key("End")
        type_text(v, "00\nduplicate=f11")
        # Marked while typing, before anything is saved.
        wait_for(lambda: "settings marks 2" in app.text(), lambda: app.text()[-1500:])
        v.key(CTRL, "Home")
        v.key(CTRL, "s")
        app.wait("dialog settings-user.ini was not saved")
        app.wait("line 5: font_size must be a number from 6 to 32, or 0, not “1000”.")
        sleep(0.4)
        assert file.read_text() == good and "saved bytes" not in app.text() and "side bar font=1000" not in app.text()
        v.key("Escape")
        sleep(0.3)
        # The caret is at the error, and what was typed is still there.
        v.key("End")
        v.key("BackSpace")
        v.key("BackSpace")
        v.key("BackSpace")
        type_text(v, "4")
        v.key("Down")
        v.key("Home")
        type_text(v, "[keys]\n")
        app.save()
        app.wait("side bar font=14")
        assert file.read_text() == "[editor]\nfont_size=12\n\n[sidebar]\nfont_size=14\n[keys]\nduplicate=f11\n", file.read_text()
        app.wait("settings marks 0")
        leave(v, app)
    configure(home)
    print("refused: errors marked while typing, not saved, and saved once corrected")


def outside(v, home):
    """Errors another program wrote are told at the next start and while STC runs; the other lines hold."""
    config = folder(home)
    file = config / "settings-user.ini"
    file.write_text("[editor]\nword_wrap=maybe\nfont_sise=12\n\n[sidebar]\nfont_size=10\n")
    code = home / "a.py"
    code.write_text("x = 1\n")
    with start(v, home, [code], "a.py", fresh=True) as app:
        app.wait("dialog settings-user.ini has 2 invalid lines")
        assert "Line 2: word_wrap must be true or false, not “maybe”.\n" in app.text(), app.text()
        assert "Line 3: [editor] has no setting font_sise: did you mean font_size?" in app.text(), app.text()
        assert app.text().index("frame ") < app.text().index("dialog settings-user.ini"), "the window did not come first"
        app.wait("side bar font=10")
        sleep(0.4)
        v.key("Return")  # Go to Line.
        app.wait("settings opened place=2\n")
        focus(v, "settings-user.ini")
        sleep(0.6)
        v.key("Home")
        v.key(SHIFT, "End")
        type_text(v, "word_wrap=true")
        v.key("Down")
        v.key("Home")
        v.key(SHIFT, "End")
        type_text(v, "font_size=12")
        app.save()
        assert file.read_text().startswith("[editor]\nword_wrap=true\nfont_size=12\n"), file.read_text()
        v.key(CTRL, "w")
        wait_for(lambda: windows(v) == ["a.py - STC"], lambda: str(windows(v)))
        # While it runs, a change by another program is noticed.
        wait_window(v, "a.py")
        sleep(0.3)
        told = app.text().count("settings-user.ini changed on disk")
        file.write_text("[sidebar]\nfont_size=18\nfollow_file=\n")
        app.wait("settings-user.ini changed on disk", count=told + 1)
        app.wait("side bar font=18")
        app.wait("dialog settings-user.ini has an invalid line")
        sleep(0.4)
        v.key("Escape")
        sleep(0.3)
        leave(v, app)
    configure(home)
    print("outside: told at the start and while running, and the valid lines hold")


def default_keys(v, home):
    """F4 opens a prompt without any setup, and Ctrl+Shift+Y does nothing."""
    config = folder(home)
    note = home / "notes.txt"
    note.write_text("Plain notes.\n")
    with start(v, home, [note], "notes.txt", fresh=True) as app:
        app.wait("start guard cleared")
        v.key(CTRL, SHIFT, "y")
        sleep(0.3)
        assert "new file" not in app.text() and "Unknown command" not in app.text(), app.text()
        assert "settings problems" not in app.text() and not list(config.iterdir()), list(config.iterdir())
        if shutil.which("python3"):
            v.key("F4")
            app.wait("repl started", timeout=10)
        leave(v, app)


def renamed(v, home):
    """settings.ini, the name up to 0.7.3, becomes settings-user.ini and works the same, its open tab too."""
    config = folder(home)
    old, file = config / "settings.ini", config / "settings-user.ini"
    text = "# mine\n[editor]\ntab_size=3\n"
    old.write_text(text)
    (home / "a.py").write_text("x = 1\n")
    with start(v, home, [home / "a.py"], "a.py", fresh=True) as app:
        app.wait("message Your settings file is now called settings-user.ini.")
        app.wait("start guard cleared")
        assert file.read_text() == text and not old.exists()
        v.key(CTRL, "o")
        app.wait("dialog file")
        focus(v, "Open File")
        sleep(0.5)
        v.key(CTRL, "a")
        type_text(v, str(file))
        sleep(0.4)
        v.key("Delete")
        v.key("Return")
        app.wait("load settings-user.ini")
        focus(v, "settings-user.ini")
        sleep(0.3)
        leave(v, app)
    # A session of 0.7.3 has the old name in its tabs.
    sessions = [p for p in (home / ".local/state/stc").rglob("*") if p.is_file() and b"settings-user.ini" in p.read_bytes()]
    assert sessions, "no session names the file"
    for p in sessions:
        p.write_bytes(p.read_bytes().replace(b"settings-user.ini", b"settings.ini"))
    file.rename(old)
    with start(v, home, title="settings-user.ini") as app:
        app.wait("message Your settings file is now called settings-user.ini.")
        leave(v, app)
    assert file.read_text() == text and not old.exists()
    # With both, the new one counts and the old one is left alone.
    old.write_text("[editor]\ntab_size=7\n")
    with start(v, home, [home / "a.py"], "a.py", fresh=True) as app:
        app.wait("start guard cleared")
        assert "is now called" not in app.text()
        leave(v, app)
    assert file.read_text() == text and old.read_text() == "[editor]\ntab_size=7\n"
    print("renamed: settings.ini became settings-user.ini, in the session too, and never replaces it")


def closing(v, home):
    """The settings close with the last window of the editor, not before, and still ask about what is not saved."""
    config = folder(home)
    (config / "settings-user.ini").write_text("[keys]\n")
    for name in ("a.py", "b.py"):
        (home / name).write_text("x = 1\n")
    with start(v, home, [home / "a.py"], "a.py", fresh=True) as app:
        with start(v, home, ["--new-instance", home / "b.py"], "b.py", name="apart") as apart:
            focus(v, "b.py")
            command(v, "preferences: settings")
            focus(v, "settings-user.ini")
            apart.wait("minimap group=1")  # As in every window.
            focus(v, "a.py")
            leave(v, app)
            sleep(1.2)
            assert sorted(windows(v)) == ["b.py - STC", "settings-user.ini - STC"], windows(v)
            focus(v, "b.py")
            leave(v, apart)
            wait_for(lambda: windows(v) == [], lambda: str(windows(v)), 5)
    # With unsaved changes it asks first.
    with start(v, home, [home / "a.py"], "a.py") as app:
        command(v, "preferences: settings")
        focus(v, "settings-user.ini")
        sleep(0.4)
        type_text(v, "# mine ")
        wait_window(v, "a.py")
        leave(v, app)
        wait_for(lambda: "dialog Save changes to 1 file before closing?" in app.text(), lambda: app.text()[-1500:], 5)
        sleep(0.4)
        v.key("Escape")
        sleep(0.3)
        assert len(windows(v)) == 1, windows(v)
        focus(v, "settings-user.ini")
        app.save()
        v.key(CTRL, "q")
        wait_for(lambda: windows(v) == [], lambda: str(windows(v)), 5)
    assert "# mine " in (config / "settings-user.ini").read_text()
    # From a terminal, with no other window, it stays.
    with start(v, home, ["--settings"], "settings-user.ini", name="lone") as app:
        sleep(1.2)
        assert app.process.poll() is None
        leave(v, app)
    print("closing: with the last window, asking about changes, and not when there never was one")


def conflicts(v, home):
    """Keys that another command has are pointed out, and saved all the same."""
    config = folder(home)
    (config / "settings-user.ini").write_text("[keys]\n")
    (home / "a.py").write_text("x = 1\n")
    with start(v, home, [home / "a.py"], "a.py", fresh=True) as app:
        command(v, "preferences: settings")
        focus(v, "settings-user.ini")
        sleep(0.5)
        v.key(CTRL, "End")
        type_text(v, "duplicate=ctrl+l\n")
        app.wait("settings marks 1")
        app.save()
        app.wait("line 2: ctrl+l was a key of select_line, which loses it. To settle this, give select_line other keys or none")
        type_text(v, "select_line=ctrl+shift+d\n")
        app.wait("settings marks 0")
        app.save()
        assert (config / "settings-user.ini").read_text() == "[keys]\nduplicate=ctrl+l\nselect_line=ctrl+shift+d\n"
        v.key(CTRL, "w")
        focus(v, "a.py")
        v.key(CTRL, "l")
        assert app.clipboard() == b"x = 1\nx = 1\n", app.clipboard()
        leave(v, app)
    configure(home)
    print("conflicts: pointed out while typing and when saving, in force, gone once settled")


TESTS = [closing, conflicts, renamed, old_versions, side_by_side, refused, outside, default_keys]


def run():
    wanted = set(sys.argv[1:])
    for test in TESTS:
        if wanted and test.__name__ not in wanted:
            continue
        with desktop() as (v, home):
            v.env.update(STC_TRACE="1")
            print(test.__name__, flush=True)
            test(v, home)
    print("Settings tests passed")


if __name__ == "__main__":
    run()
