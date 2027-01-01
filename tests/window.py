"""STC 0.6.1 to 0.6.9 window: menu bar, settings button, side bar, minimap and its marks, panes, tabs and font.

Run with `python3 tests/window.py [test ...]`. Each test starts STC in a private
X server and home, drives it with XTest and reads its STC_TRACE lines.
"""

import re
import shutil
import subprocess as sp
import sys
import time
from contextlib import contextmanager
from pathlib import Path

from editor import clock, APP, CTRL, desktop, put, selected, sleep, wait_for
from project import command, latencies, p95
from projects import focus
from python import FAKE, python_settings
from workflow import ALT, SHIFT, configure, start, type_text

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "bench"))
import display  # noqa: E402

ROW = 22  # The height of a line of text.
LONG = "".join(f"value_{i} = {i}  # line {i} of a file long enough to scroll\n" for i in range(600))


def geometry(v, title):
    """The window's width and height."""
    window = display.wait_window(v, title)
    out = sp.check_output(["xwininfo", "-id", str(window)], env=v.env, text=True)
    width = int(re.search(r"Width: (\d+)", out).group(1))
    height = int(re.search(r"Height: (\d+)", out).group(1))
    return width, height


def first_line(app):
    found = re.findall(r"minimap group=0 first=(\d+) top=(\d+)", app.text())
    return int(found[-1][0]) if found else 0


def defaults(v, home):
    """A fresh start shows the side bar on the left and a minimap, in DejaVu Sans Mono."""
    configure(home)
    (home / "long.py").write_text(LONG)
    with start(v, home, [home / "long.py"], "long.py", fresh=True) as app:
        app.wait("fonts added=3")
        app.wait("editor font DejaVu Sans Mono")
        app.wait("sidebar shown")
        app.wait("sidebar side=left")
        app.wait("menus filled")
        assert "menu names an unknown command" not in app.text(), app.text()
        app.wait("minimap group=0 long.py at")
        x, y, w, h = map(int, re.findall(r"minimap group=0 long\.py at x=(\d+) y=(\d+) w=(\d+) h=(\d+)", app.text())[-1])
        assert w == 110 and h > 300, (w, h)
        # A click low in the overview brings that part of the file into view.
        v.click(x + w // 2, y + h - 20)
        wait_for(lambda: first_line(app) > 100, lambda: f"no scroll:\n{app.text()[-2000:]}")
        clicked = first_line(app)
        # Dragging the shade up scrolls back toward the top.
        shade = [int(n) for n in re.findall(r"minimap group=0 first=\d+ top=\d+ shade=(\d+)\+", app.text())][-1]
        v.move(x + w // 2, y + shade + 4)
        display.button(v.d, 1, 1, 0)
        for step in range(1, 11):
            v.move(x + w // 2, y + shade + 4 - step * 15)
            sleep(0.03)
        display.button(v.d, 1, 0, 0)
        display.sync(v.d, 0)
        wait_for(lambda: first_line(app) < clicked - 20, lambda: f"no drag:\n{app.text()[-2000:]}")
        dragged = first_line(app)
        # The wheel over the overview scrolls the text.
        v.move(x + w // 2, y + 40)
        for _ in range(3):
            v.click(x + w // 2, y + 40, which=5)
            sleep(0.05)
        wait_for(lambda: first_line(app) >= dragged + 3, lambda: f"no wheel scroll:\n{app.text()[-2000:]}")
        # The scrollbar is right of the overview, at the window's edge, and scrolls the text.
        width, _ = geometry(v, "long.py")
        assert x + w <= width - 6, (x, w, width)
        v.click(width - 4, y + h - 8)
        wait_for(lambda: first_line(app) > 450, lambda: f"no scrollbar scroll:\n{app.text()[-2000:]}")
        v.click(width - 4, y + 4)
        wait_for(lambda: first_line(app) < 50, lambda: f"no scrollbar scroll up:\n{app.text()[-2000:]}")
        # Typing with the overview shown.
        v.key(CTRL, "End")
        sleep(0.3)
        since = len(app.text())
        for ch in "typed_with_minimap = 1\n" * 3:
            type_text(v, ch)  # One key at a time, so each is its own frame.
        sleep(0.4)
        times = latencies(app.text(), since)
        print(f"defaults: click to line {clicked}, drag to {dragged}, scrollbar right of the overview; typing p95 {p95(times):.1f} ms over {len(times)} keys")


def minimap_bottom(v, home):
    """Dragging the minimap to the end of the file and past it never sends the text back up."""
    for wrap, past in (("false", "true"), ("true", "true"), ("false", "false")):
        configure(home, f"word_wrap={wrap}\nscroll_past_end={past}\n")
        lines = [f"value_{i} = {i}" + (" + " + " + ".join(f"other_{k}" for k in range(60)) if i % 7 == 0 else "") for i in range(900)]
        (home / "long.py").write_text("\n".join(lines) + "\n")
        with start(v, home, [home / "long.py"], "long.py", fresh=True) as app:
            app.wait("minimap group=0 long.py at")
            x, y, w, h = map(int, re.findall(r"minimap group=0 long\.py at x=(\d+) y=(\d+) w=(\d+) h=(\d+)", app.text())[-1])
            sleep(0.3)  # Wrapping ends in the idle time.
            def drag(since, targets):
                for to in targets:
                    v.move(x + w // 2, y + to)
                    sleep(0.015)
                sleep(0.2)
                return [tuple(map(int, m)) for m in re.findall(r"minimap group=0 first=(\d+) top=(\d+) shade=(-?\d+)\+", app.text()[since:])]
            v.move(x + w // 2, y + 6)
            display.button(v.d, 1, 1, 0)
            down = drag(len(app.text()), [*range(10, h - 30, 6), *range(h - 30, h)])
            back = drag(len(app.text()), range(h - 1, 6, -6))
            display.button(v.d, 1, 0, 0)
            display.sync(v.d, 0)
            firsts = [f for f, _, _ in down]
            assert max(firsts) > 830, firsts[-10:]
            assert firsts == sorted(firsts), (wrap, past, firsts)
            assert all(b <= a for a, b in zip([f for f, _, _ in back], [f for f, _, _ in back][1:])), (wrap, past, back)
            # The shade stays inside the overview and goes with the pointer.
            assert all(0 <= s <= h for _, _, s in down + back), (wrap, past, down)
            jumps = [b[2] - a[2] for a, b in zip(down, down[1:])]
            assert wrap == "true" or min(jumps) >= 0, (wrap, past, jumps)
            assert back[-1][0] < 40, back[-3:]
    configure(home)
    print("minimap_bottom: one way to the end and past it, with wrapped lines and without")


def empty_group(v, home):
    """Typing or pasting after closing the last tab starts a new file, as in Sublime."""
    configure(home)
    (home / "a.py").write_text("print('a')\n")
    with start(v, home, [home / "a.py"], "a.py", fresh=True) as app:
        app.wait("minimap group=0 a.py at")  # The overview is made once typing pauses.
        v.key(CTRL, "w")
        app.wait("minimap group=0 (none)")
        sleep(0.3)
        type_text(v, "hello")
        app.wait("typed into empty group 0")
        assert app.text().count("typed into empty group") == 1, app.text()
        assert app.clipboard() == b"hello", app.clipboard()
    print("empty_group: typing into an empty group made an untitled tab with the text")


def panes(v, home):
    """New panes follow Origami: they split the focused pane, start with an empty tab and keep the focus."""
    configure(home, "hot_exit=true\n")
    (home / "a.py").write_text("print('a')\n")
    with start(v, home, [home / "a.py"], "a.py", fresh=True) as app:
        app.wait("minimap group=0 a.py at")
        v.key(CTRL, "k")
        v.key(CTRL, "Right")
        app.wait("pane created group=1 right of group=0")
        app.wait("new file group=1 tabs=1")
        app.wait("layout h0.500(g0,g1) groups=2")
        sleep(0.3)
        display.wait_window(v, "a.py")  # The focus stays.
        # The bar of the pane that is not selected is darker, and so are its tabs.
        width, side = geometry(v, "a.py")[0], 240

        def bars():
            # What is left of the button for a new tab, in each.
            row, middle = overview_row(v, 0, 5, width), (width + side) // 2
            return row[middle - 60], row[width - 60]

        full, aside = (0x4F, 0x56, 0x5E), (0x44, 0x4A, 0x51)
        wait_for(lambda: near(bars()[0], full, 2) and near(bars()[1], aside, 4), bars, 5)

        def pages():
            row = overview_row(v, 0, 300, width)
            return row[(width + side) // 2 - 100], row[width - 200]

        # The light page of a new tab is darker too, and a dark one is a trace lighter.
        wait_for(lambda: near(pages()[0], (0x30, 0x38, 0x41), 1) and near(pages()[1], (0xDC, 0xDE, 0xDF), 1), pages, 5)
        v.key(CTRL, "k")
        v.key("Right")  # Go to the pane on the right, which exists.
        display.wait_window(v, "untitled")
        wait_for(lambda: near(bars()[0], aside, 4) and near(bars()[1], full, 2), bars, 5)
        wait_for(lambda: near(pages()[0], (0x35, 0x3C, 0x45), 1) and near(pages()[1], (0xFC, 0xFD, 0xFD), 1), pages, 5)
        v.key(CTRL, "k")
        v.key("Left")
        display.wait_window(v, "a.py")
        v.key(CTRL, "k")
        v.key(CTRL, "Down")
        app.wait("pane created group=2 down of group=0")
        app.wait("layout h0.500(v0.500(g0,g2),g1) groups=3")
        sleep(0.3)
        v.key(CTRL, "k")
        v.key("Down")
        display.wait_window(v, "untitled")
        v.key(CTRL, "k")
        v.key("Up")
        display.wait_window(v, "a.py")
        assert app.text().count("pane created") == 2, app.text()
        # Close the pane below: the right one is still there.
        v.key(CTRL, "k")
        v.key(CTRL, SHIFT, "Down")
        app.wait("layout h0.500(g0,g1) groups=2", count=2)
        command(v, "layout close pane")
        app.wait("layout g0 groups=1")
        wait_for(lambda: near(bars()[0], full, 2), bars, 5)
        # The tabs joined the remaining pane; no file was carried into the new ones.
        assert app.text().count("new file group=") == 2, app.text()
        sleep(0.3)
        display.wait_window(v, "a.py")
        # Right-click the tab bar beside the tabs: Move File to New Pane > Right.
        v.click(700, 20, which=3)
        app.wait("pane menu group=0")
        for key in ("Down",) * 5 + ("Right", "Return"):
            v.key(key)
            sleep(0.15)
        app.wait("pane created group=1 right of group=0", count=2)
        app.wait("layout h0.500(g0,g1) groups=2", count=3)
        v.key(CTRL, "q")
        app.process.wait(timeout=10)
    with start(v, home, title="a.py") as app:
        app.wait("layout h0.500(g0,g1) groups=2")
        app.wait("session restored=")
        sleep(0.8)
        # The left pane had only an untitled tab without text: it stays empty.
        assert "new file" not in app.text(), app.text()
        v.key(CTRL, "w")  # Now both are.
        display.wait_window(v, "STC")
        sleep(0.8)
        v.key(CTRL, "q")
        app.process.wait(timeout=10)
    with start(v, home) as app:
        app.wait("layout h0.500(g0,g1) groups=2")
        app.wait("session restored=")
        sleep(0.8)
        assert "new file" not in app.text(), app.text()
        v.click(500, 400)
        sleep(0.2)
        type_text(v, "hi")
        app.wait("typed into empty group 0")
    print("panes: Origami new, go to and close pane, empty new tabs, tab bar menu and session restore, empty panes stay empty")


def unselected_page(v, home):
    """The page of a pane that is not selected has Sublime's other shade, also after typing in the other and a change of theme."""
    configure(home, "theme=Mariana\n")
    for name in ("a.md", "b.py"):
        (home / name).write_text("x\n" * 60)
    with start(v, home, [home / "a.md", home / "b.py"], "b.py", fresh=True) as app:
        app.wait("menus filled")
        v.key(CTRL, "k")
        v.key(CTRL, ALT, "Right")
        app.wait("layout h0.500(g0,g1) groups=2")
        width, side = geometry(v, "b.py")[0], 240

        def pages():
            row = overview_row(v, 0, 300, width)
            return row[(width + side) // 2 - 100], row[width - 200]

        def are(left, right):
            wait_for(lambda: near(pages()[0], left, 1) and near(pages()[1], right, 1), pages, 5)

        are((0xDC, 0xDE, 0xDF), (0x30, 0x38, 0x41))
        for _ in range(5):  # Painted again and again it stays the same.
            type_text(v, "abc")
            v.key("Page_Down")
            v.move(400, 300)
            v.scroll(400, 300, 1) if hasattr(v, "scroll") else v.click(400, 300, 5)
            sleep(0.1)
        are((0xDC, 0xDE, 0xDF), (0x30, 0x38, 0x41))
        v.key(CTRL, "k")
        v.key("Left")
        are((0xFC, 0xFD, 0xFD), (0x35, 0x3C, 0x45))
        ini = home / ".config/stc/settings-user.ini"
        ini.write_text(ini.read_text().replace("theme=Mariana", "theme=Solarized Light"))
        are((0xFD, 0xF6, 0xE3), (0xF5, 0xEF, 0xDC))
        # With one pane left there is no other.
        command(v, "layout close pane")
        app.wait("layout g0 groups=1")
        sleep(0.3)
        assert near(pages()[1], (0xFD, 0xF6, 0xE3), 1), pages()
        v.key(CTRL, "q")
        app.process.wait(timeout=10)
    print("unselected_page: light, dark, scrolled, another theme and a single pane")


def presets(v, home):
    """Groups added by Ctrl+number or the Alt+Shift layout keys start with an empty tab too."""
    configure(home)
    (home / "a.py").write_text("print('a')\n")
    with start(v, home, [home / "a.py"], "a.py", fresh=True) as app:
        app.wait("minimap group=0 a.py at")
        v.key(CTRL, "3")
        app.wait("new file group=1 tabs=1")
        app.wait("new file group=2 tabs=1")
        app.wait("groups=3")
        display.wait_window(v, "untitled")
        v.key(ALT, SHIFT, "1")
        app.wait("layout g0 groups=1")
        v.key(ALT, SHIFT, "3")
        app.wait("layout h0.333(g0,h0.500(g1,g2)) groups=3")
        app.wait("new file group=1 tabs=1", count=2)
        app.wait("new file group=2 tabs=1", count=2)
    print("presets: Ctrl+3 and three columns add groups with empty tabs")


def tab_bar(v, home):
    """The + button and a double click on the empty tab bar open new tabs; a double click on a tab does not."""
    configure(home)
    (home / "a.py").write_text("print('a')\n")
    with start(v, home, [home / "a.py"], "a.py", fresh=True) as app:
        app.wait("minimap group=0 a.py at")
        width, _ = geometry(v, "a.py")
        v.click(width - 19, 20)
        app.wait("new file group=0 tabs=2")
        display.wait_window(v, "untitled")
        v.click(width - 120, 20)
        v.click(width - 120, 20)  # A double click on the empty bar.
        app.wait("new file group=0 tabs=3")
        v.click(290, 20)
        v.click(290, 20)  # A double click on a tab keeps it; it opens nothing.
        sleep(0.5)
        assert app.text().count("new file group=") == 2, app.text()
        # Each pane has its own button.
        v.key(CTRL, "k")
        v.key(CTRL, "Right")
        app.wait("new file group=1 tabs=1")
        sleep(0.4)
        v.click(width - 19, 20)
        app.wait("new file group=1 tabs=2")
    print("tab_bar: + button and double click open tabs in their pane")


def folder_tree(v, home):
    """Right-clicking the side bar shows a menu and previews nothing; the side bar browses the disk."""
    configure(home)
    proj = home / "proj"
    (proj / "sub").mkdir(parents=True)
    (proj / "a.py").write_text("print('a')\n")
    (proj / "sub/b.py").write_text("print('b')\n")
    with start(v, home, [proj, proj / "a.py"], "a.py (proj)", fresh=True) as app:
        app.wait("menus filled")
        app.wait(f"tree root={proj} project=1")
        sleep(0.3)
        since = len(app.text())
        v.click(80, 85, which=3)  # a.py
        app.wait("tree menu file a.py")
        sleep(0.3)
        v.key("Escape")
        sleep(0.3)
        v.click(60, 63, which=3)  # sub
        app.wait("tree menu folder sub")
        v.key("Escape")
        sleep(0.3)
        assert "preview" not in app.text()[since:], app.text()[since:]
        # Rename the open file: its tab follows.
        v.click(80, 85, which=3)
        app.wait("tree menu file a.py", count=2)
        for _ in range(5):  # Open, Open in New Pane Right, New File, New Folder, Rename.
            v.key("Down")
            sleep(0.05)
        v.key("Return")
        app.wait("prompt Rename")
        sleep(0.3)
        type_text(v, "c")  # Replaces the selected "a" of a.py.
        v.key("Return")
        app.wait("tree renamed a.py to c.py")
        assert (proj / "c.py").exists() and not (proj / "a.py").exists()
        display.wait_window(v, "c.py (proj)")
        # A name that is open in a tab is refused, though its file went from the disk.
        (proj / "d.py").write_text("print('d')\n")
        wait_for(lambda: "rows=3" in app.text(), "d.py is not listed", 8)
        sleep(0.3)
        (proj / "c.py").unlink()
        wait_for(lambda: app.text().count("tree refresh rel= rows=2") > 1, "c.py is still listed", 8)
        sleep(0.3)
        v.click(80, 85, which=3)
        app.wait("tree menu file d.py")
        for _ in range(5):
            v.key("Down")
            sleep(0.05)
        v.key("Return")
        app.wait("prompt Rename", count=2)
        sleep(0.3)
        type_text(v, "c")
        v.key("Return")
        app.wait("message c.py is still open in a tab under that name. Close it first, or choose another name.")
        assert (proj / "d.py").exists() and not (proj / "c.py").exists()
        (proj / "d.py").rename(proj / "c.py")
        sleep(1)
        # New File in a folder.
        v.click(60, 63, which=3)
        app.wait("tree menu folder sub", count=2)
        v.key("Down")
        v.key("Return")
        app.wait("prompt New File")
        sleep(0.3)
        type_text(v, "n.py")
        v.key("Return")
        display.wait_window(v, "n.py (proj)")
        assert (proj / "sub/n.py").exists()
        # Up to the parent folder, then back to the project.
        v.click(172, 16)
        app.wait(f"tree root={home} project=0")
        sleep(0.3)
        v.click(146, 16)
        app.wait(f"tree root={proj} project=1", count=2)
        v.click(172, 16)
        app.wait(f"tree root={home} project=0", count=2)
        sleep(0.3)
        v.key(CTRL, "q")
        app.process.wait(timeout=10)
    with start(v, home, title="n.py (proj)") as app:
        app.wait(f"tree root={home} project=0")
        # Reveal in Side Bar finds the file in the folder shown.
        command(v, "reveal in side bar")
        app.wait("tree fill rel=proj/sub")
        v.click(146, 16)  # Back to the project.
        app.wait(f"tree root={proj} project=1")
    print("folder_tree: menu without preview, rename, new file, up, back and restore")


def delete_file(v, home):
    """Delete File closes the file's tabs and opens no other file; unsaved changes are asked about."""
    configure(home)
    proj = home / "proj"
    proj.mkdir(parents=True)
    for name in "abcd":
        (proj / f"{name}.py").write_text(f"print('{name}')\n")

    def delete(name, count):
        v.click(80, 63, which=3)  # The first file.
        app.wait(f"tree menu file {name}", count=count)
        for _ in range(6):  # Open, Open in New Pane Right, New File, New Folder, Rename, Delete File.
            v.key("Down")
            sleep(0.05)
        v.key("Return")

    with start(v, home, [proj, proj / "d.py", proj / "a.py"], "a.py (proj)", fresh=True) as app:
        app.wait("menus filled")
        app.wait(f"tree root={proj} project=1")
        sleep(0.3)
        since = len(app.text())
        delete("a.py", 1)
        app.wait("closed deleted a.py")
        app.wait("tree trashed a.py")
        app.wait("tree refresh rel= rows=3")
        display.wait_window(v, "d.py (proj)")
        sleep(0.5)
        assert not (proj / "a.py").exists()
        assert "preview " not in app.text()[since:], app.text()[since:]
        # The row that took its place is not selected, so a click previews it.
        v.click(80, 63)
        app.wait("preview b.py")
        display.wait_window(v, "b.py (proj)")
        # Unsaved changes: Cancel keeps the file and the tab.
        v.click(600, 300)
        type_text(v, "x")
        sleep(0.3)
        delete("b.py", 1)
        app.wait("confirm Delete File")
        sleep(0.3)
        display.wait_window(v, "STC")
        v.key("Escape")
        sleep(0.3)
        assert (proj / "b.py").exists() and "closed deleted b.py" not in app.text()
        since = len(app.text())
        delete("b.py", 2)
        app.wait("confirm Delete File", count=2)
        sleep(0.3)
        display.wait_window(v, "STC")  # The keys go to the question.
        v.key(ALT, "m")  # Move to Trash.
        app.wait("closed deleted b.py")
        app.wait("tree refresh rel= rows=2")
        sleep(0.3)
        assert not (proj / "b.py").exists()
        # Another program deletes the selected file: nothing opens.
        v.click(80, 63)
        app.wait("preview c.py")
        sleep(0.3)
        since = len(app.text())
        (proj / "c.py").unlink()
        wait_for(lambda: "tree refresh rel= rows=1" in app.text(), "c.py is still listed", 8)
        sleep(0.3)
        assert "preview " not in app.text()[since:], app.text()[since:]
    print("delete_file: tabs close, nothing opens, unsaved changes ask")


def dialog_shown(v):
    """The About dialog is light, over the dark editor in the middle of the window."""
    return sum(luminance(c) > 200 for c in overview_row(v, 300, 440, 200)) > 150


def about(v, home):
    """About opens a dialog from the palette and the settings button."""
    configure(home)
    (home / "a.py").write_text("print('a')\n")
    with start(v, home, [home / "a.py"], "a.py", fresh=True) as app:
        app.wait("menus filled")
        assert not dialog_shown(v)
        command(v, "stc about")
        app.wait("about shown version=")
        # The address of the source is a link.
        assert "about link=https://github.com/Gabriel-p/STC\n" in app.text()
        assert re.search(r"about picture=/\S+io\.github\.stc\.Editor\.svg", app.text()), app.text()
        wait_for(lambda: dialog_shown(v), "no About dialog")
        v.key("Escape")
        wait_for(lambda: not dialog_shown(v), "the About dialog did not close")
        width, height = geometry(v, "a.py")
        v.click(48, height - 13)
        app.wait("main menu")
        sleep(0.2)
        v.key("Up")  # About STC is the last item.
        v.key("Return")
        app.wait("about shown", count=2)
        wait_for(lambda: dialog_shown(v), "no About dialog from the settings button")
    print("about: the dialog opens from the palette and the settings button")


def drag(v, x0, y0, x1, y1):
    """Drags with the first button in small steps, as a hand would."""
    v.move(x0, y0)
    display.button(v.d, 1, 1, 0)
    display.sync(v.d, 0)
    sleep(0.1)
    for i in range(1, 21):
        v.move(x0 + (x1 - x0) * i // 20, y0 + (y1 - y0) * i // 20)
        sleep(0.03)
    sleep(0.2)
    display.button(v.d, 1, 0, 0)
    display.sync(v.d, 0)


def tab_drag(v, home):
    """Tabs are dragged within a bar, to another pane's bar and onto another pane's text."""
    configure(home)
    for name in ("a", "b"):
        (home / f"{name}.py").write_text(f"print('{name}')\n")
    with start(v, home, [home / "a.py", home / "b.py"], "b.py", fresh=True) as app:
        app.wait("minimap group=0 b.py at")
        sleep(0.3)
        drag(v, 350, 20, 250, 20)  # b.py before a.py.
        app.wait("tab dropped group=0 index=0 from group=0")
        v.key(CTRL, "k")
        v.key(CTRL, "Right")
        app.wait("pane created group=1 right of group=0")
        sleep(0.5)
        drag(v, 277, 20, 700, 20)  # b.py, now first, to the right pane's bar.
        app.wait("tab dropped group=1 index=1 from group=0")
        display.wait_window(v, "b.py")
        sleep(0.3)
        drag(v, 277, 20, 650, 300)  # a.py onto the right pane's text: it goes last there.
        app.wait("tab dropped group=1 index=2 from group=0")
        display.wait_window(v, "a.py")
        assert "print('a')" not in (home / "b.py").read_text()  # Not dropped as text.
    print("tab_drag: reorder within a bar, move to another pane's bar and onto its text")


def tab_slot(v, home):
    """A tab dragged over a bar slides the others apart where it would land; elsewhere the space closes."""
    configure(home)
    for name in ("a", "b", "c"):
        (home / f"{name}.py").write_text(f"print('{name}')\n")
    accent = (0x3A, 0x90, 0x86)

    def hold(x0, points):
        v.move(x0, 20)
        display.button(v.d, 1, 1, 0)
        display.sync(v.d, 0)
        sleep(0.1)
        for x, y in points:
            v.move(x, y)
            sleep(0.03)

    def release():
        display.button(v.d, 1, 0, 0)
        display.sync(v.d, 0)

    with start(v, home, [home / f"{n}.py" for n in "abc"], "c.py", fresh=True) as app:
        app.wait("minimap group=0 c.py at")
        v.key(CTRL, "k")
        v.key(CTRL, "Right")
        app.wait("pane created group=1 right of group=0")
        sleep(0.5)
        # a.py over the right pane's bar, left of its tab: a slot opens there, sliding.
        hold(270, [(280 + 14 * i, 20) for i in range(17)] + [(530, 20)])
        app.wait("tab slot group=1 at=0")
        app.wait("tab slot open group=1 at=0")
        # Over the text of that pane the slot moves to the end of its bar.
        v.move(620, 300)
        v.move(624, 304)
        app.wait("tab slot open group=1 at=1")
        # Over the side bar there is nowhere to drop: the slot closes, and letting go leaves the tab where it was.
        v.move(100, 300)
        v.move(104, 304)
        app.wait("tab slot closing")
        release()
        sleep(1)
        assert "tab dropped" not in app.text(), app.text()[-1000:]
        assert any(near(c, accent, 14) or near(c, (0x5F, 0x67, 0x6F), 14) for c in overview_row(v, 245, 5, 200))
        # In its own bar, the first tab goes last, and the tab order is right after it.
        hold(270, [(280 + 10 * i, 20) for i in range(20)])
        release()
        app.wait("tab dropped group=0 index=2 from group=0")
        v.key(ALT, "1")
        display.wait_window(v, "b.py")
        v.key(ALT, "3")
        display.wait_window(v, "a.py")
    print("tab_slot: opens where the tab would land, follows the pointer, closes elsewhere")


def quick_quit(v, home):
    """Quitting right after the first frame, before the work put off until then, ends cleanly."""
    configure(home)
    (home / "a.py").write_text("def f():\n    return None\n")
    for wait in (0, *(n / 100 for n in range(5, 17)), 0.3):  # Some put-off work is due while the window closes.
        with start(v, home, [home / "a.py"], "a.py", fresh=True) as app:
            app.wait("frame ")
            sleep(wait)
            app.process.terminate()
            assert app.process.wait(timeout=10) == 0, (wait, app.process.returncode, app.text()[-800:])
    print("quick_quit: clean exits up to 300 ms after the first frame")


def dirty_tab(v, home):
    """A tab with unsaved changes is underlined in orange, selected or not."""
    configure(home)
    for name in ("a", "b"):
        (home / f"{name}.py").write_text(f"print('{name}')\n")
    orange = (0xF9, 0xAE, 0x58)

    def underlined(x0, x1):
        return any(sum(near(c, orange, 20) for c in overview_row(v, x0, y, x1 - x0)) > 20 for y in range(30, 45))

    with start(v, home, [home / "a.py", home / "b.py"], "b.py", fresh=True) as app:
        app.wait("minimap group=0 b.py at")
        sleep(0.3)
        assert not underlined(241, 400)
        type_text(v, "x")
        wait_for(lambda: underlined(320, 380), "no underline on the selected dirty tab")
        assert not underlined(245, 305)
        v.key(ALT, "1")
        display.wait_window(v, "a.py")
        sleep(0.3)
        wait_for(lambda: underlined(320, 380), "no underline on the unselected dirty tab")
        assert not underlined(245, 305)
    print("dirty_tab: orange underline on the dirty tab, selected or not")


def escape_panel(v, home):
    """Escape hides the build panel, from the editor and from the panel."""
    configure(home)
    failing = home / "bin/failing-latexmk"
    failing.parent.mkdir(exist_ok=True)
    failing.write_text("#!/bin/sh\necho broken\nexit 1\n")
    failing.chmod(0o755)
    (home / ".config/stc/settings-user.ini").write_text(f"[editor]\n[LaTeX]\nlatexmk_command={failing}\nview_after_build=false\n")
    (home / "a.tex").write_text("\\documentclass{article}\n\\begin{document}\nText.\n\\end{document}\n")
    with start(v, home, [home / "a.tex"], "a.tex", fresh=True) as app:
        app.wait("minimap group=0 a.tex at")
        v.key(CTRL, "b")
        app.wait("latex panel shown focus=0", timeout=10)
        app.wait("latex panel at x=")
        sleep(0.3)
        # Extra carets go first, then the panel.
        v.key(CTRL, "a")
        v.key(CTRL, SHIFT, "l")
        v.key("Escape")
        sleep(0.2)
        assert "panel hidden" not in app.text(), app.text()
        v.key("Escape")
        app.wait("panel hidden")
        v.key(CTRL, "b")
        app.wait("latex panel shown focus=0", count=2, timeout=10)
        sleep(0.3)
        x, y, line = map(int, re.findall(r"latex panel at x=(\d+) y=(\d+) line=(\d+)", app.text())[-1])
        v.click(x + 40, y + line // 2)  # The keyboard moves to the panel.
        sleep(0.2)
        v.key("Escape")
        app.wait("panel hidden", count=2)
    print("escape_panel: Escape hides the build panel from the editor and the panel")


def ibus_click(v, home):
    """Clicks after quick pane splits survive the ibus input method.

    Each split re-adds every view, so Scintilla drops its input method context
    and makes a new one. ibus 1.5.29 creates its context over D-Bus and hooks the
    view's button presses. When a context was dropped before that call returned,
    unpatched Scintilla left the hook on a freed context and the next click
    crashed (0.6.3).
    """
    if not shutil.which("ibus-daemon"):
        print("ibus_click: skipped, no ibus-daemon")
        return
    v.env.update(GTK_IM_MODULE="ibus")
    daemon = sp.Popen(
        ["ibus-daemon", "--panel=disable", "--emoji-extension=disable", "--xim=false", "--replace"],
        env=v.env, stdout=sp.DEVNULL, stderr=sp.DEVNULL,
    )
    try:
        def address():
            out = sp.run(["ibus", "address"], env=v.env, capture_output=True, text=True).stdout.strip()
            return out not in ("", "(null)")
        wait_for(address, "ibus-daemon did not start", 10)
        configure(home)
        (home / "a.py").write_text("print('a')\n")
        with start(v, home, [home / "a.py"], "a.py", fresh=True) as app:
            app.wait("minimap group=0 a.py at")
            sleep(0.5)
            for _ in range(3):
                for _ in range(3):
                    v.key(CTRL, "k")
                    v.key(CTRL, "Right")
                sleep(0.05)
                for x in range(80, 1280, 120):
                    v.click(x, 300)
                    sleep(0.02)
                sleep(0.3)
                assert app.process.poll() is None, f"crashed with {app.process.returncode}"
    finally:
        daemon.terminate()
        daemon.wait(timeout=10)
    print("ibus_click: clicks after quick splits survive ibus")


def luminance(c):
    return 0.2126 * c[0] + 0.7152 * c[1] + 0.0722 * c[2]


def menu_contrast(v, home):
    """Menu labels are light on the dark menu, and separators thin and dark, in the default and an elementary theme."""
    configure(home)
    (home / "a.py").write_text("print('a')\n")
    themes = [None]
    if Path("/usr/share/themes/io.elementary.stylesheet.blueberry").is_dir():
        themes.append("io.elementary.stylesheet.blueberry")
    for theme in themes:
        if theme:
            v.env["GTK_THEME"] = theme
        with start(v, home, [home / "a.py"], "a.py", fresh=True) as app:
            app.wait("menus filled")
            sleep(0.3)
            v.key("F10")
            app.wait("main menu")
            sleep(0.5)
            # The menu goes up from the gear button. Its labels start near x 50.
            height = geometry(v, "a.py")[1]
            top, bottom = height - 350, height - 30
            rows = [overview_row(v, 20, y, 280) for y in range(top, bottom)]
            # Label text: many light pixels where the item names are.
            bright = sum(luminance(c) > 150 for row in rows for c in row[25:125])
            dark = sum(luminance(c) < 60 for row in rows for c in row) / sum(len(r) for r in rows)
            white_rows = [top + i for i, row in enumerate(rows) if sum(luminance(c) > 200 for c in row) > 200]
            assert bright > 300, (theme, bright)
            assert dark > 0.6, (theme, dark)
            assert not white_rows, (theme, white_rows)
            # View > Side Bar: only the hovered item of a submenu is highlighted (0.6.3 boxed every label).
            for _ in range(5):
                v.key("Down")
                sleep(0.05)
            v.key("Right")
            sleep(0.6)
            hover = (0x4F, 0x56, 0x5E)
            boxed = [y for y in range(5, height) if sum(near(c, hover, 6) for c in overview_row(v, 330, y, 200)) > 40]
            assert 15 < len(boxed) < 70, (theme, len(boxed))
            for _ in range(3):
                v.key("Escape")
        v.env.pop("GTK_THEME", None)
        print(f"menu_contrast: {theme or 'default'} theme, {bright} light label pixels")


def messages(v, home):
    """A message at the bottom goes after some seconds, also that of New Project."""
    configure(home, keymap="new_project=f9\n")
    (home / "a.txt").write_text("plain words\n")
    with start(v, home, [home / "a.txt"], "a.txt", fresh=True) as app:
        app.wait("start guard cleared")
        sleep(0.5)
        bar = (90, 578, 200, 18)
        hint = v.pixels(bar)
        v.key("F9")
        app.wait("message Opening an empty window")
        wait_for(lambda: "message New project: " in app.text(), "no new window")
        app.wait("message gone", timeout=11, count=1)
        display.wait_window(v, "untitled - STC")
        sleep(0.2)
        v.key(CTRL, "q")
        display.wait_window(v, "a.txt")
        wait_for(lambda: v.pixels(bar) == hint, "the message is still there", 4)
        leave = app.process
        v.key(CTRL, "q")
        assert leave.wait(timeout=10) == 0
    print("messages: that of New Project goes too")


def sidebar_and_menu(v, home):
    """The side bar's toggle and side are remembered; the buttons at the bottom left and F10 work."""
    configure(home)
    (home / "a.py").write_text("print('a')\n")
    with start(v, home, [home / "a.py"], "a.py", fresh=True) as app:
        v.key(CTRL, "k")
        v.key(CTRL, "b")
        app.wait("sidebar hidden")
        v.key(CTRL, "k")
        v.key(CTRL, "b")
        app.wait("sidebar shown", count=2)
        width, height = geometry(v, "a.py")
        corner = v.pixels((width - 28, height - 23, 28, 20))
        command(v, "side bar on the right")
        app.wait("sidebar side=right")
        sleep(0.3)
        # Its button went to the right with it, and works there.
        right = v.pixels((width - 28, height - 23, 20, 20))
        v.click(width - 18, height - 13)
        app.wait("sidebar hidden", count=2)
        v.move(400, 300)
        wait_for(lambda: v.pixels((width - 28, height - 23, 20, 20)) != right, "the button is not on the right")
        command(v, "side bar on the left")
        app.wait("sidebar shown", count=3)
        sleep(0.3)
        wait_for(lambda: v.pixels((width - 28, height - 23, 28, 20)) == corner, "the button is still on the right")
        command(v, "toggle minimap")
        app.wait("minimap hidden group=0")
        # The menu button at the bottom left, right of the one for the side bar.
        width, height = geometry(v, "a.py")
        v.click(48, height - 13)
        app.wait("main menu")
        v.key("Escape")
        sleep(0.2)
        # The button before it hides the side bar and shows it again.
        shown = v.pixels((8, height - 23, 20, 20))
        v.click(17, height - 13)
        app.wait("sidebar hidden", count=3)
        v.move(400, 300)
        wait_for(lambda: v.pixels((8, height - 23, 20, 20)) != shown, "the button looks the same")
        v.click(17, height - 13)
        app.wait("sidebar shown", count=4)
        command(v, "side bar on the right")
        app.wait("sidebar side=right", count=2)
        # F10 opens the menu; the View menu's first item toggles the side bar.
        v.key("F10")
        app.wait("main menu", count=2)
        sleep(0.3)
        for _ in range(5):
            v.key("Down")
            sleep(0.05)
        v.key("Right")
        sleep(0.3)
        v.key("Return")
        app.wait("sidebar hidden", count=4)
        # The last menu has the settings and the keys.
        sleep(0.4)  # The menu before goes after its command has run.
        v.key("F10")
        app.wait("main menu", count=3)
        sleep(0.3)
        for key in ("Up", "Up", "Right"):
            v.key(key)
            sleep(0.2)
        v.key("Down")
        v.key("Return")
        focus(v, "settings-user.ini")
        v.key(CTRL, "w")
        sleep(0.5)
        focus(v, "a.py")
        v.key(CTRL, "q")
        app.process.wait(timeout=10)
    with start(v, home, title="STC") as app:
        sleep(1)
        text = app.text()
        assert "sidebar shown" not in text, text
        assert re.search(r"minimap group=0 \S+ at", text) is None, text
        command(v, "toggle side bar")
        app.wait("sidebar side=right")
    print("sidebar_and_menu: toggles, side, menu button, side bar button and F10; restored after a restart")


def overview_row(v, x, y, width=100):
    """One pixel row of the screen as (r, g, b) tuples."""
    data = v.pixels((x, y, width, 1))
    return [(data[i + 2], data[i + 1], data[i]) for i in range(0, len(data), 4)]


TEAL, GOLD = (0x5F, 0xB4, 0xB4), (0xFA, 0xC7, 0x61)  # The matches of a search, and those selected.


def near(colour, target, slack=40):
    return all(abs(a - b) <= slack for a, b in zip(colour, target))


def marks(v, home):
    """The minimap shows the selection, find highlights and diagnostics."""
    python_settings(home, type_checker="pyright", pyright_command=FAKE, ruff="false")
    # 120 lines, so the overview does not scroll and line n is at row 3n.
    lines = [f"value_{i} = compute({i})  # {'TODO' if i % 7 == 5 else 'note'}" for i in range(120)]
    (home / "m.py").write_text("\n".join(lines) + "\n")
    selection, amber = (0x6F, 0x8A, 0xA3), (0xF9, 0xAE, 0x58)
    with start(v, home, [home / "m.py"], "m.py", fresh=True) as app:
        app.wait("diagnostics m.py server=0", timeout=10)
        app.wait("minimap group=0 m.py at")
        x, y = map(int, re.findall(r"minimap group=0 m\.py at x=(\d+) y=(\d+)", app.text())[-1])
        sleep(0.5)
        # Warnings mark their lines at the left edge: line 5 has a TODO, line 6 none.
        wait_for(lambda: any(near(c, amber, 12) for c in overview_row(v, x, y + 5 * 3 + 1, 6)),
                 lambda: f"no warning mark on line 5: {overview_row(v, x, y + 5 * 3 + 1, 6)}")
        assert not any(near(c, amber, 12) for c in overview_row(v, x, y + 6 * 3 + 1, 6))
        # The selection fills the gaps between its lines' bars, under the shade of the visible lines.
        gap = y + 4 * 3 + 2
        assert not any(near(c, selection, 14) for c in overview_row(v, x, gap))
        for _ in range(3):
            v.key("Down")
        for _ in range(4):
            v.key(SHIFT, "Down")
        app.wait("minimap selection group=0 lines=3-7")
        wait_for(lambda: any(near(c, selection, 14) for c in overview_row(v, x, gap)), "selection not drawn")
        v.key("Down")
        app.wait("minimap selection group=0 lines=-1--1")
        wait_for(lambda: not any(near(c, selection, 14) for c in overview_row(v, x, gap)), "selection not cleared")
        # Find highlights cover "compute(1" on lines 1 and 10 to 19, not on line 2. Line 13 has no warning.
        v.key(CTRL, "f")
        sleep(0.3)
        type_text(v, "compute(1")
        found = lambda n: sum(near(c, TEAL, 25) for c in overview_row(v, x + 6, y + n * 3))  # noqa: E731
        wait_for(lambda: found(13) >= 6, lambda: f"no highlight on line 13: {overview_row(v, x + 6, y + 39)}")
        assert found(1) >= 6 and found(2) < 3, (found(1), found(2))
        v.key("Escape")
        wait_for(lambda: found(13) < 3, "highlight not cleared")
    print("marks: selection, find highlights and warnings drawn and cleared")


def count_follows(v, home):
    """The find bar is about the tab or pane in front, and a search typed there begins at its caret."""
    (home / "a.txt").write_text("foo one\nfoo two\nbar\n")
    (home / "b.txt").write_text("bar\nfoo\nbar foo\nfoo\nx\n")
    (home / "c.txt").write_text("nothing\n")
    with start(v, home, [home / n for n in ("c.txt", "b.txt", "a.txt")], "a.txt", fresh=True) as app:
        v.key(CTRL, "Home")
        v.key(CTRL, "f")
        sleep(0.3)
        type_text(v, "foo")
        app.wait("find 1 of 2 matches")
        v.key("Return")
        app.wait("find 2 of 2 matches")

        def says(n, name, text):
            at = len(app.text())
            v.key(ALT, n)
            display.wait_window(v, name)
            wait_for(lambda: f"find {text} at=" in app.text()[at:], lambda: f"no {text!r} in:\n{app.text()[at:]}")

        says("2", "b.txt", "3 matches")
        says("1", "c.txt", "No matches")
        says("3", "a.txt", "2 of 2 matches")
        # Without the bar nothing is looked for.
        v.key("Escape")
        says_before = app.text().count("\nfind ")
        v.key(ALT, "2")
        display.wait_window(v, "b.txt")
        sleep(0.4)
        assert app.text().count("\nfind ") == says_before, app.text()[-600:]
        # From the caret of this file on.
        v.key(CTRL, "End")
        v.key("Up")
        v.key("Up")
        v.key(CTRL, "f")
        sleep(0.3)
        v.key(CTRL, "a")
        type_text(v, "foo")
        app.wait("find 3 of 3 matches")
    print("count_follows: the number of matches is that of the tab in front")


def bar_buttons(v, home):
    """The buttons of the bar at the bottom react over its whole height and up to the edge of the window."""
    configure(home)
    (home / "a.txt").write_text("x\n")
    with start(v, home, [home / "a.txt"], "a.txt", fresh=True) as app:
        app.wait("menus filled")
        width, height = geometry(v, "a.txt")
        for n, (x, up) in enumerate(((48, 26), (48, 1), (34, 14), (62, 1)), 1):
            v.click(x, height - up)
            app.wait("main menu", count=n)
            sleep(0.2)
            v.key("Escape")
            sleep(0.2)
        v.click(0, height - 1)
        app.wait("sidebar hidden")
        v.click(31, height - 26)
        app.wait("sidebar shown", count=2)
        command(v, "side bar on the right")
        app.wait("sidebar side=right")
        sleep(0.3)
        v.click(width - 1, height - 1)
        app.wait("sidebar hidden", count=2)
        v.click(0, height - 1)
        app.wait("main menu", count=5)
        sleep(0.2)
        v.key("Escape")
    print("bar_buttons: the whole height and the corners of the window react")


def steady_bar(v, home):
    """The find bar stays as it is when the tab changes, but for the count, which goes from one to the other at once."""
    (home / "a.txt").write_text("foo one\n" * 30)
    (home / "b.txt").write_text("nothing\n")
    with start(v, home, [home / "b.txt", home / "a.txt"], "a.txt", fresh=True) as app:
        v.key(CTRL, "Home")
        v.key(CTRL, "f")
        sleep(0.3)
        type_text(v, "foo")
        app.wait("find 1 of 30 matches")
        sleep(0.3)
        width, height = geometry(v, "a.txt")
        y = height - 27 - 21
        # From the end of the field, and after the count.
        edge, count, buttons = (width - 423, y, 72, 1), (width - 351, y - 8, 150, 16), (width - 193, y, 193, 1)
        sides, counts = set(), []
        for key in "12121":
            v.key(ALT, key)
            until = time.monotonic() + 0.35
            while time.monotonic() < until:
                sides.add((v.pixels(edge), v.pixels(buttons)))
                now = v.pixels(count)
                if not counts or counts[-1] != now:
                    counts.append(now)
        assert len(sides) == 1, f"the bar moved: {len(sides)} states"
        assert len(counts) in (5, 6) and len(set(counts)) == 2, f"the count went through {len(counts)} states, {len(set(counts))} of them different"
    print("steady_bar: only the count changes with the tab, once")


def search_history(v, home):
    """Up and Down go through the last searches, the arrow lists them, both bars share them, and they come back."""
    (home / "a.txt").write_text("one two three\n")
    kept = home / ".local/state/stc/searches.ini"
    with start(v, home, [home / "a.txt"], "a.txt", fresh=True) as app:
        def shows(*texts):
            wait_for(lambda: re.findall(r"^searched \[(.*)\]$", app.text(), re.M)[-len(texts):] == list(texts),
                     lambda: f"{re.findall('searched .*', app.text())}, not {texts}")

        v.key(CTRL, "f")
        sleep(0.3)
        for word in ("one", "two", "three", "two"):
            v.key(CTRL, "a")
            type_text(v, word)
            v.key("Return")
        v.key(CTRL, "a")
        type_text(v, "typed")
        for _ in range(5):  # It stays at the oldest, and goes back to what was typed.
            v.key("Up")
        shows("two", "three", "one")
        for _ in range(4):
            v.key("Down")
        shows("one", "three", "two", "typed")
        # It searches while one types, so a text is kept once the typing rests, and a longer one takes its place.
        v.key(CTRL, "a")
        type_text(v, "thr")
        wait_for(lambda: "find=thr;" in kept.read_text(), lambda: kept.read_text())
        type_text(v, "ee ")
        wait_for(lambda: "find=three ;two;" in kept.read_text(), lambda: kept.read_text())
        v.key(CTRL, "a")
        type_text(v, "typed")
        # The bar remembers what was typed also without Enter.
        v.key("Escape")
        v.key(CTRL, "h")
        sleep(0.3)
        v.key(CTRL, "a")
        type_text(v, "one")
        v.key("Tab")
        type_text(v, "1")
        v.key(CTRL, ALT, "Return")
        app.wait("message Replaced 1")
        assert kept.read_text().split() == ["[searches]", "find=one;typed;three", ";two;three;", "replace=1;"], kept.read_text()
        assert oct(kept.stat().st_mode & 0o777) == "0o600"
        # The arrow in the field lists them: the third one.
        width, height = geometry(v, "a.txt")
        v.click(width - 378, height - 27 - 21 - 34)
        app.wait("searched menu items=5")
        sleep(0.3)
        for _ in range(3):
            v.key("Down")
        v.key("Return")
        shows("three ")
        v.key("Escape")
        # The × closes either bar.
        v.key(CTRL, "f")
        sleep(0.3)
        v.click(width - 19, height - 27 - 21)
        sleep(0.2)
        type_text(v, "y")
        app.wait("edit us=")
        v.key(CTRL, "z")
        v.key(CTRL, SHIFT, "f")
        sleep(0.3)
        v.click(width - 19, height - 27 - 21 - 66)
        sleep(0.2)
        edits = app.text().count("edit us=")
        type_text(v, "y")
        app.wait("edit us=", count=edits + 1)
        v.key(CTRL, "z")
        # Find in Files has the same ones.
        v.key(CTRL, SHIFT, "f")
        sleep(0.3)
        v.key(CTRL, "a")
        v.key("BackSpace")
        v.key("Up")
        shows("three ")
        v.key("Up")
        shows("three ", "one")
        v.key("Escape")
        app.save()
        v.key(CTRL, "q")
        app.process.wait(timeout=10)
    with start(v, home, [home / "a.txt"], "a.txt") as app:
        v.key(CTRL, "f")
        sleep(0.3)
        v.key("Up")
        v.key("Up")
        wait_for(lambda: re.findall(r"^searched \[(.*)\]$", app.text(), re.M) == ["three ", "one"], lambda: app.text()[-800:])
        # Cleared on request.
        width, height = geometry(v, "a.txt")
        v.click(width - 378, height - 27 - 21)
        app.wait("searched menu items=5")
        sleep(0.3)
        v.key("Up")
        v.key("Return")
        wait_for(lambda: "find=" not in kept.read_text() and "replace=1" in kept.read_text(), lambda: kept.read_text())
    print("search_history: by key and by menu, in both bars, across restarts, and cleared")


def find_leftovers(v, home):
    """Closing the find bar clears the tabs left while it searched, and a wrong pattern replaces nothing and says so."""
    for name in ("a.py", "b.py"):
        (home / name).write_text("\n".join(f"value_{i} = compute({i})" for i in range(60)) + "\n")
    with start(v, home, [home / "a.py", home / "b.py"], "b.py", fresh=True) as app:
        app.wait("minimap group=0 b.py at")
        x, y = map(int, re.findall(r"minimap group=0 b\.py at x=(\d+) y=(\d+)", app.text())[-1])
        found = lambda: sum(near(c, TEAL, 25) for c in overview_row(v, x + 6, y + 13 * 3)) >= 6  # noqa: E731
        v.key(CTRL, "f")
        sleep(0.3)
        type_text(v, "compute(1")
        wait_for(found, "no highlight in b.py")
        v.key(ALT, "1")
        display.wait_window(v, "a.py")
        app.wait("find 11 matches", count=1)
        wait_for(found, "no highlight in a.py")
        v.key(CTRL, "f")
        sleep(0.3)
        v.key("Escape")
        wait_for(lambda: not found(), "a.py kept its highlights")
        v.key(ALT, "2")
        display.wait_window(v, "b.py")
        sleep(0.4)
        assert not found(), "b.py kept its highlights"
        v.key(CTRL, "f")
        sleep(0.3)
        v.key(CTRL, "a")
        type_text(v, "compute(")
        for _ in range(2):  # To the button for regular expressions.
            v.key(SHIFT, "Tab")
        v.key("space")
        sleep(0.2)
        for _ in range(2):
            v.key("Tab")
        v.key(CTRL, ALT, "Return")
        app.wait("message The pattern to find is not valid: missing closing parenthesis, after character 8.")
        v.key("Escape")
        sleep(0.2)
        assert app.clipboard().decode() == (home / "b.py").read_text()
    print("find_leftovers: no highlights stay behind, and a wrong pattern changes nothing")


@contextmanager
def regex_bar(v, home):
    """STC with a file and the find bar set to regular expressions: the app, a way to fill it in, and one to replace."""
    file = home / "a.txt"
    file.write_text("start\n")

    def paste(text):
        put(v, text)
        v.key(CTRL, "a")
        v.key(CTRL, "v")
        sleep(0.1)

    def fill(text, find, becomes=None):
        v.key("Escape")
        paste("")  # So that the caret's place tells when the text has come.
        app.wait_new(r"^bottom .* 0 Chars \| Ln 1, Col 1$")
        paste(text)
        app.wait_new(rf"^bottom .* {len(text)} Chars ")
        v.key(CTRL, "Home")
        v.key(CTRL, "h" if becomes is not None else "f")
        sleep(0.2)
        app.seen = len(app.text())
        paste(find)
        app.wait_new(r"^find ")
        if becomes is not None:
            v.key("Tab")
            paste(becomes)

    def replaced(text, find, becomes, one=0):
        fill(text, find, becomes)
        count = app.text().count("\nmessage ")
        if one:
            app.settle()
        for _ in range(one):
            v.key("Return")
        if not one:
            v.key(CTRL, ALT, "Return")
            app.wait("\nmessage ", count=count + 1)
        app.settle()
        v.key("Escape")
        app.settle()
        return app.clipboard().decode()

    with start(v, home, [file], "a.txt", fresh=True) as app:
        app.seen = 0

        def wait_new(line):
            """A line that the last wait_new has not seen."""
            wait_for(lambda: re.search(line, app.text()[app.seen:], re.M), lambda: f"no {line}: {app.text()[-1500:]}", 15)
            app.seen = len(app.text())

        app.wait_new = wait_new
        v.key(CTRL, "f")
        sleep(0.3)
        for _ in range(2):  # To the button for regular expressions.
            v.key(SHIFT, "Tab")
        v.key("space")
        sleep(0.1)
        yield app, fill, replaced


def expressions(v, home):
    """Regular expressions in the find bar: long lines, what is replaced, steps, and patterns without an end."""
    with regex_bar(v, home) as (app, fill, replaced):
        for text, find, becomes, want in (
            ("    a\n  b\n", "^  ", "", "  a\nb\n"),  # One time in each line.
            ("foobar foo\n", "foo(?=bar)", "X", "Xbar foo\n"),
            ("a=b\nc=d\n", r"(\w+)=(\w+)", r"\2=\1", "b=a\nd=c\n"),
            ("a\nb\nc\n", r"a\nb", "Z", "Z\nc\n"),
            ("a\n\nb", "^", "> ", "> a\n> \n> b"),
            ("a\nb", "$", ";", "a;\nb;"),
            ("one ñu\n", r"\b(\w)", r"\U\1", "One Ñu\n"),
            ("foo\n", "foo", r"\\section{\0}", "\\section{foo}\n"),
        ):
            got = replaced(text, find, becomes)
            assert got == want, (find, becomes, got, want)
        # One undo takes all of it back.
        v.key(CTRL, "z")
        assert app.clipboard().decode() == "foo\n"
        # What is not valid changes nothing.
        assert replaced("foo\n", "foo", r"\section") == "foo\n"
        app.wait("message Replacement: unknown backslash sequence.")
        assert replaced("foo\n", "foo", r"\1") == "foo\n"
        app.wait("message Replacement: the pattern has no group 1.")
        # One at a time: the first Enter finds, and what follows a match still counts.
        got = replaced("x foobar foobar foo\n", "foo(?=bar)", "Y", one=2)
        assert got == "x Ybar Ybar foo\n", got
        # Enter goes on from an empty match, and back.
        fill("a\n\nb\n\nc", "^$")
        app.wait("find 1 of 2 matches")
        v.key("Return")
        app.wait("find 2 of 2 matches")
        v.key("Return")
        app.wait("find 1 of 2 matches", count=2)
        v.key(SHIFT, "Return")
        app.wait("find 2 of 2 matches", count=2)
        # Lines that ended the program.
        long = "a" * 1000000
        for find, says in ((".+", "find 1 of 1 match"), (r"(?:\w|b)+c", "find none: "), (r"(a|b)*[0-9]", "find none: Pattern too slow"),
                           (r".+a++[0-9]", "find none: Pattern too slow")):
            count = app.text().count(says)
            began = time.monotonic()
            fill(long, find)
            app.wait(says, 15, count=count + 1)
            assert time.monotonic() - began < 8, find
        fill(long, r"(a|b)*[0-9]", "x")
        v.key(CTRL, ALT, "Return")
        app.wait("message Nothing was replaced: the pattern is too slow in this text.", 15)
        v.key("Escape")
        assert app.clipboard().decode() == long
        assert app.process.poll() is None
    print("expressions: long lines, replacements, empty matches, and slow patterns are given up")


def counted(v, home):
    """The matches counted, visited, replaced and selected are the same ones, and nothing unreadable is written."""
    with regex_bar(v, home) as (app, fill, replaced):
        def all_of(text, find, becomes, want, count):
            seen = len(app.text())
            got = replaced(text, find, becomes)
            new = app.text()[seen:]
            assert got == want, (find, got, want)
            found = re.findall(r"^find .*", new, re.M)
            assert any(f" of {count} match" in line for line in found), (find, found)
            assert f"message Replaced {count} match" in new, (find, re.findall(r"^message .*", new, re.M))

        all_of("foo bar\nfoo baz\n", "^|foo", "X", "XX bar\nXX baz\n", 4)
        all_of("a abb c", ".*?", "-", "-" * 15, 15)
        # A line break before the match is part of what finds it.
        got = replaced("abc\ndef\n", r"abc\n\Kdef", "X", one=1)
        assert got == "abc\nX\n", got
        got = replaced("aa\naa\n", r"a\Ka", "X", one=2)
        assert got == "aX\naX\n", got
        # One at a time comes to the same as all at once, also where a group
        # depends on what is before the match, or where an empty one comes first.
        for text, find, becomes, times, want in (
            ("name=123", r"(\w+)=\K\d+|\d+", r"\1", 1, "name=name"),
            ("name=123", r"(\w+)=\K\d+|\d+", "X", 1, "name=X"),
            ("foobar bar", r"(foo)\Kbar|bar", r"<\1>", 2, "foo<foo> <>"),
            ("foo\nbar\nbar", r"(foo)\n\Kbar|bar", r"<\1>", 2, "foo\n<foo>\n<>"),
            ("foo bar\nfoo baz", "^|foo", "X", 4, "XX bar\nXX baz"),
            ("foo bar\nfoo baz", "(?=foo)|foo", "X", 4, "XX bar\nXX baz"),
            ("a abb c", ".*?", "-", 15, "-" * 15),
            ("aab", "a*", "-", 3, "--b-"),
        ):
            for one in (0, times):
                got = replaced(text, find, becomes, one=one)
                assert got == want, (find, becomes, one, got, want)
        # A match that Enter chose, that the caret came to by itself, and one found backwards.
        for keys in ([], [(SHIFT, "Return"), ("Return",)], [("Return",)] * 2):
            fill("name=123 x=7", r"(\w+)=\K\d+|\d+", r"\1")
            v.key(SHIFT, "Tab")
            for chord in keys:
                v.key(*chord)
            sleep(0.1)
            v.key("Tab")
            v.key("Return")
            sleep(0.1)
            v.key("Escape")
            assert app.clipboard().decode() == "name=name x=7", keys
        fill("name=123 x=7", r"(\w+)=\K\d+|\d+", r"\1")
        v.key("Escape")
        v.key(CTRL, "End")
        v.key(SHIFT, "Left")  # Selected by hand.
        v.key(CTRL, "h")
        sleep(0.2)
        # Alt+Enter says what it leaves out.
        for text, find, says in (("foo bar\nfoo baz", "^|foo", "message 2 selections · 2 empty matches left out"),
                                 ("foo bar", "^", "message Nothing to select: 1 empty match left out."), ("foo bar", "foo", "message 1 selection\n")):
            fill(text, find)
            v.key(ALT, "Return")
            app.wait(says)
        # A pattern that gets stuck on the way selects nothing, and not only what came before.
        for letters, says in ((8, "message 2 selections\n"), (180000, "message Nothing was selected: the pattern is too slow in this text.")):
            fill("123\n" + "a" * letters + "\n456", "(a|b)*[0-9]+")
            v.key(ALT, "Return")
            app.wait(says, 15)
        # Enter visits an empty match and the one that starts there.
        fill("foo bar\nfoo baz", "^|foo")
        app.wait("find 1 of 4 matches")
        for n in (2, 3, 4, 1):
            app.seen = len(app.text())
            v.key("Return")
            app.wait_new(rf"^find {n} of 4 matches")
        for n in (4, 3, 2, 1):
            app.seen = len(app.text())
            v.key(SHIFT, "Return")
            app.wait_new(rf"^find {n} of 4 matches")
        # A file with this letter in it would not open again.
        for find, becomes in (("foo", r"a\x00b"), ("foo", r"\x{0}"), ("foo", r"\000"), ("(f)oo", r"\x00")):
            before = app.text().count("message Replacement: ")
            for one in (0, 2):
                assert replaced("before foo after\n", find, becomes, one=one) == "before foo after\n", becomes
            assert app.text().count("message Replacement: ") >= before + 2, becomes
        assert replaced("before foo after\n", "foo", r"a\tb") == "before a\tb after\n"
    print("counted: what is counted is what Enter visits and Replace All changes")


def many_carets(v, home):
    """STC asks before it makes more than 20,000 carets, and a key at so many is not slow."""
    configure(home)
    file = home / "many.txt"
    file.write_text("a b c d\n" * 21000)
    with start(v, home, [file], "many.txt", fresh=True) as app:
        app.wait("menus filled")
        v.key(CTRL, "f")
        sleep(0.2)
        type_text(v, "a")
        app.wait("find 1 of ")  # On a slow computer not all are counted.
        v.key(ALT, "Return")
        app.wait("dialog Edit in 21,000 places at once?")
        sleep(0.2)
        v.key("Escape")
        app.wait("answer 0")
        sleep(0.2)
        assert "message 21000 selections" not in app.text()
        v.key("Escape")
        # Alt+F3 and Split into Lines ask too, and go on when told to.
        v.key(CTRL, "Home")
        v.key(ALT, "F3")
        app.wait("dialog Edit in 21,000 places at once?", count=2)
        sleep(0.2)
        v.key("Escape")
        app.wait("answer 0", count=2)
        sleep(0.2)
        v.key(CTRL, "a")
        v.key(CTRL, SHIFT, "l")
        app.wait("dialog Edit in 21,000 places at once?", count=3)
        sleep(0.2)
        v.key(ALT, "e")
        sleep(1.5)
        def key(*keys):
            before = app.text().count("edit us=")
            begin = clock()
            v.key(*keys)
            wait_for(lambda: app.text().count("edit us=") > before, "no edit", 30)
            return clock() - begin

        taken = [key("x"), key("y"), key("BackSpace")]
        assert max(taken) < (12 if "asan" in str(APP) else 2), taken  # It was 2 to 5 s.
        app.save()
        assert file.read_text() == "x\n" * 21000, file.read_text()[-40:]
        for _ in range(4):
            v.key(CTRL, "z")
        app.save()
        assert file.read_text() == "a b c d\n" * 21000, file.read_text()[-40:]
        # Alt+F3 accepted. The text stays where it is.
        v.key(CTRL, "Home")
        v.key(SHIFT, "Right")
        sleep(0.3)
        shown = v.pixels((326, 100, 300, 300))
        v.key(ALT, "F3")
        app.wait("dialog Edit in 21,000 places at once?", count=4)
        sleep(0.2)
        many = app.text().count("| 21000 selections")
        begin = clock()
        v.key(ALT, "e")
        app.wait("| 21000 selections", 30, many + 1)
        taken = clock() - begin
        assert taken < (12 if "asan" in str(APP) else 1.5), taken  # It was 4 to 6 s.
        v.key("Escape")  # Leaves the word that was selected first.
        wait_for(lambda: v.pixels((326, 100, 300, 300)) == shown, "the text moved")
        v.key(ALT, "F3")
        app.wait("dialog Edit in 21,000 places at once?", count=5)
        sleep(0.2)
        v.key(ALT, "e")
        sleep(0.5)
        key("x")
        app.save()
        assert file.read_text() == "x b c d\n" * 21000, file.read_text()[-40:]
        v.key(CTRL, "z")
        app.save()
        assert file.read_text() == "a b c d\n" * 21000, file.read_text()[-40:]
    print("many_carets: STC asks before it makes thousands")


def counted_places(v, home):
    """STC asks about the places there will be, which are those of the last selection only."""
    configure(home)
    file = home / "both.txt"
    for cats, asked in ((20001, "Edit in 20,001 places at once?"), (50001, "50,001 places are too many")):
        file.write_text("dog\n" * 100 + "cat\n" * cats)
        with start(v, home, [file], "both.txt", fresh=True) as app:
            app.wait("menus filled")
            v.key(CTRL, "g")
            sleep(0.2)
            type_text(v, "102")
            v.key("Return")
            sleep(0.3)
            v.key("Home")
            v.key(CTRL, SHIFT, "Home")
            v.key(CTRL, SHIFT, "l")  # All dogs and one cat, which is the last.
            app.wait("| 101 selections")
            v.key(ALT, "F3")
            app.wait(f"dialog {asked}")
            assert app.text().count("dialog ") == 1, re.findall("dialog.*", app.text())
            sleep(0.2)
            v.key("Escape")  # Nothing changes.
            sleep(0.3)
            assert re.findall(r"\| (\d+) selections", app.text())[-1] == "101"
            if cats < 50000:
                v.key(ALT, "F3")
                app.wait(f"dialog {asked}", count=2)
                sleep(0.2)
                v.key(ALT, "e")
                app.wait("| 20001 selections")
    print("counted_places: 20,001 are asked about, and 50,001 refused")


def dense_carets(v, home):
    """Matches that touch, and thousands in one line, cost no more than others."""
    configure(home)
    file = home / "dense.txt"
    slow = 12 if "asan" in str(APP) else 1

    def pairs(count, at):
        rows = ["a b c d\n"] * count
        rows[at:at + 2] = ["aa  c d\n", "  b c d\n"]
        return "".join(rows)

    # They took 1.7 s, 1.7 s, and 2 s for a key.
    for name, text, count in (("pair at the start", pairs(20000, 0), 20000), ("pair at the end", pairs(20000, 19998), 20000),
                              ("one line", "a," * 6000, 6000), ("é in one line", "aé🙂," * 4000, 4000)):
        file.write_text(text)
        with start(v, home, [file], "dense.txt", fresh=True) as app:
            app.wait("menus filled")
            v.key(CTRL, "f")
            sleep(0.2)
            type_text(v, "a")
            app.wait("find 1 of ")
            begin = clock()
            v.key(ALT, "Return")
            app.wait(f"message {count} selections", 30)
            taken = [clock() - begin]
            sleep(0.5)
            for key in ("x", "y", "BackSpace"):
                before = app.text().count("edit us=")
                begin = clock()
                v.key(key)
                wait_for(lambda: app.text().count("edit us=") > before, "no edit", 40)
                taken.append(clock() - begin)
            print(f"  {name}:", *(f"{t:.2f}" for t in taken))
            assert max(taken) < slow, (name, taken)
            app.save()
            assert file.read_text() == text.replace("a", "x"), name
            for _ in range(4):
                v.key(CTRL, "z")
            app.save()
            assert file.read_text() == text, name
    print("dense_carets: touching matches and long lines are as fast")


def carry(v, points, start):
    """Drags with the first button along the points and drops at the last."""
    v.move(*start)
    display.button(v.d, 1, 1, 0)
    display.sync(v.d, 0)
    sleep(0.1)
    x0, y0 = start
    for x, y in points:
        for i in range(1, 21):
            v.move(x0 + (x - x0) * i // 20, y0 + (y - y0) * i // 20)
            sleep(0.02)
        x0, y0 = x, y
    sleep(0.2)
    display.button(v.d, 1, 0, 0)
    display.sync(v.d, 0)


def file_drop(v, home):
    """Files dropped from a file manager open in the pane they are dropped on; a folder joins the project."""
    configure(home)
    proj = home / "proj"
    proj.mkdir()
    (home / "other").mkdir()
    for name in ("a.py", "b.py", "c.py"):
        (proj / name).write_text(f"name = '{name}'\n")
    (home / "far away.tex").write_text("far\n")  # Its URI has an escape.
    with start(v, home, [proj, proj / "b.py", proj / "a.py"], "a.py (proj)", fresh=True) as app:
        app.wait("minimap group=0 a.py at")
        v.key(CTRL, "k")
        v.key(CTRL, "Right")
        app.wait("minimap hidden group=1 narrow")
        sleep(0.4)
        width, _ = geometry(v, "STC")
        spot = (1200, 720)
        assert width < spot[0] - 20, width
        log = home / "source"

        def dropped(files, *points):
            count = app.text().count("files dropped")
            with log.open("w") as out:
                source = sp.Popen([sys.executable, Path(__file__).with_name("dragsource.py"), "1180", "700", *files],
                                  env=v.env, stdout=out)
                try:
                    wait_for(lambda: "ready" in log.read_text(), "no drag source", 10)
                    sleep(0.5)
                    carry(v, points, spot)
                    app.wait("files dropped", count=count + 1)
                    wait_for(lambda: "ended" in log.read_text(), "the drag did not end")
                finally:
                    source.terminate()
                    source.wait()
            # A move would let the file manager delete the files.
            assert "delete asked" not in log.read_text() and "'copy'" in log.read_text(), log.read_text()
            return re.findall(r"files dropped group=(\d+) opened=(\d+) folder=(.*)", app.text())[-1]

        # On the left pane's text while the right one has the focus.
        assert dropped([home / "far away.tex", proj / "c.py"], (330, 300)) == ("0", "2", "")
        display.wait_window(v, "c.py (proj)")
        assert app.clipboard() == b"name = 'c.py'\n", app.clipboard()
        # On the right pane, a file that is open in the left one.
        assert dropped([proj / "b.py"], (width - 200, 300)) == ("1", "1", "")
        display.wait_window(v, "b.py (proj)")
        assert app.clipboard() == b"name = 'b.py'\n", app.clipboard()
        # On the left tab bar.
        assert dropped([proj / "a.py"], (330, 300), (300, 45)) == ("0", "1", "")
        display.wait_window(v, "a.py (proj)")
        # A folder.
        assert dropped([home / "other"], (330, 300)) == ("0", "0", str(home / "other"))
        app.wait(f"folder added {home / 'other'}")
    for name in ("a.py", "b.py", "c.py"):
        assert (proj / name).read_text() == f"name = '{name}'\n"
    print("file_drop: files open on the text and the bar of either pane, folders join the project; nothing moved or typed")


def scroll_end(v, home):
    """The horizontal bar ends at the widest line, keeps its place, and goes with that line."""
    configure(home)
    (home / "a.py").write_text("a = 1\n" * 8 + "b = '" + "x" * 200 + "#" * 30 + "\n" + "c = 2\n" * 8)
    (home / "z.py").write_text("z = 1\n" * 17)
    with start(v, home, [home / "z.py", home / "a.py"], "a.py", fresh=True) as app:
        app.wait("minimap group=0 a.py at")
        app.wait("hscroll group=0 shown")
        app.wait("widest line 9 columns=235")
        right, top = map(int, re.findall(r"minimap group=0 a\.py at x=(\d+) y=(\d+)", app.text())[-1])
        row = top + 8 * ROW + 12
        text = (330, top, right - 332, 17 * ROW)
        v.move(500, row)
        sleep(0.3)
        plain = v.pixels(text)

        def wheel(which, count):
            for _ in range(count):
                v.click(500, row, which=which)
                sleep(0.01)
            sleep(0.3)
            return v.pixels(text)

        end = wheel(7, 60)
        assert end != plain, "the wheel does not scroll"
        assert wheel(7, 40) == end, "it scrolls past the widest line"
        # The end of the line is just left of the overview: nothing hidden, no empty space.
        ink = [x for y in range(-7, 8) for x, c in enumerate(overview_row(v, right - 200, row + y, 198)) if luminance(c) > 110]
        assert 198 - 40 < max(ink) < 196, max(ink)
        # The place is kept by a tab switch and by a restart.
        v.key(CTRL, "Prior")
        display.wait_window(v, "z.py")
        sleep(0.3)
        v.key(CTRL, "Next")
        display.wait_window(v, "a.py")
        v.move(500, row)
        sleep(0.5)
        assert v.pixels(text) == end, "a tab switch lost the place"
        v.key(CTRL, "q")
        app.process.wait(timeout=10)
    with start(v, home, title="a.py") as app:
        app.wait("widest line 9 columns=235")
        app.wait("minimap group=0 a.py at")
        v.move(500, row)
        sleep(0.8)
        assert v.pixels(text) == end, "a restart lost the place"
        assert "hscroll group=0 hidden" not in app.text(), app.text()
        v.click(500, row)
        v.key("End")
        v.key(CTRL, SHIFT, "k")  # Deletes the line.
        app.wait("hscroll group=0 hidden")
        v.move(500, row)
        sleep(0.3)
        assert overview_row(v, 320, top + 12, 60) != overview_row(v, 320, top + 17 * ROW + 60, 60), "the text is still scrolled away"
    print("scroll_end: stops at the widest line, kept by a tab switch and a restart, gone with the line")


def word_marks(v, home):
    """A double click marks the word's occurrences in the text and the minimap; a search goes first."""
    configure(home)
    lines = [f"other_{i} = {i}" for i in range(100)]
    for i in (2, 20, 60):
        lines[i] = "value = value + 1"
    lines[40] = "values = revalue"  # Not the word.
    (home / "w.py").write_text("\n".join(lines) + "\n")
    word = (0xF2, 0xF5, 0xF9)
    with start(v, home, [home / "w.py"], "w.py", fresh=True) as app:
        app.wait("minimap group=0 w.py at")
        app.wait("italics on")
        sleep(0.4)
        x, y = map(int, re.findall(r"minimap group=0 w\.py at x=(\d+) y=(\d+)", app.text())[-1])
        row = y + 2 * ROW + 12
        count = lambda n, colour: sum(near(c, colour, 25 if colour == TEAL else 14) for c in overview_row(v, x + 4, y + n * 3))  # noqa: E731
        second = (326 + 8 * 9 - 1, y + 20 * ROW + 3, 45, 18)  # The second "value" of line 21.
        before = v.pixels(second)
        assert count(60, word) == 0
        v.click(330, row)
        v.click(330, row)
        app.wait("word marks value: 6")
        wait_for(lambda: count(60, word) >= 8, lambda: f"not in the minimap: {overview_row(v, x + 4, y + 180)}")
        assert count(40, word) == 0, "part of a longer word is marked"
        assert v.pixels(second) != before, "not in the text"
        # The search shows its own matches instead, and the word's return after it.
        v.key(CTRL, "f")
        sleep(0.3)
        type_text(v, "other_7")
        wait_for(lambda: count(70, TEAL) >= 5, lambda: f"no search highlight: {overview_row(v, x + 4, y + 210)}")
        assert count(60, word) == 0, "the word is still marked during a search"
        v.key("Escape")
        wait_for(lambda: count(70, TEAL) == 0, "search highlight not cleared")
        # Nothing selected, nothing marked.
        v.click(330, row)
        v.key("Down")
        wait_for(lambda: count(60, word) == 0 and v.pixels(second) == before, "marks not cleared")
    print("word_marks: whole words marked in the text and the minimap; a search replaces them")


def tree_rows(v, home):
    """The row under the pointer is lit; hidden files can be left out, also after a restart."""
    configure(home)
    proj = home / "proj"
    (proj / ".secret").mkdir(parents=True)
    (proj / ".env").write_text("A=1\n")
    for name in ("a.py", "b.py", "c.py"):
        (proj / name).write_text("print(1)\n")
    with start(v, home, [proj, proj / "a.py"], "a.py (proj)", fresh=True) as app:
        app.wait("tree fill rel= rows=5")
        app.wait("minimap group=0 a.py at")
        v.move(600, 400)
        sleep(0.4)
        # Rows: .secret, .env, a.py, b.py, c.py from y=63, 22 px each.
        blank = lambda row: overview_row(v, 150, 63 + 22 * row, 40)  # noqa: E731
        ground = blank(4)
        v.move(100, 63 + 22 * 4)
        app.wait("row glow 0:4")
        wait_for(lambda: blank(4) != ground, "the row is not lit")
        sleep(0.3)  # It fades in.
        lit = luminance(blank(4)[0]) - luminance(ground[0])
        assert 4 < lit < 60, lit
        v.move(600, 400)
        wait_for(lambda: blank(4) == ground, "the row stays lit")
        command(v, "toggle hidden files")
        app.wait("hidden files hidden")
        app.wait("tree refresh rel= rows=3")
        (proj / ".more").write_text("")
        (proj / "d.py").write_text("")
        app.wait("tree refresh rel= rows=4")
        v.key(CTRL, "q")
        app.process.wait(timeout=10)
    with start(v, home, title="a.py (proj)") as app:
        app.wait("tree fill rel= rows=4")
        command(v, "toggle hidden files")
        app.wait("tree refresh rel= rows=7")
    print(f"tree_rows: the row under the pointer is lit by {lit:.0f} levels; hidden files left out, also after a restart")


def added_folders(v, home):
    """Add Folder to Project: more trees in the side bar, also for Go to File and Find in Files."""
    configure(home, "hot_exit=true\n")
    for name, files in {"one": ("a.py", "skip.txt"), "two": ("sub/b.py", "skip.txt"), "one/inner": ("c.py",)}.items():
        for file in files:
            path = home / name / file
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(f"needle = '{name}/{file}'\n")
    (home / "two/.gitignore").write_text("*.txt\n")

    def choose(app, path):
        count = app.text().count("dialog folder Add Folder to Project")
        command(v, "add folder to project")
        app.wait("dialog folder Add Folder to Project", count=count + 1)
        title = ["xwininfo", "-name", "Add Folder to Project"]
        wait_for(lambda: "IsViewable" in sp.run(title, env=v.env, capture_output=True, text=True).stdout, "no folder dialog")
        display.wait_window(v, "Add Folder to Project")
        sleep(0.5)
        v.key(CTRL, "l")  # The box for a path.
        sleep(0.5)
        v.key(CTRL, "a")
        type_text(v, str(path))
        sleep(0.5)
        v.key("Delete")  # What the box completed.
        v.key("Return")

    def search(app, results):
        count = app.text().count("search done")
        v.key(CTRL, SHIFT, "f")
        sleep(0.4)
        v.key(CTRL, "a")
        type_text(v, "needle")
        v.key("Return")
        app.wait("search done", count=count + 1)
        sleep(0.3)
        assert f"files={results} matches={results} " in app.text().split("search done")[-1], app.text()[-1500:]
        v.key("Escape")

    (home / "z.py").write_text("z = 1\n")
    with start(v, home, [home / "z.py"], "z.py", fresh=True) as app:
        choose(app, home / "one")  # The first one opens, as in Sublime.
        app.wait(f"tree root={home / 'one'} project=1")
        app.wait("index files=3 ms=")
        choose(app, home / "two")
        app.wait(f"folder added {home / 'two'}")
        app.wait(f"index folder={home / 'two'} files=2")  # .gitignore and b.py
        app.wait(f"tree fill rel={home / 'two'} rows=")
        # The + above the folders asks for one, like the command.
        v.click(224, 64)  # Below z.py, which is in no folder.
        app.wait("dialog folder Add Folder to Project", count=3)
        title = ["xwininfo", "-name", "Add Folder to Project"]
        wait_for(lambda: "IsViewable" in sp.run(title, env=v.env, capture_output=True, text=True).stdout, "no folder dialog")
        display.wait_window(v, "Add Folder to Project")
        sleep(0.4)
        v.key("Escape")
        display.wait_window(v, "z.py")
        choose(app, home / "two")  # Again.
        sleep(0.6)
        assert app.text().count("folder added") == 1, app.text()
        choose(app, home / "one/inner")  # Listed by the first one already.
        app.wait(f"index folder={home / 'one/inner'} files=0")
        v.key(CTRL, "p")
        sleep(0.3)
        type_text(v, "two/b")
        sleep(0.4)
        v.key("Return")
        display.wait_window(v, "b.py")
        assert app.clipboard() == b"needle = 'two/sub/b.py'\n"
        command(v, "reveal in side bar")
        app.wait(f"tree fill rel={home / 'two/sub'} rows=1")
        search(app, 4)  # a.py, skip.txt, inner/c.py and b.py, but not what two/.gitignore leaves out.
        (home / "two/new.py").write_text("needle\n")
        app.wait(f"tree refresh rel={home / 'two'} rows=")
        app.wait(f"index folder={home / 'two'} files=3")
        search(app, 5)
        v.key(CTRL, "q")
        app.process.wait(timeout=10)
    with start(v, home) as app:
        for name in ("two", "one/inner"):
            app.wait(f"folder added {home / name}")
        app.wait(f"index folder={home / 'two'} files=3")
        v.shot("/tmp/folders.png")
        # Find in one added folder, from its menu.
        app.wait(f"index folder={home / 'one/inner'} files=0")
        v.click(60, 176, which=3)
        app.wait(f"tree menu folder {home / 'two'}")
        for _ in range(6):
            v.key("Up")
            sleep(0.05)
        v.key("Return")
        sleep(0.4)
        type_text(v, "needle")
        v.key("Return")
        app.wait("search done files=2 matches=2 ")
        v.key(CTRL, SHIFT, "f")
        sleep(0.4)
        v.key("Tab")  # Where: everything again.
        v.key(CTRL, "a")
        v.key("BackSpace")
        v.key("Escape")
        sleep(0.4)
        # Remove the first folder: the next one takes its place.
        v.click(60, 88 + 22, which=3)  # Below z.py and Find Results.
        app.wait("tree menu folder .")
        for _ in range(3):  # Over Hidden Files and Refresh.
            v.key("Up")
            sleep(0.1)
        v.key("Return")
        app.wait(f"tree root={home / 'two'} project=1")
        app.wait(f"index folder={home / 'one/inner'} files=1")
        search(app, 3)
    print("added_folders: chosen, listed, found, searched, watched, restored and removed")


def marks_beside(v, lines):
    """What the margin left of the line numbers shows for each line: + added, ~ modified, ^ or _ removed."""
    out = ""
    for i in range(lines):
        rows = [v.pixels((241, 37 + ROW * i + dy, 1, 1))[:3][::-1] for dy in (1, 11, 20)]
        kind = [next((k for k, c in (("+", (0x99, 0xC7, 0x94)), ("~", (0xF9, 0xAE, 0x58)), ("-", (0xEC, 0x5F, 0x66)))
                      if near(row, c, 12)), " ") for row in rows]
        out += kind[1] if kind[1] != " " else "^" if kind[0] == "-" else "_" if kind[2] == "-" else "."
    return out


def rests(app, what, quiet=0.5, timeout=10):
    """Wait until STC has written no more lines that start with `what` for a while."""
    end = clock() + timeout
    count, since = -1, clock()
    while clock() < end:
        now = len(re.findall(rf"^{what}", app.text(), re.M))
        if now != count:
            count, since = now, clock()
        elif clock() - since > quiet:
            return
        sleep(0.05)
    raise AssertionError(f"{what!r} never rests: {app.text()[-2000:]}")


def changes(v, home):
    """Added, modified and removed lines are marked against git's index, or for a file git does not know as it was opened."""
    configure(home)
    proj = home / "proj"
    proj.mkdir()
    file, other = proj / "a.txt", proj / "new.txt"
    file.write_text("".join(f"line {i}\n" for i in range(10)))
    env = {**v.env, "GIT_CONFIG_GLOBAL": "/dev/null"}

    def git(*args):
        sp.run(["git", *args], cwd=proj, env=env, check=True)

    def shown(expected):
        wait_for(lambda: marks_beside(v, len(expected)) == expected,
                 lambda: f"marks {marks_beside(v, len(expected))!r}, not {expected!r}\n{app.text()[-1500:]}")

    git("init", "-q")
    git("add", "a.txt")
    other.write_text("one\ntwo\n")
    file.write_text(file.read_text().replace("line 3\n", ""))
    with start(v, home, [proj, file], "a.txt", fresh=True) as app:
        app.wait("changes a.txt against=git added=0 modified=0 removed=1")
        shown(".._^........")
        v.key(CTRL, "Home")
        type_text(v, "x")
        shown("~._^........")
        v.key(CTRL, "End")
        type_text(v, "end\n")
        shown("~._^.....+..")
        v.key(CTRL, "Home")
        v.key("Return")  # Marks move along with their lines.
        shown("~~._^.....+.")
        app.save()
        shown("~~._^.....+.")  # Saving is not committing.
        git("add", "a.txt")
        app.save()
        app.wait("changes a.txt against=git added=0 modified=0 removed=0")
        shown("." * 12)
        # Not in git: compared with the file as it was opened, also after saving.
        rests(app, "tree ")  # A save makes the side bar read the folder again.
        v.click(100, 41 + 22 * 2)
        wait_for(lambda: any("new.txt" in title for title in display.titles(v)), lambda: app.text()[-3000:], 15)
        v.click(500, 300)
        app.wait("changes new.txt against=disk added=0 modified=0 removed=0")
        v.key(CTRL, "Home")
        type_text(v, "x")
        shown("~..")
        app.save()
        app.wait("changes new.txt against=opened added=0 modified=1 removed=0")
        shown("~..")
        v.key(CTRL, "End")
        type_text(v, "three\n")
        shown("~.+.")
        app.save()
        sleep(0.5)
        shown("~.+.")
        for _ in range(3):  # Back to the text as it was opened.
            v.key(CTRL, "z")
        shown("...")
        app.save()
        # The setting turns them off, at once.
        v.key(CTRL, "Home")
        type_text(v, "y")
        shown("~..")
        (home / ".config/stc/settings-user.ini").write_text("[editor]\nmini_diff=false\n")
        shown("...")
        v.key(CTRL, "q")
        app.process.wait(timeout=10)
    with start(v, home, title="new.txt") as app:
        sleep(1)
        assert marks_beside(v, 3) == "..." and "\nchanges " not in app.text(), app.text()
    # A large text is compared later, so that its first key does not wait.
    (home / ".config/stc/settings-user.ini").unlink()
    configure(home)
    big = proj / "big.txt"
    big.write_text("".join(f"line {i} of a text over one mebibyte\n" for i in range(60000)))
    git("add", "big.txt")
    big.write_text(big.read_text().replace("line 1 of", "Line 1 of", 1))
    with start(v, home, [big], "big.txt", fresh=True) as app:
        app.wait("changes big.txt against=git added=0 modified=1 removed=0")
        shown(".~..")
        v.key(CTRL, "Home")
        type_text(v, "x")
        shown("~~..")
    print("changes: added, modified and removed lines against git and the disk, through edits, saves and git add")


def side_bar_icons(v, home):
    """Files have an icon by type, folders an open or closed one; processor, memory and disk use show below."""
    configure(home)
    proj = home / "proj"
    (proj / "sub").mkdir(parents=True)
    for name in ("a.py", "b.tex", "c.unknown", "sub/d.py"):
        (proj / name).write_text("x\n")
    with start(v, home, [proj, proj / "a.py"], "a.py (proj)", fresh=True) as app:
        app.wait("minimap group=0 a.py at")
        v.move(600, 400)
        sleep(0.4)

        def icon(row):
            """Its colour, as the most saturated pixel, and how many pixels are drawn."""
            data = v.pixels((42, 33 + 22 * row, 18, 18))
            pixels = [data[i:i + 3][::-1] for i in range(0, len(data), 4)]
            return max(pixels, key=lambda p: max(p) - min(p)), sum(luminance(p) > 70 for p in pixels), data

        python, tex, plain, folder = icon(2), icon(3), icon(4), icon(1)
        assert near(python[0], (249, 160, 60), 40), python[:2]
        assert tex[0][2] > tex[0][0] + 40, tex[:2]
        assert all(i[1] > 15 for i in (python, tex, plain, folder)), [i[1] for i in (python, tex, plain, folder)]
        v.click(30, 63)  # Opens sub, whose row gets the open folder.
        app.wait("tree fill rel=sub")
        v.move(600, 400)
        wait_for(lambda: icon(1)[2] != folder[2], "the folder looks the same when open")
        # The monitor: three rows at the foot of the side bar.
        _, height = geometry(v, "a.py")
        app.wait("usage cpu=")
        wait_for(lambda: re.search(r"usage cpu=\d+ memory=\d+[.,]\d of \d+[.,]\d", app.text()), "no processor reading")
        sleep(0.3)
        app.wait("usage disk=")
        foot = (12, height - 27 - 69, 216, 67)
        drawn = v.pixels(foot)
        assert sum(luminance(drawn[i:i + 3][::-1]) > 90 for i in range(0, len(drawn), 4)) > 150
        command(v, "toggle cpu, memory")
        app.wait("monitor hidden")
        sleep(0.3)
        hidden = v.pixels(foot)
        assert sum(luminance(hidden[i:i + 3][::-1]) > 90 for i in range(0, len(hidden), 4)) == 0
        v.key(CTRL, "q")
        app.process.wait(timeout=10)
    with start(v, home, title="a.py (proj)") as app:
        sleep(1.5)
        assert "usage cpu" not in app.text(), app.text()
        command(v, "toggle cpu, memory")
        app.wait("usage cpu=")
    print("side_bar_icons: Python, TeX, plain and folder icons; processor, memory and disk shown, hidden and remembered")


def find_field(v, home):
    """A word taken into a find field is plain: no shadow behind its letters, whatever the desktop's theme."""
    configure(home)
    (home / "a.py").write_text("turnoff_point = 1\n")
    if not Path("/usr/share/themes/io.elementary.stylesheet.blueberry").is_dir():
        print("find_field: skipped, no elementary theme")
        return
    v.env["GTK_THEME"] = "io.elementary.stylesheet.blueberry"
    try:
        with start(v, home, [home / "a.py"], "a.py", fresh=True) as app:
            app.wait("minimap group=0 a.py at")
            _, height = geometry(v, "a.py")
            v.key(CTRL, "d")
            # The rows of the field's letters, selected and then not: the same shapes twice.
            for keys, y in (((CTRL, "f"), height - 27 - 25), ((CTRL, SHIFT, "f"), height - 27 - 106)):
                x = 197 if len(keys) == 2 else 208
                v.key(*keys)
                sleep(0.5)

                def light():
                    data = v.pixels((x, y - 6, 62, 12))
                    pixels = [data[i:i + 3][::-1] for i in range(0, len(data), 4)]
                    back = max(set(pixels), key=pixels.count)
                    # A shadow is darker than the field around it.
                    return sum(luminance(p) > 150 for p in pixels), sum(luminance(p) < luminance(back) - 12 for p in pixels)

                selected = light()
                v.key("End")
                sleep(0.3)
                plain = light()
                assert plain[0] > 60, (keys, plain)
                assert selected[1] < 10 and abs(selected[0] - plain[0]) < plain[0] * 0.5, (keys, selected, plain)
                v.key("Escape")
    finally:
        v.env.pop("GTK_THEME", None)
    print("find_field: selected text in both find fields has clean letters")


def results_overview(v, home):
    """Find Results have a minimap, whose clicks scroll them."""
    configure(home)
    proj = home / "proj"
    proj.mkdir()
    (proj / "a.py").write_text("needle = 1\n" * 400)
    with start(v, home, [proj, proj / "a.py"], "a.py (proj)", fresh=True) as app:
        app.wait("index files=")
        v.key(CTRL, SHIFT, "f")
        sleep(0.2)
        type_text(v, "needle")
        v.key("Return")
        app.wait("search done")
        app.wait("minimap group=0 Find Results at")
        x, y, w, h = map(int, re.findall(r"minimap group=0 Find Results at x=(\d+) y=(\d+) w=(\d+) h=(\d+)", app.text())[-1])
        sleep(0.4)
        drawn = [c for row in range(y + 20, y + 60, 2) for c in overview_row(v, x + 5, row, 60)]
        assert sum(luminance(c) > 90 for c in drawn) > 40, "nothing drawn"
        v.key("Escape")
        v.click(x + w // 2, y + h - 60)
        wait_for(lambda: first_line(app) > 60, lambda: f"no scroll:\n{app.text()[-1500:]}")
    print("results_overview: Find Results are drawn in the minimap and scroll from it")


def follow_file(v, home):
    """The side bar selects the file being edited, opening its folders, for the project's files only."""
    proj, other = home / "proj", home / "elsewhere"
    (proj / "deep/er").mkdir(parents=True)
    other.mkdir()
    for path in (proj / "a.py", proj / "deep/er/b.py", other / "c.py"):
        path.write_text("x = 1\n")
    files = [proj, proj / "a.py", proj / "deep/er/b.py", other / "c.py"]
    configure(home)
    with start(v, home, files, "c.py", fresh=True) as app:
        sleep(1)
        assert "revealed" not in app.text(), app.text()
        v.key(ALT, "2")
        app.wait("revealed deep/er/b.py")
        v.key(ALT, "1")
        app.wait("revealed a.py")
        v.key(ALT, "3")
        sleep(0.6)
        assert len(re.findall(r"^revealed ", app.text(), re.M)) == 2, app.text()
        assert "message The file is not in the project" not in app.text()
        # It keeps the keyboard in the text.
        v.key(ALT, "2")
        app.wait("revealed deep/er/b.py", count=2)
        type_text(v, "typed")
        app.save()
        assert (proj / "deep/er/b.py").read_text().startswith("typed"), (proj / "deep/er/b.py").read_text()
    configure(home, "[sidebar]\nfollow_file=false\n")
    with start(v, home, files, "c.py", fresh=True) as app:
        v.key(ALT, "2")
        sleep(1.2)
        assert "revealed" not in app.text(), app.text()
    print("follow_file: project files are shown in the side bar, others leave it; off by its setting")


def sidebar_font(v, home):
    """[sidebar] font_size changes the side bar's text while STC runs."""
    configure(home, "[sidebar]\nfont_size=0\n")
    proj = home / "proj"
    proj.mkdir()
    for name in ("a.py", "b.py", "c.py"):
        (proj / name).write_text("x = 1\n")
    ini = home / ".config/stc/settings-user.ini"
    with start(v, home, [proj, proj / "a.py", ini], "settings-user.ini", fresh=True) as app:
        app.wait("minimap group=0 settings-user.ini at")
        v.move(600, 400)
        sleep(1)

        def choose(size):
            rows = ini.read_text().split("\n")
            v.key(CTRL, "g")
            sleep(0.2)
            type_text(v, str(rows.index("[sidebar]") + 2))
            v.key("Return")
            sleep(0.2)
            v.key("Home")
            v.key(SHIFT, "End")
            type_text(v, f"font_size={size}")
            app.save()
            app.wait(f"side bar font={size}")

        def height():
            """How far down the list of three files reaches."""
            rows = [y for y in range(50, 300) if sum(luminance(c) > 110 for c in overview_row(v, 66, y, 60)) > 1]
            return rows[-1]

        before = height()
        choose(20)
        wait_for(lambda: height() > before + 20, lambda: f"rows end at {height()}, before at {before}")
        assert int(re.findall(r"side bar font=20 row=(\d+)", app.text())[-1]) > 20
        choose(0)
        wait_for(lambda: height() == before, lambda: f"rows end at {height()}, before at {before}")
    print("sidebar_font: the rows and their text follow the setting")


def problem_list(v, home):
    """Moving through the list of problems goes to each; Escape goes back and Return stays."""
    python_settings(home, type_checker="none", ruff_command=FAKE)
    lines = [f"v{i} = {i}" for i in range(300)]
    for i in (40, 150, 260):
        lines[i - 1] += "  # TODO"
    path = home / "p.py"
    path.write_text("\n".join(lines) + "\n")
    with start(v, home, [path], "p.py", fresh=True) as app:
        wait_for(lambda: re.search(r"diagnostics p\.py server=1 count=3", app.text()), lambda: app.text()[-1500:], 10)

        def shown():
            return [int(n) for n in re.findall(r"problem shown line=(\d+)", app.text())]

        command(v, "show problems in file")
        wait_for(lambda: shown()[-1:] == [40], shown)
        v.key("Down")
        wait_for(lambda: shown()[-1:] == [150], shown)
        v.key("Down")
        wait_for(lambda: shown()[-1:] == [260], shown)
        v.key("Escape")
        sleep(0.3)
        type_text(v, "first")
        command(v, "show problems in file")
        v.key("Down")
        wait_for(lambda: shown()[-1:] == [150], shown)
        v.key("Return")
        sleep(0.3)
        v.key("Home")
        type_text(v, "second")
        python_settings(home, type_checker="none", ruff_command=FAKE, format_on_save="false")
        sleep(0.5)
        app.save()
        text = path.read_text().split("\n")
        assert text[0].startswith("first") and text[149].startswith("second"), (text[0], text[149])
    print("problem_list: the text follows the selected problem; Escape goes back")


def markdown_page(v, home):
    """Markdown has the light page of the MarkdownEditing package, beside dark tabs, and keeps it over a restart."""
    configure(home)
    (home / "n.md").write_text("# Title\n\nSome **bold** text and `code`.\n" * 20)
    (home / "a.py").write_text("x = 1\n" * 60)

    def page():
        data = v.pixels((420, 300, 200, 60))
        pixels = [data[i:i + 3][::-1] for i in range(0, len(data), 4)]
        return tuple(max(set(pixels), key=pixels.count))

    with start(v, home, [home / "a.py", home / "n.md"], "n.md", fresh=True) as app:
        app.wait("minimap group=0 n.md at")
        wait_for(lambda: page() == (0xFC, 0xFD, 0xFD), page)
        v.key(ALT, "1")
        wait_for(lambda: luminance(page()) < 70, page)
        v.key(ALT, "2")
        wait_for(lambda: page() == (0xFC, 0xFD, 0xFD), page)
        v.key(CTRL, "q")
        app.process.wait(timeout=10)
    with start(v, home, title="n.md") as app:
        wait_for(lambda: page() == (0xFC, 0xFD, 0xFD), page)
    # Back on Python, a view shown before, no light edge stays beside the minimap.
    with start(v, home, [home / "n.md", home / "a.py"], "a.py", fresh=True) as app:
        app.wait("minimap group=0 a.py at")
        sleep(0.3)
        v.key(ALT, "1")
        wait_for(lambda: page() == (0xFC, 0xFD, 0xFD), page)
        v.key(ALT, "2")
        wait_for(lambda: luminance(page()) < 70, page)
        sleep(0.2)
        x, y = map(int, re.findall(r"minimap group=0 a.py at x=(\d+) y=(\d+)", app.text())[-1])
        strip = v.pixels((x - 12, y + 200, 24, 100))
        light = sum(luminance(tuple(strip[i:i + 3][::-1])) > 150 for i in range(0, len(strip), 4))
        assert not light, f"{light} light pixels beside the minimap"
    print("markdown_page: a light page for Markdown only, also after a restart")


def jump_back(v, home):
    """Alt+- goes to where the caret was before, also in other files and closed ones, and Alt+Shift+- forward."""
    configure(home)
    for name in ("a.py", "b.py"):
        (home / name).write_text("".join(f"{name[0]}{i} = {i}\n" for i in range(1, 401)))

    def go_to(line):
        v.key(CTRL, "g")
        sleep(0.2)
        type_text(v, str(line))
        v.key("Return")
        sleep(0.45)  # Longer than a place only passed by.

    def jumps(*keys):
        count = app.text().count("jumped to ")
        v.key(*keys)
        wait_for(lambda: app.text().count("jumped to ") > count, lambda: app.text()[-1200:])
        sleep(0.3)
        return re.findall(r"jumped to (\S+)", app.text())[-1]

    back, forward = (ALT, "minus"), (ALT, SHIFT, "minus")
    with start(v, home, [home / "a.py"], "a.py", fresh=True) as app:
        app.wait("minimap group=0 a.py at")
        sleep(0.4)
        v.key(*back)
        app.wait("message There is no earlier place to go to.")
        go_to(100)
        go_to(300)
        v.key("Down")  # A step to the next line is no jump.
        sleep(0.3)
        assert jumps(*back) == "a.py:100"
        assert jumps(*back) == "a.py:1"
        assert jumps(*forward) == "a.py:100"
        assert jumps(*forward) == "a.py:301"
        v.key(*forward)
        app.wait("message There is no later place to go to.")
        # Lines added above a place move it.
        v.key(CTRL, "Home")
        sleep(0.45)
        type_text(v, "\n\n\n")
        sleep(0.3)
        assert jumps(*back) == "a.py:304"
        # Another file, and back to one that was closed.
        v.key(CTRL, "p")
        sleep(0.2)
        v.key("Escape")
        subprocess_open(v, home, "b.py")
        app.wait("minimap group=0 b.py at")
        go_to(200)
        assert jumps(*back) == "b.py:1"
        assert jumps(*back) == "a.py:304"
        app.save()
        v.key(CTRL, "w")
        display.wait_window(v, "b.py")
        sleep(0.4)
        go_to(50)
        v.key(*back)
        sleep(0.4)
        assert jumps(*back) == "a.py:304", app.text()[-1500:]
        display.wait_window(v, "a.py")
    print("jump_back: back and forward in a file, after edits, across files and into a closed one")


def subprocess_open(v, home, name):
    sp.run([APP, home / name], env=v.env, cwd=home, check=True, timeout=10, stderr=sp.DEVNULL)


def bar_item(app, name):
    """Where an item of the bar at the bottom is."""
    return int(re.findall(rf"bar item {name} at x=(\d+)", app.text())[-1])


def bar_items(v, home):
    """What is at the right of the bar at the bottom lights up and opens its menu; what informs, at the left, does not."""
    configure(home)
    (home / "notes.txt").write_text("x = 1\n")
    with start(v, home, [home / "notes.txt"], "notes.txt", fresh=True) as app:
        app.wait("menus filled")
        sleep(0.3)
        width, height = geometry(v, "notes.txt")
        y = height - 13
        places = [bar_item(app, name) for name in ("indent", "encoding", "syntax")]
        assert places == sorted(places) and places[0] > width / 2, places

        def lights(x):
            v.move(400, 200)
            sleep(0.15)
            plain = v.pixels((x - 2, height - 24, 4, 2))
            v.move(x, y)
            sleep(0.15)
            return v.pixels((x - 2, height - 24, 4, 2)) != plain

        assert all(lights(x) for x in places), [lights(x) for x in places]
        assert not lights(130) and not lights(220)  # The caret's place and the counts.
        v.click(places[0], y)
        app.wait("indentation menu")
        sleep(0.3)
        for key in ("Down", "Down", "Return"):
            v.key(key)
            sleep(0.1)
        v.key("Tab")
        app.save()
        assert (home / "notes.txt").read_text() == "\tx = 1\n", (home / "notes.txt").read_text()
        v.click(bar_item(app, "encoding"), y)
        app.wait("encoding menu")
        sleep(0.3)
        for key in ("Down", "Down", "Return"):  # Below the title: UTF-8, and with BOM.
            v.key(key)
            sleep(0.1)
        wait_for(lambda: (home / "notes.txt").read_bytes() == b"\xef\xbb\xbf\tx = 1\n", lambda: str((home / "notes.txt").read_bytes()))
        # A message can be clicked, and lights up too.
        command(v, "toggle hard wrap")
        app.wait("bar item wrap at")
        sleep(0.3)
        assert lights(bar_item(app, "wrap"))
        assert lights(int(re.findall(r"said at x=(\d+)", app.text())[-1]) + 20)
    print("bar_items: what can be clicked is at the right and lights up")


def syntax_click(v, home):
    """A click on the name of the syntax lists the others, and choosing one changes the file's."""
    configure(home)
    (home / "notes.txt").write_text("x = 1\n")
    with start(v, home, [home / "notes.txt"], "notes.txt", fresh=True) as app:
        app.wait("menus filled")
        width, height = geometry(v, "notes.txt")
        v.click(bar_item(app, "syntax"), height - 13)
        app.wait("syntax menu")
        sleep(0.3)
        for ch in ("Home", "Return"):
            v.key(ch)
            sleep(0.1)
        app.wait("mode ")
        chosen = re.findall(r"^mode (.*)", app.text(), re.M)[-1]
        assert chosen == "Python", chosen
    print("syntax_click: the list opened from the status bar and chose Python")


def zoom_keys(v, home):
    """Ctrl++ zooms in with Shift, as + is typed on a US keyboard, and so does Ctrl+=; Ctrl+0 goes back."""
    configure(home)
    (home / "a.py").write_text("x = 1\n")
    with start(v, home, [home / "a.py"], "a.py", fresh=True) as app:
        app.wait("editor font DejaVu Sans Mono")
        v.key(CTRL, "End")  # The caret blinks on the second line, out of the pixels compared.
        sleep(0.4)
        text = lambda: v.pixels((300, 39, 300, 18))  # noqa: E731
        plain = text()
        for keys in ((CTRL, SHIFT, "equal"), (CTRL, "equal")):
            v.key(*keys)
            wait_for(lambda: text() != plain, f"{keys} did not zoom")
            v.key(CTRL, "0")
            wait_for(lambda: text() == plain, "Ctrl+0 did not go back")
    print("zoom_keys: Ctrl++ with Shift, Ctrl+= and Ctrl+0")


def open_files(v, home):
    """Files of no folder are listed above the folders under their pane, where the one shown is selected."""
    proj, other = home / "proj", home / "elsewhere"
    proj.mkdir()
    other.mkdir()
    for path in (proj / "a.py", other / "b.py", other / "c.rst"):
        path.write_text("x = 1\n")
    configure(home)
    shown = (0x3A, 0x3F, 0x46)

    def lit(y):
        return sum(near(c, shown, 4) for c in overview_row(v, 120, y, 100)) > 60

    with start(v, home, [proj, proj / "a.py", other / "b.py", other / "c.rst"], "c.rst", fresh=True) as app:
        app.wait("open files 1:b.py 1:c.rst<\n")
        sleep(0.3)
        rows = [y for y in range(20, 90) if lit(y)]
        assert 15 < len(rows) < 26 and rows[-1] - rows[0] == len(rows) - 1, rows
        # A click on the name shows its tab, and one of the folder unselects it.
        v.click(80, rows[0] - 8)
        display.wait_window(v, "b.py")
        app.wait("open files 1:b.py< 1:c.rst\n")
        v.key(ALT, "1")
        app.wait("open files 1:b.py 1:c.rst\n")
        app.wait("revealed a.py")
        v.key(ALT, "2")
        app.wait("open files 1:b.py< 1:c.rst\n", count=2)
        type_text(v, "y")
        app.wait("open files 1:b.py*< 1:c.rst\n")
        # Back in the project's file, the folders select it again.
        v.key(ALT, "1")
        app.wait("revealed a.py", count=2)
        # In another pane it goes under that one's name.
        v.key(ALT, "3")
        display.wait_window(v, "c.rst")
        command(v, "move file to new pane right")
        app.wait("open files 1:b.py* 2:c.rst<\n")
        v.key(CTRL, "w")
        app.wait("open files 1:b.py*\n")
        v.key(CTRL, "q")
        app.process.wait(timeout=10)
    # Without a folder every file is one of these.
    (home / ".local/state/stc/session.ini").unlink(missing_ok=True)
    with start(v, home, [other / "c.rst"], "c.rst", fresh=True) as app:
        app.wait("open files 1:c.rst<\n")
    print("open_files: listed by pane above the folders, selected, marked, moved and without a folder")


def close_commands(v, home):
    """The tab menu's commands: to the right, unmodified, unmodified to the right and deleted files."""
    configure(home)
    names = [f"{n}.txt" for n in "abcdefg"]
    for name in names:
        (home / name).write_text(name + "\n")

    def tabs(app, want):
        app.wait("open files" + want + "\n")

    with start(v, home, [home / n for n in names], "g.txt", fresh=True) as app:
        tabs(app, " 1:a.txt 1:b.txt 1:c.txt 1:d.txt 1:e.txt 1:f.txt 1:g.txt<")
        v.key(ALT, "2")
        display.wait_window(v, "b.txt")
        type_text(v, "x")
        v.key(ALT, "5")
        display.wait_window(v, "e.txt")
        command(v, "close tabs to the right")
        tabs(app, " 1:a.txt 1:b.txt* 1:c.txt 1:d.txt 1:e.txt<")
        (home / "d.txt").unlink()
        command(v, "close tabs with deleted")
        tabs(app, " 1:a.txt 1:b.txt* 1:c.txt 1:e.txt<")
        v.key(ALT, "1")
        display.wait_window(v, "a.txt")
        command(v, "close unmodified tabs to the right")
        tabs(app, " 1:a.txt< 1:b.txt*")
        # From the menu of the tab: the fourth entry closes those without changes.
        v.click(300, 20, which=3)
        app.wait("tab menu group=0 tab=0")
        for key in ("Down",) * 4 + ("Return",):
            v.key(key)
            sleep(0.1)
        tabs(app, " 1:b.txt*<")
    print("close_commands: tabs to the right, unmodified ones and those of deleted files")


def themes(v, home):
    """The light theme from the palette and the settings, in every open window, and kept."""
    configure(home)
    proj = home / "proj"
    proj.mkdir()
    (proj / "a.py").write_text("def f(x):\n    return x\n")
    (proj / "b.md").write_text("# Title\n\nText.\n")
    ini = home / ".config/stc/settings-user.ini"
    supplied = len(list((Path(__file__).parents[1] / "data/themes").glob("*.ini")))
    dark = {"text": (0x30, 0x38, 0x41), "side": (0x22, 0x26, 0x2A), "bar": (0x2E, 0x32, 0x38)}
    light = {"text": (0xFD, 0xF6, 0xE3), "side": (0xEE, 0xE8, 0xD5), "bar": (0xEE, 0xE8, 0xD5)}

    def look():
        height = geometry(v, "STC")[1]
        spots = {"text": (450, 300), "side": (120, 300), "bar": (400, height - 3)}
        return {k: overview_row(v, x, y, 1)[0] for k, (x, y) in spots.items()}

    def is_(want):
        wait_for(lambda: all(near(look()[k], c, 3) for k, c in want.items()), lambda: f"{look()} not {want}", 5)

    with start(v, home, [proj, proj / "a.py"], "a.py", fresh=True) as app:
        app.wait("menus filled")
        assert "theme Mariana" in app.text()
        is_(dark)
        command(v, "ui: select theme")
        app.wait(f"themes {supplied}")
        type_text(v, "solarized light")
        app.wait("theme Solarized Light")
        is_(light)
        v.key("Return")
        wait_for(lambda: "theme=Solarized Light" in ini.read_text(), ini.read_text)
        is_(light)
        # Text is darker than its page.
        strokes = [luminance(c) for y in range(40, 60) for c in overview_row(v, 320, y, 100)]
        assert min(strokes) < 140 and max(strokes) > 235, (min(strokes), max(strokes))
        # Markdown keeps to it, and so does the menu.
        v.key(CTRL, "p")
        sleep(0.3)
        type_text(v, "b.md")
        sleep(0.3)
        v.key("Return")
        display.wait_window(v, "b.md")
        is_(light)
        v.key("F10")
        app.wait("main menu")
        sleep(0.5)
        height = geometry(v, "b.md")[1]
        rows = [overview_row(v, 20, y, 280) for y in range(height - 300, height - 60)]
        ink = sum(luminance(c) < 150 for row in rows for c in row[25:125])
        assert ink > 300, ink
        assert not any(sum(luminance(c) < 100 for c in row) > 200 for row in rows)
        v.key("Escape")
        # The other way by hand in the file, as another window would.
        ini.write_text(ini.read_text().replace("theme=Solarized Light", "theme=Mariana"))
        app.wait("theme Mariana", count=2)
        sleep(0.2)
        assert near(look()["side"], dark["side"], 3), look()
        assert near(look()["text"], (0xFC, 0xFD, 0xFD), 3), look()  # Markdown's own page.
        command(v, "switch between dark and light")
        app.wait("theme Solarized Light", count=2)
        is_(light)
        v.key(CTRL, "q")
        app.process.wait(timeout=10)
    with start(v, home, title="b.md") as app:
        app.wait("theme Solarized Light")
        assert "theme Mariana" not in app.text(), app.text()
        is_(light)
        v.key(CTRL, "q")
        app.process.wait(timeout=10)
    # The names of 0.7.8 are those of today after a start, and nothing else in the file changes.
    for old, now in (("dark", "Mariana"), ("light", "Solarized Light")):
        ini.write_text(f"# mine\n[editor]\ntheme={old}\nfont_size=12\n")
        with start(v, home, title="b.md") as app:
            app.wait(f"theme {now}")
            app.wait(f"message The theme \u201c{old}\u201d is now called {now}")
            assert ini.read_text() == f"# mine\n[editor]\ntheme={now}\nfont_size=12\n", ini.read_text()
            v.key(CTRL, "q")
            app.process.wait(timeout=10)
    print("themes: light and dark from the palette, the file and after a restart")


def theme_files(v, home):
    """The themes are files in the settings folder: yours are listed, shown while you choose, and follow the file."""
    configure(home)
    folder = home / ".config/stc/themes"
    ini = home / ".config/stc/settings-user.ini"
    (home / "a.py").write_text("x = 1\n" * 60)
    (home / "a.txt").write_text("Some text.\n" * 60)
    dark, light = (0x30, 0x38, 0x41), (0xFD, 0xF6, 0xE3)

    def page():
        data = v.pixels((420, 400, 200, 60))
        pixels = [data[i:i + 3][::-1] for i in range(0, len(data), 4)]
        return tuple(max(set(pixels), key=pixels.count))

    def is_(colour):
        wait_for(lambda: page() == colour, lambda: f"{page()} not {colour}", 5)

    with start(v, home, [home / "a.txt", home / "a.py"], "a.py", fresh=True) as app:
        source = sorted((Path(__file__).parents[1] / "data/themes").iterdir())
        for p in source:
            app.wait(f"theme written {p.stem}")
        assert sorted(p.name for p in folder.iterdir()) == [p.name for p in source]
        assert all((folder / p.name).read_text() == p.read_text() for p in source)
        # A theme with only one colour of its own is as the one that is as dark.
        (folder / "Ink.ini").write_text("[page]\nbackground=#101820\n")
        (folder / "Lime.ini").write_text("[page]\nbackground=#fdf6e3\n")
        sleep(0.4)
        command(v, "ui: select theme")
        app.wait(f"themes {len(source) + 2}")
        sleep(0.3)
        is_(dark)  # The list opens at the theme in use.
        v.key("Down")
        is_((0x27, 0x28, 0x22))  # Monokai.
        v.key("Up")
        v.key("Up")
        is_(light)
        v.key("Escape")
        is_(dark)
        assert "theme=" not in ini.read_text()
        command(v, "ui: select theme")
        app.wait(f"themes {len(source) + 2}", count=2)
        type_text(v, "ink")
        is_((0x10, 0x18, 0x20))
        v.key("Return")
        wait_for(lambda: "theme=Ink" in ini.read_text(), ini.read_text)
        # What is saved in the file shows at once, and a mistake is said.
        (folder / "Ink.ini").write_text("[page]\nbackground=#203010\n")
        is_((0x20, 0x30, 0x10))
        command(v, "ui: edit theme")
        display.wait_window(v, "Ink.ini")
        sleep(0.3)
        v.key(CTRL, "a")
        type_text(v, "[page]\nbackground=#301020\ntext=blue\n")
        v.key(CTRL, "s")
        is_((0x30, 0x10, 0x20))
        app.wait("message Ink.ini line 3: text must be a colour")
        app.wait("settings marks 1")
        # A .txt file has the light page, also under a dark theme.
        v.key(ALT, "1")
        is_((0xFC, 0xFD, 0xFD))
        v.key(CTRL, "q")
        app.process.wait(timeout=10)
    # A file of STC that you changed stays, one that is gone comes back, and one of an older STC is brought up to date.
    (folder / "Mariana.ini").write_text("[page]\nbackground=#111111\n")
    (folder / "Solarized Light.ini").unlink()
    ini.write_text("[editor]\ntheme=Mariana\n")
    with start(v, home, [home / "a.py"], "a.py", name="again", fresh=False) as app:
        is_((0x11, 0x11, 0x11))
        app.wait("theme written Solarized Light")
        assert (folder / "Mariana.ini").read_text().endswith("#111111\n") and "theme written Mariana" not in app.text()
        # The settings name a theme that is not there.
        ini.write_text("[editor]\ntheme=Gone\n")
        is_((0x11, 0x11, 0x11))
        v.key(CTRL, "q")
        app.process.wait(timeout=10)
    print("theme_files: written, shown while choosing, followed, corrected and kept")


def unlisted_keys(v, home):
    """Keys that the settings do not list leave the text alone: Scintilla has commands on some."""
    configure(home, keymap="select_line=\nselect_next=\n")
    f = home / "a.txt"
    f.write_text("One two\nThree four\n")
    with start(v, home, [f], "a.txt", fresh=True) as app:
        v.key("Down")
        v.key(SHIFT, "End")
        for key in "u", "l", "d", "backslash", "KP_Divide":
            v.key(CTRL, key)
        type_text(v, "x")
        app.save()
        assert f.read_text() == "One two\nx\n", f.read_text()
        v.key(CTRL, "t")
        app.wait("terminal started")
        v.key(CTRL, "1")
        v.key(CTRL, "t")
        app.wait("panel hidden")
        type_text(v, "y")
        app.save()
        assert f.read_text() == "One two\nxy\n", f.read_text()
    print("unlisted_keys: no swapping, cutting or changing case, and Ctrl+T is the terminal's")


def copy_selections(v, home):
    """Several selections are copied in the order of the file, each to a line of its own, and pasted in parts."""
    configure(home)
    f = home / "a.txt"
    f.write_text("one\n\nword b\nword a\nword c\n")
    crlf = home / "b.txt"
    crlf.write_bytes(b"ab 1\r\nab 2\r\n")

    def copied(want):
        v.key(CTRL, "c")
        sleep(0.15)
        got = selected(v, "clipboard").decode()
        assert got == want, (got, want)

    with start(v, home, [crlf, f], "a.txt", fresh=True) as app:
        # From the second match on, Ctrl+D goes round to the first one.
        for _ in range(3):
            v.key("Down")
        for _ in range(3):
            v.key(CTRL, "d")
        copied("word\nword\nword")
        v.key(SHIFT, "End")
        copied("word b\nword a\nword c")
        v.key(CTRL, "Home")
        v.key("Down")
        v.key(CTRL, "v")
        app.save()
        assert f.read_text() == "one\nword b\nword a\nword c\nword b\nword a\nword c\n", f.read_text()
        # With Alt+F3, whole lines with their ends get no empty lines between them.
        v.key(CTRL, "Home")
        v.key("Down")
        v.key(SHIFT, "Down")
        v.key(ALT, "F3")
        copied("word b\nword b\n")
        # Cutting does the same, and one selection is as it was.
        v.key(CTRL, "x")
        app.save()
        assert f.read_text() == "one\nword a\nword c\nword a\nword c\n", f.read_text()
        v.key(CTRL, "v")
        app.save()
        # Each caret gets back its own part.
        assert f.read_text() == "one\nword b\nword a\nword c\nword b\nword a\nword c\n", f.read_text()
        # Three words at three carets, in the order of the file; their lines when they are not STC's copy.
        words = home / "c.txt"
        words.write_text("x1 y1\nx2 y2\nx3 y3\n\n\n\n")
        sp.run([APP, words], env=v.env, check=True, timeout=10, stderr=sp.DEVNULL)
        display.wait_window(v, "c.txt")
        sleep(0.3)
        v.key(ALT, SHIFT, "Down")
        v.key(ALT, SHIFT, "Down")
        v.key(CTRL, SHIFT, "Right")
        v.key(CTRL, "c")
        v.key("End")
        v.key(CTRL, "v")
        app.save()
        assert words.read_text() == "x1 y1x1 \nx2 y2x2 \nx3 y3x3 \n\n\n\n", words.read_text()
        for text, want in (("p\nq\nr\n", "x1 y1x1 p\nx2 y2x2 q\nx3 y3x3 r\n\n\n\n"),
                           ("p\nq", "x1 y1x1 pp\nq\nx2 y2x2 qp\nq\nx3 y3x3 rp\nq\n\n\n\n")):
            put(v, text)
            v.key(CTRL, "v")
            sleep(0.3)
            app.save()
            assert words.read_text() == want, words.read_text()
        v.key(CTRL, "z")
        app.save()
        assert words.read_text() == "x1 y1x1 p\nx2 y2x2 q\nx3 y3x3 r\n\n\n\n", words.read_text()
        v.key(CTRL, "w")
        display.wait_window(v, "a.txt")
        v.key(CTRL, "Home")
        v.key(SHIFT, "End")
        copied("one")
        v.key(ALT, "1")
        display.wait_window(v, "b.txt")
        v.key(CTRL, "d")
        v.key(ALT, "F3")
        v.key(SHIFT, "End")
        copied("ab 1\r\nab 2")
    # An empty line among them is a part like the others, wherever it is.
    rows = home / "rows.txt"
    for lines in (["one", "", "three"], ["", "two", "three"], ["one", "two", ""], ["", "", "three"], ["", "", ""]):
        for end in ("\n", "\r\n"):
            source = home / "source.txt"
            source.write_bytes(end.join(lines + [""]).encode())
            rows.write_text("1 X\n2 X\n3 X\n")
            with start(v, home, [rows, source], "source.txt", fresh=True) as app:
                app.wait("menus filled")
                v.key(CTRL, "Home")
                for _ in range(2):
                    v.key(ALT, SHIFT, "Down")
                v.key(SHIFT, "End")
                if any(lines):
                    copied(end.join(lines))
                else:
                    put(v, b"kept")
                    copied("kept")  # Only carets: as ever, there is nothing to copy.
                    continue
                v.key(CTRL, "Page_Up")
                display.wait_window(v, "rows.txt")
                v.key(CTRL, "Home")
                for _ in range(2):
                    v.key(ALT, SHIFT, "Down")
                v.key("End")
                v.key(SHIFT, "Left")
                v.key(CTRL, "v")
                app.save()
                want = "".join(f"{i} {line}\n" for i, line in enumerate(lines, 1))
                assert rows.read_text() == want, (lines, end, rows.read_text())
                v.key(CTRL, "z")
                app.save()
                assert rows.read_text() == "1 X\n2 X\n3 X\n", rows.read_text()
    print("copy_selections: from Ctrl+D and Alt+F3, whole lines, cut, pasted in parts, empty lines, and with CRLF")


def touching(v, home):
    """Selections that touch are pasted over one by one, and Alt+F3 goes by the last of them."""
    configure(home)
    a, b = home / "a.txt", home / "b.txt"
    many = "".join(f"{i:03}\n" for i in range(100))
    cases = [
        ("p\nq\nr\n", "XX X", "pq r"), ("p\nq\nr\n", "XXX", "pqr"), ("p\nq\nr\n", "X X X", "p q r"),
        ("p", "XX X", "pp p"), ("p\nq", "XXX", "p\nqp\nqp\nq"), ("p\n\nr\n", "XXX", "pr"),
        (many, "XX " + "X " * 98, "000001 " + "".join(f"{i:03} " for i in range(2, 100))),
    ]
    a.write_text("")
    b.write_text("")
    with start(v, home, [a, b], "b.txt", fresh=True) as app:
        app.wait("menus filled")
        for part, there, want in cases:
            v.key(CTRL, "a")
            v.key("BackSpace")
            put(v, there)
            v.key(CTRL, "v")
            sleep(0.2)
            v.key(CTRL, "Home")
            v.key(SHIFT, "Right")
            v.key(ALT, "F3")
            sleep(0.2)
            put(v, part)
            v.key(CTRL, "v")
            sleep(0.3)
            app.save()
            assert b.read_text() == want, (part[:20], there[:20], b.read_text()[:200])
            v.key(CTRL, "z")
            app.save()
            assert b.read_text() == there, (part[:20], there[:20], b.read_text()[:200])
        # The same at touching places with Paste and Indent.
        v.key(CTRL, "a")
        v.key("BackSpace")
        put(v, "y XXX")
        v.key(CTRL, "v")
        sleep(0.2)
        v.key(SHIFT, "Left")
        v.key(ALT, "F3")
        sleep(0.2)
        put(v, "p")
        v.key(CTRL, SHIFT, "v")
        app.wait("pasted indented")
        app.save()
        assert b.read_text() == "y ppp", b.read_text()
        # Alt+F3 with what Find has selected.
        v.key(CTRL, "f")
        sleep(0.2)
        v.key(SHIFT, "Tab")
        v.key(SHIFT, "Tab")
        v.key("space")  # Regular expression.
        for there, want in (("fooBar", "foox"), ("foo Bar", "foo x"), ("fooBar Bar", "foox x"), ("Barfoofoo", "Barxx")):
            v.key("Escape")
            v.key(CTRL, "a")
            put(v, there)
            v.key(CTRL, "v")
            sleep(0.2)
            v.key(CTRL, "f")
            sleep(0.2)
            v.key(CTRL, "a")
            put(v, "foo|Bar")
            v.key(CTRL, "v")
            sleep(0.4)
            v.key(ALT, "Return")
            sleep(0.3)
            v.key(ALT, "F3")
            sleep(0.2)
            v.key("x")
            app.save()
            assert b.read_text() == want, (there, b.read_text())
    print("touching: pasted in parts and as a whole, undone, and after Alt+F3")


def whole_words(v, home):
    """Alt+F3 and Ctrl+D select what Sublime Text 4215 does: whole words from a caret, the text everywhere from a selection."""
    configure(home)
    path = home / "w.txt"
    text = "cat catalog bobcat Cat catapult cat_1 cat\n"
    words, everywhere = "x catalog bobcat x catapult cat_1 x\n", "x xalog bobx x xapult x_1 x\n"
    by_case = "x catalog bobcat Cat catapult cat_1 x\n"
    path.write_text(text)
    word, f3, d = [(SHIFT, "Right")] * 3, (ALT, "F3"), (CTRL, "d")
    skip = [(CTRL, "k"), d]
    with start(v, home, [path], "w.txt", fresh=True) as app:
        app.wait("menus filled")

        def check(name, keys, want, content=text):
            put(v, content)
            v.key(CTRL, "a")
            v.key(CTRL, "v")
            sleep(0.1)
            v.key(CTRL, "Home")
            for k in keys:
                v.key(*k)
                sleep(0.05)
            v.key("x")
            app.save()
            assert path.read_text() == want, (name, path.read_text())
            v.key("Escape")

        lines = [(SHIFT, "Down"), (SHIFT, "Down"), (CTRL, SHIFT, "l")]
        mixed = "cat\ndog\ncatdog cat dog\n"
        for case in (
            ("caret", [f3], words), ("caret in a word", [("Right",), f3], words), ("twice", [f3, f3], everywhere),
            ("word", [*word, f3], everywhere), ("backwards", [("Right",)] * 3 + [(SHIFT, "Left")] * 3 + [f3], everywhere),
            ("part", [*word[1:], f3], everywhere.replace("x", "xt")), ("after Ctrl+D", [d, d, f3], everywhere),
            ("Ctrl+D from a caret", [d] * 5, words), ("Ctrl+D from a word", [*word] + [d] * 9, everywhere),
            ("part, Ctrl+D", [*word[1:]] + [d] * 6, everywhere.replace("x", "xt")), ("Ctrl+D, Escape, Ctrl+D", [d, ("Escape",)] + [d] * 5, words),
            ("only whole at first", [d, d, ("Escape",)] + [d] * 7, everywhere),
            # It goes round at the end, and skips the newest.
            ("round", [("Right",)] * 8 + [d] * 3, "x red x red_1 redo x\n", "red red Red red_1 redo red\n"),
            ("round, skip", [("Right",)] * 8 + [d] * 3 + skip, "red x x red_1 redo x\n", "red red Red red_1 redo red\n"),
            ("round, skip twice", [("Right",)] * 8 + [d] * 3 + skip * 2, "x red x red_1 redo x\n", "red red Red red_1 redo red\n"),
            ("skip from a caret", skip, "red x red\n", "red red red\n"), ("skip the last one", [d, d, *skip], "x red\n", "red red\n"), ("skip the only one", [d, *skip], "x x\n", "red x\n"),
            # Carets take their words first, and the last one goes on.
            ("carets, Ctrl+D", [(ALT, SHIFT, "Down"), d], "x\nx\ncatdog cat dog\n", mixed), ("carets, Ctrl+D twice", [(ALT, SHIFT, "Down"), d, d], "x\nx\ncatdog cat x\n", mixed),
            ("lines, Ctrl+D", [*lines, d], "x\nx\ncatx cat dog\n", mixed), ("overlapping, Ctrl+D", [*word[1:], d, d, d], "xx xa\n", "aaaa aaa\n"),
            ("blanks, Ctrl+D", [("Right",)] * 2 + [d, d], "axbxc  d\n", "a  b  c  d\n"), ("signs, Ctrl+D", [("Right",)] * 3 + [d], "a x b == c\n", "a == b == c\n"),
            ("signs on both sides", [("Right",)] * 2 + [d], "axb) (c)\n", "a (b) (c)\n"), ("line end, Ctrl+D", [("End",), d], "abxcd\n", "ab  \ncd\n"),
            # The last of several decides, and the others go.
            ("two carets", [(ALT, SHIFT, "Down"), f3], "cat\nx\ncatdog cat x\n", mixed),
            ("the other way", [("Down",), (ALT, SHIFT, "Up"), f3], "cat\nx\ncatdog cat x\n", mixed),
            ("two selections", [*lines, f3], "cat\nx\ncatx cat x\n", mixed),
            # Between words, a caret takes the blanks or the signs that part two words.
            ("blanks", [("Right",)] * 2 + [f3], "axbxc\n", "a  b  c\n"), ("signs", [("Right",)] * 2 + [f3], "axbxc == d\n", "a==b==c == d\n"),
            ("signs alone", [("Right",)] * 3 + [f3], "a =x= b == c\n", "a == b == c\n"), ("empty line", [f3], "x\n\nab\n", "\n\nab\n"),
            ("overlapping", [("Right",), *word[1:], f3], "xa b xa\n", "aaa b aaa\n"),
        ):
            check(*case)
        # The find bar's Aa makes it go by the case.
        v.key(CTRL, "f")
        sleep(0.2)
        for _ in range(3):
            v.key(SHIFT, "Tab")
        v.key("space")
        v.key("Escape")
        check("case, caret", [f3], by_case)
        check("case, word", [*word, f3], everywhere.replace(" x ", " Cat "))
        check("case, Ctrl+D", [d] * 4, by_case)
    print("whole_words: Alt+F3 and Ctrl+D as Sublime Text")


def undo_selection(v, home):
    """Ctrl+U takes back Ctrl+D and the other commands that add places, one at a time, and Ctrl+Shift+D goes to the copy below."""
    configure(home)
    path = home / "u.txt"
    path.write_text("\n")
    d, u, below, dup = (CTRL, "d"), (CTRL, "u"), (ALT, SHIFT, "Down"), (CTRL, SHIFT, "d")
    right, reds = ("Right",), "red red red red\n"
    three = "ab\ncd\nef\n"
    with start(v, home, [path], "u.txt", fresh=True) as app:
        app.wait("menus filled")
        for text, keys, want in (
            (reds, [d, d, d, u], "x x red red\n"), (reds, [right, d, d, d, u, u, u], "rxed red red red\n"), (reds, [d, d, d, u, d], "x x x red\n"),
            (reds, [d, d, (CTRL, "k"), d, u], "x x red red\n"), (reds, [right, (ALT, "F3"), u], "rxed red red red\n"),
            (three, [below, below, u], "xab\nxcd\nef\n"), (three, [(CTRL, "a"), (CTRL, SHIFT, "l"), u], "x"), (three, [(CTRL, "l"), (CTRL, "l"), u], "xcd\nef\n"),
            # After a move there is nothing to go back to, and whole words still are.
            (reds, [d, d, ("Escape",), ("End",), u], "red red red redx\n"), ("red red redo red\n", [d, d, d, u, d], "x x redo x\n"),
            ("abcd\nef\n", [right, dup], "abcd\naxbcd\nef\n"), ("abcd\nef\n", [dup], "abcd\nxabcd\nef\n"), ("abcd", [right, dup], "abcd\naxbcd"),
            ("abcd\n", [(CTRL, "End"), dup], "abcd\n\nx"), ("abcd\n", [right, (SHIFT, "Right"), (SHIFT, "Right"), dup], "abcxd\n"),
            (three, [(SHIFT, "Down"), dup], "ab\nxcd\nef\n"), (three, [right, below, dup], "ab\naxb\ncd\ncxd\nef\n"),
            ("red red\n", [d, d, right, dup], "red red\nredx red\nred redx\n"), ("abab\n", [(SHIFT, "Right"), (SHIFT, "Right"), d, dup], "abxabx\n"),
            ("abcd\n", [right, dup, (CTRL, "z")], "axbcd\n"),
        ):
            put(v, text)
            v.key(CTRL, "a")
            v.key(CTRL, "v")
            sleep(0.1)
            v.key(CTRL, "Home")
            for k in keys:
                v.key(*k)
                sleep(0.05)
            v.key("x")
            app.save()
            assert path.read_text() == want, (text, keys, path.read_text())
            v.key("Escape")
        app.wait("message There is no earlier selection to go back to.")
    print("undo_selection: Ctrl+U, and copies of lines and selections")


def lists(v, home):
    """In a list, one step past either end goes round, and Home and End go to the first and the last row."""
    configure(home, "theme=Nord\n")
    (home / "a.py").write_text("x = 1\n")
    with start(v, home, [home / "a.py"], "a.py", fresh=True) as app:
        app.wait("menus filled")

        def shown():
            return re.findall(r"^theme (?!written)(.*?)(?: read_us=.*)?$", app.text(), re.M)[-1]

        def press(want, *keys):
            v.key(*keys)
            wait_for(lambda: shown() == want, lambda: f"{shown()} after {keys}, not {want}", 5)

        command(v, "ui: select theme")
        app.wait("themes 16")
        names = sorted(p.stem for p in (Path(__file__).resolve().parents[1] / "data/themes").glob("*.ini"))
        first, last = names[0], names[-1]
        press(first, "Home")
        press(last, "Up")
        press(first, "Down")
        press(last, "End")
        press(first, "Down")
        press(names[8], "Next")
        press(first, "Prior")
        # A page stops at the end, and typing goes on in the field.
        press(last, "End")
        v.key("Next")
        sleep(0.2)
        assert shown() == last, shown()
        type_text(v, "nord")
        wait_for(lambda: shown() == "Nord", lambda: shown(), 5)
        v.key("Escape")
    print("lists: round at both ends, Home and End")


def match_look(v, home):
    """As in Sublime Text, the match a search is at is filled, with dark letters, and the others have a line around them."""
    configure(home)
    (home / "a.py").write_text("name = 1\nother = name\nlast = name\n")
    gold, teal, dark = (0xFA, 0xC7, 0x61), (0x5F, 0xB4, 0xB4), (0x33, 0x33, 0x33)

    def cells(row, column):
        """How many pixels around a word of four letters have each colour."""
        data = v.pixels((325 + column * 9, 38 + row * ROW, 38, ROW))
        pixels = [tuple(data[i:i + 3][::-1]) for i in range(0, len(data), 4)]
        return [sum(near(p, c, 4) for p in pixels) for c in (gold, teal, dark)]

    def filled(*want):
        places = ((0, 0), (1, 8), (2, 7))
        seen = [cells(*p) for p in places]
        return [s[0] > 300 for s in seen] == list(want), seen

    with start(v, home, [home / "a.py"], "a.py", fresh=True) as app:
        app.wait("minimap group=0 a.py at")
        v.key(CTRL, "d")
        v.key(CTRL, "f")
        wait_for(lambda: filled(True, False, False)[0], lambda: str(filled()), 4)
        sleep(0.3)
        one, two, three = filled()[1]
        assert one[2] > 5 and one[1] == 0, one
        assert two[1] > 60 and three[1] > 60 and two[0] == three[0] == 0, (two, three)
        v.key("Return")
        wait_for(lambda: filled(False, True, False)[0], lambda: str(filled()), 4)
        # Another place in the text, with the bar still there: all have only the line.
        v.click(600, 300)
        wait_for(lambda: filled(False, False, False)[0], lambda: str(filled()), 4)
        assert all(s[1] > 60 for s in filled()[1]), filled()
        v.key(CTRL, "f")
        v.key("Return")
        wait_for(lambda: True in [s[0] > 300 for s in filled()[1]], lambda: str(filled()), 4)
        v.key("Escape")
        wait_for(lambda: all(s[0] == s[1] == 0 for s in filled()[1]), lambda: str(filled()), 4)
    print("match_look: one filled, the others outlined, none after the search")


def scroll_marks(v, home):
    """As in Sublime Text, the matches are marked on the scrollbar for the whole file, and Ctrl+D and Alt+F3 go into the find bar."""
    configure(home)
    lines = [f"value_{i} = {i}" for i in range(2000)]
    for i in (2, 500, 1000, 1500):
        lines[i] = "zebra = 1"
    lines[700] = "zebras = 1"
    (home / "a.py").write_text("\n".join(lines) + "\n")
    (home / "b.txt").write_text("alpha beta gamma delta epsilon\n" * 130000)
    top, height = 37, 532 - 37  # Of the scrollbar, above the find bar.

    def rows(colour):
        column = v.pixels((796, top, 1, height))
        return [y for y in range(height) if near(column[4 * y:4 * y + 3][::-1], colour, 50)]  # Fainter over the handle.

    def at(*places):  # 2,001 lines, and the page that may follow the last one.
        return [int(line * height / 2022) for line in places]

    def shows(teal, gold):
        def same(seen, want):
            seen = [y for y in seen if y > 30]  # The handle is over the first ones.
            return len(seen) == len(want) and all(abs(a - b) <= 1 for a, b in zip(seen, want))
        wait_for(lambda: same(rows(TEAL), at(*teal)) and same(rows(GOLD), at(*gold)),
                 lambda: f"marked {rows(TEAL)} {rows(GOLD)}, wanted {at(*teal)} {at(*gold)}", 5)

    with start(v, home, [home / "a.py", home / "b.txt"], "b.txt", fresh=True) as app:
        v.key(ALT, "1")
        display.wait_window(v, "a.py")
        app.wait("minimap group=0 a.py at")
        shows([], [])
        v.key(CTRL, "f")
        sleep(0.3)
        type_text(v, "zebra")
        app.wait("find 1 of 5 matches")
        shows([500, 700, 1000, 1500], [])
        v.key("Return")
        shows([700, 1000, 1500], [500])
        # From a caret in the text: whole words only, in the find bar too.
        v.click(326 + 9, 47 + 11 * ROW)
        shows([500, 700, 1000, 1500], [])
        v.key(CTRL, "d")
        app.wait("find 2 of 4 matches")
        shows([1000, 1500], [500])
        v.key(CTRL, "d")
        app.wait("find 4 matches")
        shows([1500], [500, 1000])
        v.key(CTRL, "u")
        shows([1000, 1500], [500])
        v.key(ALT, "F3")  # Now it is selected, so this takes the longer word too.
        app.wait("find 5 matches")
        shows([], [500, 700, 1000, 1500])
        # Another word takes its place in the field.
        v.key(CTRL, "Home")
        v.key(CTRL, "d")
        app.wait("find 1 of 1 match")
        v.key("Escape")
        v.key("Escape")
        shows([], [])
        # The end of a long file is searched later, while the bar is there.
        v.key(ALT, "2")
        display.wait_window(v, "b.txt")
        v.key(CTRL, "f")
        sleep(0.3)
        v.key(CTRL, "a")
        type_text(v, "gamma")
        app.wait("find 1 of 130000 matches", timeout=20)
        wait_for(lambda: len(rows(TEAL)) > height - 60, lambda: f"only {len(rows(TEAL))} rows of {height}", 5)
    print("scroll_marks: matches on the scrollbar, the selected ones in gold, and the find bar follows Ctrl+D and Alt+F3")


def find_shows(v, home):
    """A match out of view comes to the middle, one in view stays, and a text that is not there leaves nothing marked."""
    configure(home)
    lines = [f"value_{i} = {i}\n" for i in range(600)]
    lines[300] = "house = 1\n"
    lines[305] = "mouse = 1\n"
    (home / "a.py").write_text("".join(lines))
    (home / "b.py").write_text("cat = 1\n")
    gold = (0xFA, 0xC7, 0x61)

    def ground(row, x):
        """The colour behind five letters."""
        data = v.pixels((x, 38 + row * ROW, 45, ROW))
        pixels = [tuple(data[i:i + 3][::-1]) for i in range(0, len(data), 4)]
        return max(set(pixels), key=pixels.count)

    with start(v, home, [home / "b.py", home / "a.py"], "a.py", fresh=True) as app:
        app.wait("minimap group=0 a.py at")
        v.key(CTRL, "f")
        sleep(0.3)
        type_text(v, "house")
        app.wait("find 1 of 1 match")
        sleep(0.3)
        first = first_line(app)
        assert 286 <= first <= 292, first  # Some 22 lines are in view.
        assert near(ground(300 - first, 325), gold, 4), ground(300 - first, 325)
        # One in view does not move the text.
        v.key(CTRL, "a")
        type_text(v, "mouse")
        app.wait("find 1 of 1 match", count=2)
        sleep(0.3)
        assert first_line(app) == first, (first_line(app), first)
        v.key(CTRL, "a")
        type_text(v, "house")
        app.wait("find 1 of 1 match", count=3)
        # Another tab has the next text, and the first one does not.
        v.key(ALT, "1")
        display.wait_window(v, "b.py")
        v.key(CTRL, "f")
        sleep(0.2)
        v.key(CTRL, "a")
        type_text(v, "cat")
        app.wait("find 1 of 1 match", count=4)
        v.key(ALT, "2")
        display.wait_window(v, "a.py")
        assert "message Unable to find cat" not in app.text()
        v.key("F3")
        app.wait("message Unable to find cat")
        sleep(0.4)
        assert first_line(app) == first, (first_line(app), first)
        # Neither filled nor selected: as the empty part of its line.
        assert ground(300 - first, 325) == ground(300 - first, 500), "house is still marked"
        # The list of messages is not filled with these.
        assert "note [] Unable" not in app.text()
        v.key("Escape")
    print("find_shows: in the middle, still when in view, and nothing marked for a text that is not there")


def one_escape(v, home):
    """One Escape hides the find bar, also with the card of a name under the mouse, or after Find in Files."""
    python_settings(home, type_checker="none", ruff="false")
    (home / "a.py").write_text("def here(x, y=1):\n    return x\n\n\n" + "here(3)\n" * 30)
    with start(v, home, [home / "a.py"], "a.py", fresh=True) as app:
        app.wait("minimap group=0 a.py at")
        app.wait("italics on")
        sleep(0.6)
        height = geometry(v, "a.py")[1]

        def bar():
            return v.pixels((4, height - 48, 1, 1))

        none = bar()
        v.move(120, 300)
        for case in "alone", "card", "files":
            if case == "files":
                v.move(120, 300)
                v.key(CTRL, SHIFT, "f")
                sleep(0.4)
            v.key(CTRL, "f")
            sleep(0.3)
            type_text(v, "x")
            if case == "card":
                v.move(326 + 22, 38 + 4 * ROW + 11)
                sleep(0.05)
                v.move(326 + 18, 38 + 4 * ROW + 11)
                app.wait("hover shown")
            assert bar() != none, case
            v.key("Escape")
            wait_for(lambda: bar() == none, f"{case}: the bar is still there", 3)
    print("one_escape: alone, with a card, and after Find in Files")


def tab_minimaps(v, home):
    """The minimap is shown or hidden for one tab, which is remembered; the settings say how a file opens."""
    configure(home, "minimap=true\n\n[LaTeX]\nminimap=false\n")
    for name in "a.py", "b.py", "c.tex":
        (home / name).write_text("words = 1\n" * 30)

    def at(app):
        lines = [line for line in app.text().splitlines() if line.startswith(("minimap hidden", "minimap group=0")) and "first=" not in line]
        return "hidden" if lines and "hidden" in lines[-1] else lines[-1].split()[2] if lines else ""

    with start(v, home, [home / "a.py", home / "b.py"], "b.py", fresh=True) as app:
        app.wait("minimap group=0 b.py at")
        command(v, "toggle minimap")
        wait_for(lambda: at(app) == "hidden", lambda: at(app), 4)
        for key, want in (("1", "a.py"), ("2", "hidden"), ("1", "a.py")):
            v.key(ALT, key)
            wait_for(lambda: at(app) == want, lambda: f"{at(app)}, not {want}", 4)  # noqa: B023
        v.key(ALT, "2")
        sleep(1)
        v.key(CTRL, "q")
        assert app.process.wait(timeout=10) == 0
    with start(v, home, title="b.py") as app:
        sleep(1)
        assert at(app) in ("", "hidden"), at(app)
        v.key(ALT, "1")
        wait_for(lambda: at(app) == "a.py", lambda: at(app), 4)
        v.key(CTRL, "q")
        assert app.process.wait(timeout=10) == 0
    with start(v, home, [home / "c.tex"], "c.tex", name="tex", fresh=True) as app:
        sleep(1)
        assert at(app) in ("", "hidden"), at(app)
        command(v, "toggle minimap")
        wait_for(lambda: at(app) == "c.tex", lambda: at(app), 4)
    print("tab_minimaps: per tab, after a restart, and by the settings of a language")


def lost_selection(v, home):
    """The selected text can be read when another program has the selection of the desktop, and in a search."""
    configure(home)
    (home / "a.py").write_text("name = 'value'\n")
    spot = (326, 40, 40, 18)

    def back():
        data = v.pixels(spot)
        pixels = [data[i:i + 3][::-1] for i in range(0, len(data), 4)]
        return max(set(pixels), key=pixels.count)

    with start(v, home, [home / "a.py"], "a.py", fresh=True) as app:
        app.wait("minimap group=0 a.py at")
        v.key(CTRL, "d")
        sleep(0.4)
        mine = back()
        assert luminance(mine) < 110, mine
        put(v, b"other", "primary")
        sleep(0.4)
        assert back() == mine, (back(), mine)
        v.key(CTRL, "f")
        wait_for(lambda: near(back(), (0xFA, 0xC7, 0x61), 3), lambda: str(back()), 3)
        v.key("Return")
        v.key("Escape")
        sleep(0.4)
        assert back() == mine, (back(), mine)
        put(v, b"again", "primary")
        sleep(0.4)
        assert luminance(back()) < 125, back()
    print("lost_selection: the colour of the selection stays dark behind the text")


def beside(v, home):
    """Ctrl+click on tabs shows them side by side, each to type in, until one is chosen alone; they come back after a restart."""
    configure(home)
    files = []
    for name in ("a.txt", "b.txt", "c.txt", "d.txt"):
        file = home / name
        file.write_text("".join(f"{name} line {i}\n" for i in range(1, 120)))
        files.append(file)
    middles = (25, 105, 185, 262)  # Of the tabs, without the side bar.

    def says(app, want):
        wait_for(lambda: re.findall(r"^beside (.*)$", app.text(), re.M)[-1:] == [want], lambda: f"{want}: {app.text()[-1500:]}")
        sleep(0.2)

    def ctrl_click(tab):
        display.press(v.d, v.codes[CTRL], 1, 0)
        v.click(middles[tab], 20)
        display.press(v.d, v.codes[CTRL], 0, 0)
        display.sync(v.d, 0)

    def saved(app, file, start):
        v.key(CTRL, "s")
        wait_for(lambda: file.read_text().startswith(start), lambda: f"{file.name}: {file.read_text()[:30]!r}")

    with start(v, home, files, "d.txt", fresh=True) as app:
        sleep(0.5)
        v.key(CTRL, "k")
        v.key(CTRL, "b")
        sleep(0.4)
        ctrl_click(0)
        says(app, "group=0 tabs=1,4 front=1")
        type_text(v, "x")
        saved(app, files[0], "xa.txt")
        v.click(600, 200)  # Into the text at the right.
        says(app, "group=0 tabs=1,4 front=4")
        v.key(CTRL, "Home")
        type_text(v, "y")
        saved(app, files[3], "yd.txt")
        assert files[0].read_text().startswith("xa.txt"), files[0].read_text()[:20]
        ctrl_click(1)
        says(app, "group=0 tabs=1,2,4 front=2")
        ctrl_click(1)  # Takes it away.
        says(app, "group=0 tabs=1,4 front=4")
        ctrl_click(2)
        says(app, "group=0 tabs=1,3,4 front=3")
        v.key(CTRL, "w")  # The others stay, and the one used last has the focus.
        says(app, "group=0 tabs=1,4 front=4")  # Written just before the third goes, so with its old number.
        display.wait_window(v, "d.txt")
        v.key(CTRL, "q")
        app.process.wait(timeout=10)
    with start(v, home, [], "d.txt") as app:
        says(app, "group=0 tabs=1,3 front=3")
        v.click(middles[0], 20)
        says(app, "group=0 tabs=none front=1")
    print("beside: tabs side by side take text each, close one by one, come back and end with a click")


def gone_files(v, home):
    """A tab whose file another program deleted says so, asks before it closes and lasts through a restart."""
    configure(home)
    proj = home / "proj"
    proj.mkdir()
    a, b = proj / "a.txt", proj / "b.txt"
    a.write_text("text of a\n")
    b.write_text("text of b\n")

    def gone(app, file, yes):
        wait_for(lambda: re.findall(rf"^gone {file.name} (\d)", app.text(), re.M)[-1:] == [str(int(yes))], lambda: app.text()[-1500:])
        sleep(0.3)

    def marked():
        return any("* " in title for title in display.titles(v))

    with start(v, home, [proj, a, b], "b.txt", fresh=True) as app:
        app.wait("tree fill rel= rows=2")
        sleep(0.5)
        b.unlink()
        gone(app, b, True)
        assert marked(), display.titles(v)
        b.write_text("another\n")  # The tab follows it, as it had no changes.
        gone(app, b, False)
        wait_for(lambda: app.clipboard() == b"another\n", lambda: app.clipboard())
        assert not marked(), display.titles(v)
        # Save All writes what has changes, and does not bring a file back under its old name.
        b.rename(proj / "c.txt")
        gone(app, b, True)
        v.key(ALT, "1")
        display.wait_window(v, "a.txt")
        v.key(CTRL, "Home")
        type_text(v, "x")
        command(v, "save all")
        app.wait("save all left out=1")
        app.wait("message b.txt was deleted or moved on disk, so Save All did not write it.")
        assert sorted(f.name for f in proj.iterdir()) == ["a.txt", "c.txt"] and a.read_text() == "xtext of a\n", list(proj.iterdir())
        v.key(ALT, "2")
        display.wait_window(v, "b.txt")
        assert marked(), display.titles(v)
        app.save()
        assert b.read_text() == "another\n" and not marked(), display.titles(v)
        b.unlink()
        gone(app, b, True)
        v.key(CTRL, "w")
        app.wait("dialog Save “b.txt” before closing?")
        sleep(0.4)
        v.key("Escape")
        sleep(0.4)
        v.key(CTRL, "q")
        app.process.wait(timeout=10)
    with start(v, home, [], "b.txt") as app:
        gone(app, b, True)
        assert app.clipboard() == b"another\n", app.clipboard()
        command(v, "save all")
        app.wait("save all left out=1")
        assert not b.exists()
        command(v, "close tabs with deleted")
        display.wait_window(v, "a.txt")
        assert "dialog Save" not in app.text() and not b.exists(), app.text()[-1500:]
    print("gone_files: marked, followed when they come back, saved again, kept after a restart and closed")


def in_selection(v, home):
    """The find bar keeps to the text that was selected: counting, stepping, replacing and selecting, also after Undo."""
    configure(home)
    f, other = home / "a.txt", home / "b.txt"
    text = "foo 1\nfoo 2\nfoo 3\nfoo 4\nfoo 5\n"
    f.write_text(text)
    other.write_text("foo\n")

    def last(app, pattern, want):
        wait_for(lambda: re.findall(pattern, app.text(), re.M)[-1:] == [want], lambda: f"{want}: {app.text()[-1500:]}")

    def lines(first, count):
        """Selects whole lines, up to the start of the next one."""
        v.key(CTRL, "g")
        type_text(v, str(first))
        v.key("Return")
        sleep(0.15)
        for _ in range(count):
            v.key(SHIFT, "Down")

    def fill(find, replace):
        put(v, find)
        v.key(CTRL, "a")
        v.key(CTRL, "v")
        sleep(0.2)
        v.key("Tab")
        put(v, replace)
        v.key(CTRL, "a")
        v.key(CTRL, "v")
        sleep(0.2)

    def undone(app):
        v.key("Escape")
        for _ in range(3):
            v.key(CTRL, "z")
        v.key(CTRL, "s")
        wait_for(lambda: f.read_text() == text, lambda: f.read_text())

    def saved(want):
        v.key(CTRL, "s")
        wait_for(lambda: f.read_text() == want, lambda: f"{want!r}: {f.read_text()!r}")

    with start(v, home, [other, f], "a.txt", fresh=True) as app:
        sleep(0.4)
        v.key(CTRL, "h")
        sleep(0.3)
        v.key(ALT, "l")
        app.wait("message Select some text first")
        v.key("Escape")
        # Typing in the field goes to a match, and what was selected before counts.
        lines(2, 2)
        v.key(CTRL, "h")
        sleep(0.3)
        type_text(v, "foo")
        last(app, r"^find (?:again )?(.*) at=", "2 of 5 matches")
        v.key(ALT, "l")
        last(app, r"^in selection (.*)$", "6-18")
        last(app, r"^find (?:again )?(.*) at=", "1 of 2 matches")
        for want in ("2 of 2 matches", "1 of 2 matches"):
            v.key("Return")
            last(app, r"^find (?:again )?(.*) at=", want)
        v.key(SHIFT, "Return")
        last(app, r"^find (?:again )?(.*) at=", "2 of 2 matches")
        v.key("Tab")
        type_text(v, "barbar")
        v.key(CTRL, ALT, "Return")
        app.wait("message Replaced 2 matches in the selection.")
        last(app, r"^in selection (.*)$", "6-24")
        saved("foo 1\nbarbar 2\nbarbar 3\nfoo 4\nfoo 5\n")
        v.key("Tab")
        v.key("Return")
        app.wait("message Unable to find foo in the selection")
        # The text that came in belongs to it, and so does what Undo brings back.
        type_text(v, "x")
        v.key("BackSpace")
        v.key("Tab")
        v.key(CTRL, "a")
        # Another tab has none, and this one keeps it.
        v.key(ALT, "1")
        display.wait_window(v, "b.txt")
        v.key(ALT, "2")
        display.wait_window(v, "a.txt")
        sleep(0.5)
        v.click(600, 300)
        sleep(0.2)
        v.key(CTRL, "z")
        last(app, r"^in selection (.*)$", "6-18")
        sleep(0.4)
        v.key(CTRL, "h")
        sleep(0.3)
        fill("foo", "z")
        last(app, r"^find (?:again )?(.*) at=", "1 of 2 matches")
        v.key(CTRL, ALT, "Return")
        saved("foo 1\nz 2\nz 3\nfoo 4\nfoo 5\n")
        undone(app)
        # One at a time, and a longer text at the very start.
        lines(2, 2)
        v.key(CTRL, "h")
        sleep(0.3)
        fill("foo 2", "long foo 2")
        v.key(ALT, "l")
        last(app, r"^in selection (.*)$", "6-18")
        v.key("Return")
        saved("foo 1\nlong foo 2\nfoo 3\nfoo 4\nfoo 5\n")
        v.key("Tab")
        fill("foo", "x")
        last(app, r"^find (?:again )?(.*) at=", "1 of 2 matches")
        undone(app)
        # Regular expressions: the start of the line after the selection is not in it, and a match ends with it.
        lines(2, 2)
        v.key(CTRL, "h")
        sleep(0.3)
        v.click(66, 520)
        sleep(0.2)
        fill("^", "# ")
        v.key(ALT, "l")
        last(app, r"^find (?:again )?(.*) at=", "1 of 2 matches")
        v.key(CTRL, ALT, "Return")
        saved("foo 1\n# foo 2\n# foo 3\nfoo 4\nfoo 5\n")
        undone(app)
        lines(3, 0)
        v.key("Right")
        for _ in range(3):
            v.key(SHIFT, "Right")
        v.key(CTRL, "h")
        sleep(0.3)
        fill(r"(\w.*)", r"<\1>")
        v.key(ALT, "l")
        last(app, r"^in selection (.*)$", "13-16")
        last(app, r"^find (?:again )?(.*) at=", "1 of 1 match")
        v.key("Return")
        saved("foo 1\nfoo 2\nf<oo >3\nfoo 4\nfoo 5\n")
        undone(app)
        # Several pieces, and all matches in them.
        lines(2, 0)
        v.key(CTRL, ALT, "Down")
        v.key(SHIFT, "End")
        v.key(CTRL, "h")
        sleep(0.3)
        fill(r"o\b|\d$", "0")
        v.key(ALT, "l")
        last(app, r"^in selection (.*)$", "6-11 12-17")
        last(app, r"^find (?:again )?(.*) at=", "1 of 4 matches")
        v.key(ALT, "Return")
        app.wait("message 4 selections")
        type_text(v, "_")
        saved("foo 1\nfo_ _\nfo_ _\nfoo 4\nfoo 5\n")


def open_beside(v, home):
    """Shift+Enter in Go to File shows the file beside those that were there, and Enter alone."""
    configure(home)
    p = home / "proj"
    p.mkdir()
    for name in ("alpha.txt", "beta.txt", "gamma.txt", "delta.txt", "omega.txt"):
        (p / name).write_text("".join(f"{name} line {i}\n" for i in range(1, 120)))

    def says(app, want):
        wait_for(lambda: re.findall(r"^beside (.*)$", app.text(), re.M)[-1:] == [want], lambda: f"{want}: {app.text()[-1500:]}")
        sleep(0.2)

    def go(app, name, *keys, rest=0.0):
        v.key(CTRL, "p")
        sleep(0.2)
        type_text(v, name)
        sleep(rest)
        v.key(*keys)

    with start(v, home, [p, p / "alpha.txt"], "alpha.txt", fresh=True) as app:
        sleep(0.8)
        go(app, "beta", SHIFT, "Return", rest=0.5)  # Its preview is there already,
        says(app, "group=0 tabs=1,2 front=2")
        display.wait_window(v, "beta.txt")
        type_text(v, "x")
        v.key(CTRL, "s")
        wait_for(lambda: (p / "beta.txt").read_text().startswith("xbeta"), "not typed in beta.txt")
        go(app, "gamma:50", SHIFT, "Return")  # or not yet.
        display.wait_window(v, "gamma.txt")
        sleep(0.5)
        type_text(v, "y")
        v.key(CTRL, "s")
        wait_for(lambda: "\nygamma.txt line 50\n" in (p / "gamma.txt").read_text(), "not typed at line 50")
        go(app, "alpha", SHIFT, "Return", rest=0.4)  # One of them.
        says(app, "group=0 tabs=1,2,3 front=1")
        v.key(CTRL, "p")
        sleep(0.2)
        type_text(v, "delta")
        sleep(0.4)
        v.key("Escape")
        display.wait_window(v, "alpha.txt")
        says(app, "group=0 tabs=1,2,3 front=1")
        go(app, "delta", "Return")
        display.wait_window(v, "delta.txt")
        says(app, "group=0 tabs=none front=4")
        # A file that another pane shows gets a tab here too.
        v.key(ALT, SHIFT, "2")
        sleep(0.4)
        v.key(CTRL, "2")
        sleep(0.2)
        go(app, "omega", "Return", rest=0.5)
        display.wait_window(v, "omega.txt")
        v.key(CTRL, "1")
        sleep(0.3)
        go(app, "omega", SHIFT, "Return", rest=0.3)
        wait_for(lambda: re.search(r"^group=0 tabs=(\d),(\d) front=\2$", re.findall(r"^beside (.*)$", app.text(), re.M)[-1]), lambda: app.text()[-1500:])


def preview_elsewhere(v, home):
    """Go to File shows a file where it is open, and the pane there gets its tab back; so does the one it began in."""
    configure(home)
    p = home / "proj"
    p.mkdir()
    for name in ("alpha.txt", "beta.txt", "gamma.txt", "delta.txt"):
        (p / name).write_text(f"{name}\n" * 40)

    def look(name):
        v.key(CTRL, "a")
        type_text(v, name)
        sleep(0.45)

    def front(pane, title):
        v.key(CTRL, str(pane))
        display.wait_window(v, title)

    with start(v, home, [p, p / "alpha.txt"], "alpha.txt", fresh=True) as app:
        sleep(0.8)
        v.click(100, 85)  # In the side bar: a preview, which Escape leaves as it was.
        display.wait_window(v, "beta.txt")
        v.key(CTRL, "p")
        sleep(0.5)
        v.key("Escape")
        sleep(0.4)
        display.wait_window(v, "beta.txt")
        type_text(v, "x")
        v.key(CTRL, "s")
        wait_for(lambda: (p / "beta.txt").read_text().startswith("xbeta"), "beta.txt was closed")
        v.key(ALT, SHIFT, "2")
        sleep(0.4)
        v.key(CTRL, "2")
        v.key(CTRL, "p")
        look("gamma")
        v.key("Return")
        display.wait_window(v, "gamma.txt")
        # The first pane shows beta.txt, and alpha.txt behind it.
        v.key(CTRL, "p")
        look("alpha")
        v.key("Escape")
        app.wait("pane 0 back to beta.txt")
        display.wait_window(v, "gamma.txt")
        front(1, "beta.txt")
        front(2, "gamma.txt")
        # From one kind of preview to the other, and there.
        v.key(CTRL, "p")
        look("alpha")
        look("delta")
        look("alpha")
        v.key("Return")
        display.wait_window(v, "alpha.txt")
        front(2, "gamma.txt")
        front(1, "alpha.txt")
        # Here too, though it was shown there first.
        front(2, "gamma.txt")
        v.key(CTRL, "p")
        look("beta")
        v.key(SHIFT, "Return")
        display.wait_window(v, "beta.txt")
        wait_for(lambda: re.findall(r"^beside (group=1 .*)$", app.text(), re.M)[-1:] == ["group=1 tabs=2,3 front=3"], lambda: app.text()[-1500:])
        front(1, "alpha.txt")


TESTS = [in_selection, open_beside, preview_elsewhere, beside, gone_files, match_look, scroll_marks, find_shows, one_escape, undo_selection, tab_minimaps, lists, lost_selection, copy_selections, touching, whole_words, unlisted_keys, open_files, close_commands, themes, theme_files, zoom_keys, jump_back, syntax_click, find_field, results_overview, follow_file, sidebar_font, problem_list, markdown_page, added_folders, changes, side_bar_icons, defaults, minimap_bottom, empty_group, panes, unselected_page, presets, tab_bar, tab_drag, tab_slot, quick_quit, dirty_tab, escape_panel, ibus_click, folder_tree, delete_file, about, menu_contrast, messages, sidebar_and_menu, marks, count_follows, bar_buttons, bar_items, steady_bar, search_history, find_leftovers, expressions, counted, many_carets, counted_places, dense_carets, file_drop, scroll_end, word_marks, tree_rows]


def run():
    wanted = set(sys.argv[1:])
    for test in TESTS:
        if wanted and test.__name__ not in wanted:
            continue
        with desktop() as (v, home):
            v.env.update(STC_TRACE="1")
            print(test.__name__, flush=True)
            test(v, home)
    print("Window tests passed")


if __name__ == "__main__":
    run()
