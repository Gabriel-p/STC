"""Project files: a window for each NAME.project.stc, side by side.

save_and_reopen makes a project of a window and brings all of it back from the
file. side_by_side has two projects and the plain window open at once, with
unsaved text, and checks that each request reaches the right one. The others
move, copy, damage and change project files, and end projects without warning.
"""

import os
import re
import shutil
import signal
import subprocess as sp
import sys
from pathlib import Path

from editor import APP, CTRL, clock, desktop, sleep, wait_for
from project import command
from python import titles
from workflow import ALT, App, configure, journals, start, type_text

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "bench"))
import display  # noqa: E402
from display import wait_window  # noqa: E402

ALT = "Alt_L"


def shown(v, title):
    """Whether a window with this title is on the screen."""
    out = sp.run(["xwininfo", "-root", "-tree"], env=v.env, capture_output=True, text=True).stdout
    return bool(re.search(r'"(\* )?(~?/([^"]*/)?)?' + re.escape(title), out))  # With or without the folder.


def focus(v, title):
    """Gives a window the keys once it is on the screen; before, that is an X error."""
    def viewable():
        out = sp.run(["xwininfo", "-root", "-tree"], env=v.env, capture_output=True, text=True).stdout
        ids = [line.split()[0] for line in out.splitlines() if title in line]
        return ids and "IsViewable" in sp.run(["xwininfo", "-id", ids[0]], env=v.env, capture_output=True, text=True).stdout

    wait_for(viewable, lambda: f"no window {title}", 10)
    wait_window(v, title)
    sleep(0.15)


def dialog(v, title, path):
    """Types a path in the file dialog that has just opened."""
    focus(v, title)
    sleep(0.4)
    v.key(CTRL, "a")
    type_text(v, str(path))
    sleep(0.5)
    v.key("Delete")  # What the box completed.
    v.key("Return")
    sleep(0.2)


def save_as(v, app, path):
    command(v, "save project as")
    app.wait("dialog project save")
    dialog(v, "Save Project As", path)


def pid_of(v, project):
    """The process that shows a project, by the lock on its open mark."""
    for name in os.listdir("/proc"):
        if not name.isdigit():
            continue
        try:
            links = [os.readlink(f"/proc/{name}/fd/{fd}") for fd in os.listdir(f"/proc/{name}/fd")]
        except OSError:
            continue
        for link in links:
            if link.endswith("/open") and "/projects/" in link and link.startswith(v.env["HOME"]):
                if Path(link).read_text().split("\n")[0] == str(project):
                    return int(name)
    return 0


def gone(pid):
    try:
        return Path(f"/proc/{pid}/stat").read_text().split(")")[-1].split()[0] == "Z"
    except OSError:
        return True


def run_stc(v, home, *args, ok=0):
    """A launch that hands over to a running window, or fails."""
    with (home / "more").open("a") as log:
        assert sp.run([APP, *args], env=v.env, cwd=home, stderr=log, timeout=10).returncode == ok


def make(home, name, files):
    folder = home / name
    for file, text in files.items():
        (folder / file).parent.mkdir(parents=True, exist_ok=True)
        (folder / file).write_text(text)
    return folder


def save_and_reopen(v, home):
    configure(home)
    paper = make(home, "paper", {"main.py": "a = 1\nb = 2\nc = 3\n", "src/tools.py": "t = 1\n"})
    shared = make(home, "shared", {"data.py": "d = 1\n"})
    state = home / ".local/state/stc"
    file = paper / "paper.project.stc"
    with start(v, home, [paper, paper / "main.py"], "main.py (paper)", fresh=True) as app:
        app.wait("load main.py")
        run_stc(v, home, paper / "src/tools.py")
        app.wait("load tools.py")
        command(v, "new pane right")
        v.key(CTRL, "2")
        sleep(0.1)
        run_stc(v, home, shared / "data.py")
        app.wait("load data.py")
        v.key(CTRL, "n")
        sleep(0.2)
        type_text(v, "unsaved words")
        # The name gets its extension, and the title the project's name.
        save_as(v, app, paper / "paper")
        app.wait(f"project taken {file}")
        app.wait("message Saved as")
        focus(v, "(paper) - STC")
        text = file.read_text()
        assert text.startswith("# An STC project."), text
        assert "\nformat=1\n" in text and "\nfolder=.\n" in text, text
        assert "\npath=main.py\n" in text and "\npath=src/tools.py\n" in text, text
        assert f"\npath={shared}/data.py\n" in text, text
        # Its unsaved text moved to the project's own folder, and the plain
        # session keeps no tabs.
        assert not list((state / "recovery").glob("*/*.meta")), list(state.rglob("*"))
        plain = (state / "session.ini").read_text()
        assert "main.py" not in plain.split("[history]")[0] and "folder=" not in plain, plain
        assert "folders=" in plain, plain
        # It is kept up to date without being asked.
        type_text(v, " and more")
        run_stc(v, home, file, paper / "main.py")  # The same window takes it.
        app.wait("frame ", count=1)
        focus(v, "main.py (paper) - STC")
        v.key(CTRL, "Home")
        v.key("Down")
        v.key("Down")
        v.key("End")
        app.wait("project saved paper.project.stc", timeout=8)
        v.key(CTRL, "q")
        assert app.process.wait(timeout=10) == 0
    kept = file.read_text()
    assert len(list(state.glob("projects/*/recovery/*/*.meta"))) == 1

    # Plain STC starts without the project's tabs.
    with start(v, home, ["--no-project"], "untitled - STC", name="plain") as app:
        app.wait("session restored=0 recovered=0 missing=0")
        v.key(CTRL, "q")
        assert app.process.wait(timeout=10) == 0

    with start(v, home, [file], "main.py (paper) - STC", name="again") as app:
        app.wait("session restored=1 recovered=0 missing=0 crashed=0")
        app.wait("index files=")
        sleep(0.4)
        type_text(v, "3")  # The caret was at the end of line 3.
        assert app.clipboard() == b"a = 1\nb = 2\nc = 33\n"
        v.key(CTRL, "z")
        focus(v, "main.py (paper) - STC")
        with (home / "more").open("a") as log:  # A plain window beside it.
            other = sp.Popen([APP, "--no-project", shared / "data.py"], env=v.env, cwd=home, stderr=log)
        wait_for(lambda: shown(v, "data.py - STC"), "no plain window", 10)
        focus(v, "data.py - STC")
        v.key(CTRL, "q")
        assert other.wait(timeout=10) == 0
        focus(v, "main.py (paper) - STC")
        tabs = re.findall(r"^tabs=(.*)$", file.read_text(), re.M)
        assert len([t for t in tabs if t]) == 2, tabs
        v.key(CTRL, "q")
        assert app.process.wait(timeout=10) == 0
    # Opening and closing it changed nothing but what was done.
    drop = lambda text: re.sub(r"(?m)^(states|recent|width|height|sidebar_width)=.*$", "", text)
    assert drop(file.read_text()) == drop(kept), (file.read_text(), kept)
    print("save_and_reopen: folders, panes, tabs, caret and unsaved text")


def terminals(v, home):
    """The terminals of a project come back with it: folders, names, the one in front, and whether they show."""
    configure(home)
    v.env["SHELL"] = "/bin/bash"
    (home / ".bashrc").write_text("PS1='$ '\n")
    (home / ".hushlogin").touch()
    paper = make(home, "paper", {"main.py": "a = 1\n", "src/tools.py": "t = 1\n"})
    file = paper / "paper.project.stc"
    shells = lambda app: re.findall(r"terminal started pid=\d+ folder=(.*)", app.text())

    def section():
        return file.read_text().partition("[terminals]\n")[2].partition("\n\n")[0]

    def quits(app):
        v.key(CTRL, "1")
        v.key(CTRL, "q")
        assert app.process.wait(timeout=10) == 0
        assert "CRITICAL" not in app.text(), app.text()[-1500:]

    with start(v, home, [paper, paper / "main.py"], "main.py (paper)", fresh=True) as app:
        app.wait("load main.py")
        save_as(v, app, paper / "paper")
        app.wait("message Saved as")
        focus(v, "main.py (paper) - STC")
        assert "[terminals]" not in file.read_text()
        v.key(CTRL, "t")
        app.wait("terminal started")
        command(v, "terminal change name")
        app.wait("prompt Change Name")
        sleep(0.3)
        type_text(v, "my tests\n")
        app.wait("terminal name my tests")
        command(v, "new terminal")
        app.wait("terminal started", count=2)
        sleep(0.3)
        type_text(v, "cd src\n")
        app.wait("terminal name src")
        command(v, "new terminal")
        app.wait("terminal started", count=3)
        sleep(0.3)
        type_text(v, "cd /usr/share\n")
        app.wait("terminal name share")
        # Kept in the file a moment later, not only when it closes.
        wait_for(lambda: "folders=.;src;/usr/share;" in section(), section, 8)
        assert "names=my tests;;;" in section() and "active=2" in section() and "shown=true" in section(), section()
        quits(app)
    kept = section()

    # They are there again, without the keyboard, and only the shell in front runs.
    with start(v, home, [file], "main.py (paper) - STC", name="again") as app:
        app.wait("terminals back count=3 front=2")
        app.wait("terminal started")
        app.wait("start guard cleared")
        assert "libvte" in Path(f"/proc/{app.process.pid}/maps").read_text()
        assert app.text().index("frame ") < app.text().index("terminals back"), "before the first frame"
        sleep(0.4)
        type_text(v, "3")
        assert app.clipboard() == b"3a = 1\n", app.clipboard()
        v.key(CTRL, "z")
        assert shells(app) == ["/usr/share"], shells(app)
        assert section() == kept, section()
        # The end of the shell in front starts the one that comes there.
        v.key(CTRL, "t")
        app.wait("panel hidden")
        v.key(CTRL, "t")
        sleep(0.3)
        v.key(CTRL, "d")
        app.wait("terminal closed count=2")
        app.wait("terminal started", count=2)
        assert shells(app)[1] == str(paper / "src"), shells(app)
        v.key(CTRL, "t")
        app.wait("panel hidden", count=2)
        quits(app)
    assert "folders=.;src;\n" in section() and "shown=false" in section(), section()

    # Hidden ones wait, and cost nothing before they are asked for. One folder went meanwhile.
    (paper / "src").rename(paper / "code")
    with start(v, home, [file], "main.py (paper) - STC", name="hidden") as app:
        app.wait("start guard cleared")
        sleep(0.5)
        assert "terminals back" not in app.text()
        assert "libvte" not in Path(f"/proc/{app.process.pid}/maps").read_text()
        type_text(v, "5")
        sleep(2.5)
        assert "folders=.;src;\n" in section(), section()
        v.key(CTRL, "z")
        v.key(CTRL, "t")
        app.wait("terminals back count=2 front=1")
        app.wait("terminal started")
        assert shells(app) == [str(paper)], shells(app)
        command(v, "terminal close all tabs")
        app.wait("terminal closed count=0 all=2")
        quits(app)
    assert "[terminals]" not in file.read_text()

    # A window without a project keeps its own.
    with start(v, home, ["--no-project"], "untitled - STC", name="plain") as app:
        app.wait("start guard cleared")
        v.key(CTRL, "t")
        app.wait("terminal started")
        sleep(0.3)
        type_text(v, "cd /usr\n")
        app.wait("terminal name usr")
        quits(app)
    with start(v, home, ["--no-project"], "untitled - STC", name="plain2") as app:
        app.wait("terminal started")
        assert shells(app) == ["/usr"], shells(app)
        quits(app)
    print("terminals: folders, names, the one in front and whether they show; shells start when seen")


def side_by_side(v, home):
    configure(home)
    one = make(home, "one", {"a.py": "one = 1\n", "x.py": "x = 1\n"})
    two = make(home, "two", {"b.py": "two = 2\n", "deep/y.py": "y = 1\n"})
    files = {}
    for folder, name in ((one, "a.py"), (two, "b.py")):
        files[folder] = folder / f"{folder.name}.project.stc"
        files[folder].write_text(f"[project]\nformat=1\nfolder=.\n[window]\ncolumns=1\n[group 0]\ntabs=buffer 1;\n"
                                 f"states=0,0,0,0,1;\nactive=0\n[buffer 1]\npath={name}\n")
    with start(v, home, [files[one]], "a.py (one) - STC", fresh=True) as app:
        app.wait("load a.py")
        v.key(CTRL, "End")
        type_text(v, "edit one")
        # From the command palette's file list to a second window.
        command(v, "open project")
        app.wait("dialog project open")
        focus(v, "Open Project")
        sleep(0.4)
        v.key(CTRL, "l")
        dialog(v, "Open Project", files[two])
        app.wait(f"project launch {files[two]}")
        focus(v, "b.py (two) - STC")
        app.wait("load b.py")
        v.key(CTRL, "End")
        type_text(v, "edit two")
        # And the plain window beside them.
        for name in ("notes.txt", "other.txt", "third.txt"):
            (home / name).write_text("n\n")
        with start(v, home, ["--no-project", home / "notes.txt"], "notes.txt - STC", name="plain") as plain:
            wait_for(lambda: len(journals(home)) == 2, lambda: str(journals(home)))
            assert "recovered=0" in plain.text(), plain.text()  # Not the projects' text.
            pids = [app.process.pid, pid_of(v, files[two]), plain.process.pid]
            assert len(set(pids)) == 3 and all(pids), pids
            # A file goes to the window used last, whatever folder it is in.
            run_stc(v, home, home / "other.txt")
            plain.wait("load other.txt")
            focus(v, "b.py (two) - STC")
            sleep(0.3)
            run_stc(v, home, home / "third.txt")
            wait_for(lambda: shown(v, "third.txt (two) - STC"), "third.txt went elsewhere", 5)
            v.key(CTRL, "w")
            # On request it goes to the project that has its folder.
            run_stc(v, home, "--in-project", f"{two}/deep/y.py:1")
            wait_for(lambda: shown(v, "y.py (two) - STC"), "y.py went elsewhere", 5)
            run_stc(v, home, "--in-project", one / "x.py")
            wait_for(lambda: shown(v, "x.py (one) - STC"), "x.py went elsewhere", 5)
            # Opening a project again shows its window.
            run_stc(v, home, files[one])
            run_stc(v, home, home / "two/../two/two.project.stc")
            sleep(0.5)
            assert pid_of(v, files[one]) == pids[0] and pid_of(v, files[two]) == pids[1]
            # The recent projects, here in the plain window.
            focus(v, "other.txt - STC")
            command(v, "open recent project")
            sleep(0.2)
            type_text(v, "one")
            sleep(0.2)
            v.key("Return")
            plain.wait(f"project launch {files[one]}")
            plain.wait("message Opening one.project.stc in its own window.")
            v.key(CTRL, "q")
            assert plain.process.wait(timeout=10) == 0
        # One project ends without warning. The other goes on, and only its own
        # window brings its text back.
        os.kill(pids[1], signal.SIGKILL)
        wait_for(lambda: gone(pids[1]), "still there")
        with start(v, home, ["--no-project"], "other.txt - STC", name="plain2") as plain:
            plain.wait("session restored=0 recovered=0 missing=0")
            v.key(CTRL, "q")
            assert plain.process.wait(timeout=10) == 0
        with start(v, home, [files[two]], "(two) - STC", name="again") as again:
            again.wait("message Recovered 1 unsaved buffer(s)")
            command(v, "tabs: next") if shown(v, "y.py (two)") else None
            focus(v, "b.py (two) - STC")
            assert again.clipboard() == b"two = 2\nedit two"
            # STC: Restart comes back with the project.
            command(v, "stc: restart")
            again.wait("STC restarted.", timeout=15)
            focus(v, "b.py (two) - STC")
            # A program it starts has its files for a moment.
            wait_for(lambda: again.process.pid == pid_of(v, files[two]), "not the same process", 5)
            v.key(CTRL, "q")
            assert again.process.wait(timeout=10) == 0
        focus(v, "x.py (one) - STC")
        v.key(CTRL, "q")
        assert app.process.wait(timeout=10) == 0
    text = files[one].read_text()
    assert "path=a.py" in text and "path=x.py" in text and "b.py" not in text, text
    print("side_by_side: two projects and a plain window")


def current_window(v, home):
    """What the file manager opens goes to the selected pane of the window used last, a project's or a separate one's too."""
    configure(home)
    proj = make(home, "proj", {"a.py": "a = 1\n", "b.py": "b = 1\n"})
    file = proj / "p.project.stc"
    file.write_text("[project]\nformat=1\nfolder=.\n[window]\ncolumns=2\n[group 0]\ntabs=buffer 1;\nactive=0\n"
                    "[group 1]\ntabs=buffer 2;\nactive=0\n[buffer 1]\npath=a.py\n[buffer 2]\npath=b.py\n")
    for name in ("one.txt", "two.txt", "three.txt", "four.txt"):
        (home / name).write_text(f"{name}\n")
    with start(v, home, [file], "(p) - STC", fresh=True) as app:
        app.wait("load b.py")
        # Only a project is open: no plain window starts for a file outside it.
        for key, name in (("1", "one.txt"), ("2", "two.txt")):
            v.key(CTRL, key)
            sleep(0.2)
            run_stc(v, home, home / name)
            wait_for(lambda: shown(v, f"{name} (p) - STC"), f"{name} went elsewhere", 5)  # noqa: B023
        app.wait(r"load two.txt")
        assert not shown(v, "one.txt - STC") and not shown(v, "two.txt - STC")
        # A separate window, once it is the one in use.
        with start(v, home, ["--new-instance", home / "one.txt"], "one.txt - STC", name="apart") as apart:
            sleep(1)
            run_stc(v, home, home / "three.txt")
            apart.wait("load three.txt")
            focus(v, "two.txt (p) - STC")
            sleep(0.2)
            run_stc(v, home, home / "four.txt")
            app.wait("load four.txt")
            focus(v, "three.txt - STC")
            v.key(CTRL, "q")
            apart.process.wait(timeout=10)
        focus(v, "four.txt (p) - STC")
        run_stc(v, home, home / "three.txt")
        app.wait("load three.txt")
        v.key(CTRL, "q")
        assert app.process.wait(timeout=10) == 0
    text = file.read_text()
    tabs = re.findall(r"^tabs=(.*);$", text, re.M)
    names = {number: path.rsplit("/")[-1] for number, path in re.findall(r"^\[(buffer \d+)\]\npath=(.*)$", text, re.M)}
    assert [[names[tab] for tab in pane.split(";")] for pane in tabs] == [["a.py", "one.txt"], ["b.py", "two.txt", "four.txt", "three.txt"]], text
    print("current_window: a project's pane, a separate window and back")


def moved(v, home):
    configure(home)
    state = home / ".local/state/stc"
    work = make(home, "work", {"a.py": "a = 1\n", "lib/b.py": "b = 1\n"})
    far = make(home, "far", {"c.py": "c = 1\n"})
    file = work / "w.project.stc"
    file.write_text(f"[project]\nformat=1\nfolder=.\nmore_folders={far};\n[window]\ncolumns=1\n[group 0]\n"
                    "tabs=buffer 1;buffer 2;buffer 3;\nstates=0,0,0,0,1;0,0,0,0,1;0,0,0,0,1;\nactive=0\n"
                    f"[buffer 1]\npath=a.py\n[buffer 2]\npath=lib/b.py\n[buffer 3]\npath={far}/c.py\n")
    with start(v, home, [file], "a.py (w) - STC", fresh=True) as app:
        app.wait("load a.py")
        v.key(CTRL, "End")
        type_text(v, "kept")
        v.key(CTRL, "q")
        assert app.process.wait(timeout=10) == 0
    # The whole folder moves, unsaved text included. A folder it cannot reach
    # and the tab in it stay in the file.
    work.rename(home / "moved")
    far.rename(home / "away")
    file = home / "moved/w.project.stc"
    with start(v, home, [file], "a.py (w) - STC", name="there") as app:
        app.wait("session restored=1 recovered=0 missing=1")
        app.wait("message 1 file(s) of the project are no longer available. Not found: ~/far.")
        assert app.clipboard() == b"a = 1\nkept"
        v.key(CTRL, "q")
        assert app.process.wait(timeout=10) == 0
    text = file.read_text()
    assert f"more_folders={far};" in text and f"path={far}/c.py" in text and "path=lib/b.py" in text, text
    (home / "away").rename(far)
    with start(v, home, [file], "a.py (w) - STC", name="back") as app:
        app.wait("session restored=1 recovered=0 missing=0")
        app.wait("folder added")
        v.key(CTRL, "q")
        assert app.process.wait(timeout=10) == 0
    # Only the file moves: what it names stayed.
    lone = home / "lone.project.stc"
    file.rename(lone)
    with start(v, home, [lone], "a.py (lone) - STC", name="lone") as app:
        app.wait("session restored=1 recovered=0 missing=0")
        v.key(CTRL, "q")
        assert app.process.wait(timeout=10) == 0
    text = lone.read_text()
    assert "\nfolder=moved\n" in text and "path=moved/a.py" in text, text
    # A copy is a project of its own, without the first one's unsaved text.
    copy = home / "copy.project.stc"
    shutil.copy(lone, copy)
    with start(v, home, [copy], "a.py (copy) - STC", name="copy") as app:
        app.wait("session restored=0 recovered=0 missing=0")
        assert app.clipboard() == b"a = 1\n"
        v.key(CTRL, "q")
        assert app.process.wait(timeout=10) == 0
    ids = {re.search(r"^id=(\w+)$", f.read_text(), re.M)[1] for f in (lone, copy)}
    assert len(ids) == 2
    # Without its file, the unsaved text comes up in the plain window.
    lone.unlink()
    with start(v, home, ["--no-project"], "a.py - STC", name="plain") as app:
        app.wait("Unsaved text of a project whose file is gone was opened here (lone).")
        assert app.clipboard() == b"a = 1\nkept"
        v.key(CTRL, "q")
        assert app.process.wait(timeout=10) == 0
    assert len(journals(home)) == 1 and not list(state.glob("projects/*/recovery/*/*.meta"))
    print("moved: folder, file, copy, missing folder, missing file")


def outside_changes(v, home):
    configure(home)
    proj = make(home, "proj", {"a.py": "a = 1\n", "b.py": "b = 1\n"})
    file = proj / "p.project.stc"
    file.write_text("[project]\nformat=1\nfolder=.\n[window]\ncolumns=1\n")
    file.chmod(0o640)
    with start(v, home, [file, proj / "a.py"], "a.py (p) - STC", fresh=True) as app:
        app.wait("project saved p.project.stc", timeout=8)
        assert file.stat().st_mode & 0o777 == 0o640
        # A new time alone is no change.
        os.utime(file)
        run_stc(v, home, proj / "b.py")
        app.wait("load b.py")
        app.wait("project saved p.project.stc", count=2, timeout=8)
        # Another program writes it: STC stops saving over it, also at the end.
        theirs = file.read_text().replace("[project]", "[project]\nnote=theirs")
        file.write_text(theirs)
        v.key(CTRL, "w")
        app.wait("project changed p.project.stc", timeout=8)
        app.wait("message p.project.stc was changed by another program")
        assert file.read_text() == theirs
        command(v, "save project")
        app.wait("message Saved p.project.stc.")
        assert "note=theirs" not in file.read_text() and "path=b.py" not in file.read_text().split("[history]")[0]
        # Moved away while it is open: not written again unasked.
        file.rename(home / "elsewhere")
        run_stc(v, home, proj / "b.py")
        app.wait("project gone p.project.stc", timeout=8)
        assert not file.exists()
        command(v, "save project")
        wait_for(file.exists, "not written")
        # A read-only one is left alone, and says so once.
        file.chmod(0o440)
        v.key(CTRL, "w")
        app.wait("message Could not save p.project.stc. It is read-only.", timeout=8)
        # Once it can be written, the next change is saved again.
        file.chmod(0o640)
        run_stc(v, home, proj / "b.py")
        wait_for(lambda: "path=b.py" in file.read_text().split("[history]")[0], "not saved again", 8)
        file.chmod(0o440)
        frozen = file.read_text()
        v.key(CTRL, "w")
        sleep(0.2)
        v.key(CTRL, "q")
        assert app.process.wait(timeout=10) == 0
        assert file.read_text() == frozen
    print("outside_changes: touched, written, moved, read-only")


def damaged(v, home):
    configure(home)
    state = home / ".local/state/stc"
    proj = make(home, "proj", {"a.py": "a = 1\n"})
    bad = proj / "bad.project.stc"
    bad.write_text("these are not the lines\n")
    with start(v, home, [bad], "bad.project.stc - STC", fresh=True) as app:
        app.wait("message bad.project.stc is not a project STC can open")
        assert app.clipboard() == b"these are not the lines\n"
        bad.write_text("[project]\nformat=99\n")
        run_stc(v, home, bad)
        app.wait("a newer STC wrote it")
        v.key(CTRL, "q")
        assert app.process.wait(timeout=10) == 0
    assert bad.read_text() == "[project]\nformat=99\n"
    # Names in a folder it may not read, nonsense in the layout and a foreign id.
    locked = make(home, "locked", {"in/x.py": "x = 1\n"})
    odd = proj / "odd.project.stc"
    odd.write_text(f"[project]\nformat=1\nid=../../oops\nfolder={locked}/in\nmore_folders=.;.;{home}/none;\n"
                   f"browsing={locked}/in\n[window]\ncolumns=99\nfocus=-4\npanes=h(g0,(\nwidth=-3\n[group 0]\n"
                   f"tabs=buffer 1;buffer 7;buffer 2;\nstates=9,9;\nactive=40\n[buffer 1]\npath={locked}/in/x.py\n"
                   "[buffer 2]\npath=a.py\njournal=../../x\n")
    locked.chmod(0)
    try:
        with start(v, home, [odd], "a.py (odd) - STC", name="odd") as app:
            app.wait("session restored=0 recovered=0 missing=1")
            app.wait("project saved odd.project.stc", timeout=8)
            v.key(CTRL, "q")
            assert app.process.wait(timeout=10) == 0
    finally:
        locked.chmod(0o755)
    text = odd.read_text()
    assert f"path={locked}/in/x.py" in text and f"{locked}/in;" in text and "oops" not in text, text
    # A start that stopped halfway: the next leaves out the tabs and keeps a copy.
    good = proj / "good.project.stc"
    good.write_text("[project]\nformat=1\nid=00112233445566778899aabbccddeeff\nfolder=.\n[window]\ncolumns=1\n[group 0]\n"
                    "tabs=buffer 1;\nstates=0,0,0,0,1;\nactive=0\n[buffer 1]\npath=a.py\n")
    before = good.read_text()
    own = state / "projects/00112233445566778899aabbccddeeff"
    own.mkdir(parents=True)
    (own / "starting").write_text("attempts=1\n")
    with start(v, home, [good], "(good) - STC", name="guarded") as app:
        app.wait("The last start of this project stopped before it finished")
        app.wait("session restored=0 recovered=0 missing=0")
        app.wait("index files=")
        assert (own / "skipped.project.stc").read_text() == before
        app.wait("start guard cleared")
        v.key(CTRL, "q")
        assert app.process.wait(timeout=10) == 0
    assert not (own / "starting").exists()
    print("damaged: no project, newer format, stopped start")


def save_as_again(v, home):
    configure(home)
    state = home / ".local/state/stc"
    proj = make(home, "proj", {"a.py": "a = 1\n"})
    first, second = proj / "first.project.stc", home / "second.project.stc"
    first.write_text("[project]\nformat=1\nfolder=.\n[window]\ncolumns=1\n")
    second.write_text("[project]\nformat=1\n[window]\ncolumns=1\n")
    # A window apart from the others becomes a project as well.
    with start(v, home, ["--new-instance", proj / "a.py"], "a.py - STC", fresh=True) as app:
        v.key(CTRL, "End")
        type_text(v, "b")
        save_as(v, app, home / "third.project.stc")
        app.wait("project taken")
        focus(v, "/a.py (third) - STC")
        assert not (state / "session.ini").exists()
        # A project open in another window is not replaced.
        with start(v, home, [second], "(second) - STC", name="second") as other:
            focus(v, "/a.py (third) - STC")
            save_as(v, app, second)
            app.wait("dialog Replace second.project.stc?")
            focus(v, "/a.py (third) - STC")  # GTK hands its keys to the question.
            v.key(ALT, "r")
            app.wait("message second.project.stc is open in another window.")
            focus(v, "(second) - STC")
            v.key(CTRL, "q")
            assert other.process.wait(timeout=10) == 0
        focus(v, "/a.py (third) - STC")
        save_as(v, app, home / "fourth")
        app.wait("project taken", count=2)
        focus(v, "/a.py (fourth) - STC")
        # The third is free to open again, without the text that went along.
        with start(v, home, [home / "third.project.stc"], "a.py (third) - STC", name="third") as other:
            assert other.clipboard() == b"a = 1\n"
            assert other.process.poll() is None
            v.key(CTRL, "q")
            assert other.process.wait(timeout=10) == 0
        focus(v, "/a.py (fourth) - STC")
        # So is the plain window, and Open Folder leaves the project's folders.
        with start(v, home, ["--no-project"], "untitled - STC", name="plain") as other:
            v.key(CTRL, "q")
            assert other.process.wait(timeout=10) == 0
        focus(v, "/a.py (fourth) - STC")
        v.key(CTRL, "q")
        assert app.process.wait(timeout=10) == 0
    with start(v, home, [home / "fourth.project.stc"], "/a.py (fourth) - STC", name="fourth") as app:
        app.wait("session restored=1 recovered=0")
        assert app.clipboard() == b"a = 1\nb"
        v.key(CTRL, "q")
        assert app.process.wait(timeout=10) == 0
    print("save_as_again: from a window apart, to an open project, to a third")


def other_ways_in(v, home):
    """Jumps from a PDF, folders, the side bar's list and several files at once reach the right window."""
    configure(home)
    state = home / ".local/state/stc"
    names = {}
    for name in ("one", "two"):
        folder = make(home, name, {f"{name}.tex": "a\nb\nc\n", f"{name}2.tex": "d\ne\n"})
        names[name] = folder / f"{name}.project.stc"
        names[name].write_text(f"[project]\nformat=1\nfolder=.\n[window]\ncolumns=1\n[group 0]\ntabs=buffer 1;\n"
                               f"states=0,0,0,0,1;\nactive=0\n[buffer 1]\npath={name}.tex\n")
    plain_folder = make(home, "loose", {"z.tex": "z\n", "w.py": "w = 1\n"})
    # Both projects from one command, with a file for the first.
    with start(v, home, [names["one"], names["two"], home / "one/one2.tex"], "one2.tex (one) - STC", fresh=True) as app:
        wait_for(lambda: shown(v, "two.tex (two) - STC"), "the second project is missing", 10)
        sleep(0.8)
        request = state / "inverse-search"
        for _ in range(3):  # Whichever window sees it first, it goes to its owner.
            request.write_text(f"{home}/two/two2.tex:2\n")
            wait_for(lambda: shown(v, "two2.tex (two) - STC"), lambda: "went elsewhere:\n" + app.text()[-1500:], 5)
            request.write_text(f"{home}/one/one.tex:3\n")
            wait_for(lambda: shown(v, "one.tex (one) - STC"), lambda: "went elsewhere:\n" + app.text()[-1500:], 5)
            request.write_text(f"{home}/two/two.tex:1\n")
            wait_for(lambda: shown(v, "two.tex (two) - STC"), "went elsewhere", 5)
            request.write_text(f"{home}/one/one2.tex:1\n")
            wait_for(lambda: shown(v, "one2.tex (one) - STC"), "went elsewhere", 5)
        # Without a plain window, a file of no project opens in the one that is there.
        request.write_text(f"{home}/loose/z.tex:1\n")
        wait_for(lambda: shown(v, "z.tex ("), "z.tex did not open", 5)
        assert not shown(v, "z.tex - STC")
        # Open Folder leaves the project's folders and shows it in the plain window.
        focus(v, "(one) - STC")
        command(v, "open folder")
        app.wait("dialog folder Open Folder")
        focus(v, "Open Folder")
        sleep(0.4)
        v.key(CTRL, "l")
        dialog(v, "Open Folder", plain_folder)
        app.wait("message Opened ~/loose outside this project.")
        wait_for(lambda: shown(v, "loose - STC") or shown(v, "(loose) - STC"), "no plain window", 10)
        sleep(0.5)
        for title in ("loose) - STC" if shown(v, "untitled (loose) - STC") else "loose - STC", "(two) - STC", "(one) - STC"):
            focus(v, title)
            v.key(CTRL, "q")
            sleep(0.3)
        assert app.process.wait(timeout=10) == 0
    assert "\nfolder=.\n" in names["one"].read_text() and "loose\n" not in names["one"].read_text()
    print("other_ways_in: jumps from a PDF, two projects at once, Open Folder")


def new_project(v, home):
    """New Project opens an empty window beside this one, and Save Project As makes its file."""
    configure(home)
    folder = make(home, "work", {"a.py": "a = 1\n"})
    other = make(home, "other", {"b.py": "b = 1\n"})
    file = other / "fresh.project.stc"
    with start(v, home, [folder, folder / "a.py"], "a.py (work) - STC", fresh=True) as app:
        command(v, "new project")
        app.wait("message Opening an empty window")
        wait_for(lambda: shown(v, "untitled - STC"), lambda: "no new window:\n" + app.text()[-1500:], 10)
        focus(v, "untitled - STC")
        assert shown(v, "a.py (work) - STC")
        sleep(0.5)
        type_text(v, "first words")
        command(v, "save project as")
        dialog(v, "Save Project As", file)
        wait_for(file.exists, "the project was not saved", 10)
        wait_for(lambda: pid_of(v, file), "nobody has the project", 5)
        pid = pid_of(v, file)
        assert pid != app.process.pid and "\nformat=1\n" in file.read_text() and "work" not in file.read_text(), file.read_text()
        focus(v, "(fresh) - STC")
        v.key(CTRL, "q")
        wait_for(lambda: gone(pid), "the new window stayed", 10)
        # Its unsaved text is back with the project; the first window never changed.
        with (home / "more").open("a") as log:
            sp.Popen([APP, file], env=v.env, cwd=home, stderr=log)
        focus(v, "(fresh) - STC")
        sleep(0.4)
        v.key(CTRL, "a")
        v.key(CTRL, "c")
        wait_for(lambda: app.clipboard() == b"first words", lambda: app.clipboard(), 5)
        v.key(CTRL, "q")
        focus(v, "a.py (work) - STC")
        v.key(CTRL, "q")
        assert app.process.wait(timeout=10) == 0
    # Without a folder the side bar lists the other projects, and a click there opens
    # one: in the plain window, in a new project, and in a project without folders.
    state = home / ".local/state/stc"
    second = other / "second.project.stc"
    second.write_text(file.read_text())
    for args, title, listed in (([], "untitled - STC", file), (["--new-project"], "untitled - STC", file), ([second], "(second) - STC", file),
                                ([file], "(fresh) - STC", second)):
        (state / "session.ini").unlink(missing_ok=True)
        (state / "last-project").unlink(missing_ok=True)
        with start(v, home, args, title) as app:
            app.wait("menus filled")
            v.click(60, 206)
            app.wait("project launch " + str(listed))
            focus(v, f"({listed.name.split('.')[0]}) - STC")
            pid = pid_of(v, listed)
            v.key(CTRL, "q")
            wait_for(lambda: gone(pid), "the project stayed", 10)
            focus(v, title)
            v.key(CTRL, "q")
            assert app.process.wait(timeout=10) == 0
    print("new_project: an empty window of its own, saved as a project and opened again; the others are listed in each window without folders")


def recent_list(v, home):
    """The side bar's lists follow the project, scroll, and leave the window its size."""
    configure(home)
    place = make(home, "many", {"a.py": "a = 1\n"})
    files = {name: place / f"{name}.project.stc" for name in ("beta", "alpha", "p1", "p2", "p3", "p4")}
    folders = [make(home, f"folder{i}", {"a.txt": "a\n"}) for i in range(8)]
    text = ("[project]\nformat=1\n[window]\ncolumns=1\nsidebar=true\n[group 0]\ntabs=\n[history]\nfolders=" +
            "".join(f"{folder};" for folder in folders) + "\n")

    def quit_it(app):
        v.key(CTRL, "q")
        assert app.process.wait(timeout=10) == 0

    for name, file in files.items():
        with start(v, home, ["--new-project"], "untitled - STC") as app:
            save_as(v, app, file)
            app.wait("project taken")
            sleep(0.3)
            quit_it(app)
        if name == "alpha":
            # Taking the name of another project takes its row out. The list had alpha at the top.
            with start(v, home, [files["beta"]], "(beta) - STC") as app:
                app.wait("menus filled")
                save_as(v, app, file)
                app.wait("dialog Replace alpha.project.stc?")
                sleep(0.3)
                v.key(ALT, "r")
                app.wait("project taken")
                focus(v, "(alpha) - STC")
                sleep(0.8)
                v.click(60, 206)
                app.wait("project launch " + str(files["beta"]))
                focus(v, "(beta) - STC")
                # Coming back from it, a third one is at the top.
                v.key(CTRL, "q")
                focus(v, "(alpha) - STC")
                quit_it(app)
    files["p4"].write_text(text)
    with start(v, home, [files["p4"]], "(p4) - STC") as app:
        app.wait("menus filled")
        sleep(0.4)
        tree = sp.run(["xwininfo", "-root", "-tree"], env=v.env, capture_output=True, text=True).stdout
        row = next(line for line in tree.splitlines() if "(p4) - STC" in line)
        assert " 800x600+" in row, row
        least = sp.run(["xprop", "-id", row.split()[0], "WM_NORMAL_HINTS"], env=v.env, capture_output=True, text=True).stdout
        height = int(re.search(r"minimum size: \d+ by (\d+)", least)[1])
        assert height < 480, least
        # The last folder is in sight after scrolling.
        for _ in range(12):
            v.click(60, 400, which=5)
            sleep(0.05)
        sleep(0.4)
        v.click(60, 474)
        app.wait("tree root=" + str(folders[7]), timeout=8)
        quit_it(app)
    print("recent_list: %d pixels are enough, and the last folder is reached" % height)


def not_found(v, home):
    """A project file that is not there gives an empty window, and the plain window keeps what it had."""
    configure(home)
    state = home / ".local/state/stc"
    last = state / "last-project"
    folder = make(home, "work", {"a.py": "a = 1\n", "b.txt": "b\n"})
    file = folder / "p.project.stc"
    said = "message ~/work/p.project.stc was not found, so this is a new, empty project."

    def empty(app, title="untitled - STC"):
        """No folder in the title, and nothing of the folder or the tabs in the trace."""
        app.wait(said)
        sleep(0.4)
        assert shown(v, title) and not shown(v, "(work)"), app.text()[-1500:]
        assert "load a.py" not in app.text() and "Opening a.py" not in app.text(), app.text()

    def quit_it(app):
        v.key(CTRL, "q")
        assert app.process.wait(timeout=10) == 0

    # The plain window has a folder and a file.
    with start(v, home, [folder, folder / "a.py"], "a.py (work) - STC", fresh=True) as app:
        quit_it(app)
    before = (state / "session.ini").read_text()
    # The project shown last, also with a file to open.
    last.write_text(f"{file}\n")
    with start(v, home, title="untitled - STC") as app:
        empty(app)
        quit_it(app)
    assert not last.exists()
    last.write_text(f"{file}\n")
    with start(v, home, [folder / "b.txt"], "b.txt - STC") as app:
        empty(app, "b.txt - STC")
        quit_it(app)
    # Given to STC, twice at once.
    with start(v, home, [file, folder / "q.project.stc"], "untitled - STC") as app:
        empty(app)
        wait_for(lambda: len([t for t in titles(v) if t == "untitled - STC"]) == 2, lambda: str(titles(v)), 10)
        for _ in range(2):
            focus(v, "untitled - STC")
            v.key(CTRL, "q")
            sleep(0.6)
        assert app.process.wait(timeout=10) == 0
    assert (state / "session.ini").read_text() == before
    # The plain window is as it was.
    with start(v, home, title="a.py (work) - STC") as app:
        app.wait("load a.py")
        # From a list of projects, when the file went after it was made.
        file.write_text("[project]\nformat=1\nfolder=.\n[window]\ncolumns=1\n[group 0]\ntabs=buffer 1;\nstates=0,0,0,0,1;\nactive=0\n[buffer 1]\npath=b.txt\n")
        run_project = sp.Popen([APP, file], env=v.env, cwd=home, stderr=sp.DEVNULL)
        focus(v, "b.txt (p) - STC")
        v.key(CTRL, "End")
        type_text(v, "kept")
        sleep(0.3)
        v.key(CTRL, "q")
        assert run_project.wait(timeout=10) == 0
        focus(v, "a.py (work) - STC")
        command(v, "open recent project")
        sleep(0.4)
        file.unlink()
        v.key("Return")
        app.wait("message p.project.stc was not found. An empty window opens in its place.")
        wait_for(lambda: shown(v, "untitled - STC"), "no empty window", 10)
        assert not shown(v, "p.project.stc")
        focus(v, "untitled - STC")
        v.key(CTRL, "q")
        focus(v, "a.py (work) - STC")
        quit_it(app)
    # Its unsaved text waits for the plain window.
    with start(v, home, [file], "untitled - STC") as app:
        app.wait(said + " Its unsaved text is kept, and the plain window opens it at its next start.")
        quit_it(app)
    with start(v, home, title="(work) - STC") as app:
        app.wait("Unsaved text of a project whose file is gone was opened here (p).")
        if not shown(v, "b.txt (work) - STC"):
            v.key(CTRL, "Page_Down")
            wait_window(v, "b.txt")
            sleep(0.4)
        assert app.clipboard() == b"b\nkept"
        quit_it(app)
    print("not_found: an empty window at the start, with a file, given, and from a list")


def opened_last(v, home):
    """A start without files opens the project shown last, unless it was closed or the plain window took its place."""
    configure(home)
    folder = make(home, "work", {"a.py": "a = 1\n"})
    note = home / "notes.txt"
    note.write_text("n\n")
    file = home / "keep.project.stc"
    last = home / ".local/state/stc/last-project"
    with start(v, home, [folder, folder / "a.py"], "a.py (work) - STC", fresh=True) as app:
        save_as(v, app, file)
        app.wait("project taken")
        wait_for(last.exists, "not remembered")
        focus(v, "a.py (keep) - STC")  # The file dialog may still have the keys.
        v.key(CTRL, "q")
        assert app.process.wait(timeout=10) == 0
    with start(v, home, title="a.py (keep) - STC") as app:
        # Now a plain window is asked for, beside it, and closed empty.
        with start(v, home, title="untitled - STC", name="plain") as plain:
            v.key(CTRL, "q")
            assert plain.process.wait(timeout=10) == 0
        focus(v, "a.py (keep) - STC")
        app.process.kill()  # As in a crash.
        app.process.wait()
    with start(v, home, title="a.py (keep) - STC") as app:
        app.wait("start guard cleared")
        # The file goes away, as with a drive, and comes back.
        v.key(CTRL, "q")
        assert app.process.wait(timeout=10) == 0
    away = home / "drive"
    away.mkdir()
    file.rename(away / file.name)
    last.write_text(str(away / file.name) + "\n")
    away.rename(home / "elsewhere")
    with start(v, home, title="untitled - STC") as app:
        app.wait("keep.project.stc was not found, so this is a new, empty project.")
        v.key(CTRL, "q")
        assert app.process.wait(timeout=10) == 0
    (home / "elsewhere").rename(away)
    with start(v, home, title="(keep) - STC") as app:
        # Close Project leaves the plain window in its place.
        sleep(0.3)
        command(v, "close project")
        assert app.process.wait(timeout=10) == 0
        wait_for(lambda: not last.exists(), "still remembered", 5)
        focus(v, "untitled - STC")
        sleep(0.3)
        v.key(CTRL, "q")
        wait_for(lambda: not shown(v, "untitled - STC"), "the plain window stayed", 10)
    # A file from the file manager opens in the project shown last, among its tabs.
    last.write_text(str(away / file.name) + "\n")
    with start(v, home, [note], "notes.txt (keep) - STC") as app:
        app.wait("load notes.txt")
        v.key(CTRL, "q")
        assert app.process.wait(timeout=10) == 0
    text = (away / file.name).read_text()
    assert "/a.py\n" in text and "notes.txt\n" in text, text
    # Not if the project is gone, which is said.
    last.write_text(str(home / "gone.project.stc") + "\n")
    with start(v, home, [note], "notes.txt - STC") as app:
        app.wait("gone.project.stc was not found, so this is a new, empty project.")
        v.key(CTRL, "q")
        assert app.process.wait(timeout=10) == 0
    # A plain window with a file takes the project's place.
    last.write_text(str(away / file.name) + "\n")
    with start(v, home, ["--no-project", note], "notes.txt - STC") as app:
        v.key(CTRL, "q")
        assert app.process.wait(timeout=10) == 0
    with start(v, home, title="notes.txt - STC") as app:
        v.key(CTRL, "q")
        assert app.process.wait(timeout=10) == 0
    print("opened_last: after closing and a crash, not once closed or replaced, and told when it is gone")


def long_history(v, home):
    """Coming back to a window without a folder costs nothing, however many projects there were."""
    configure(home)
    place = make(home, "history", {"a.txt": "a\n"})
    known = home / ".local/state/stc/projects"
    for i in range(4000):
        file = place / f"p{i}.project.stc"
        file.write_text("[project]\nformat=1\n[window]\ncolumns=1\n[group 0]\ntabs=\n")
        (known / f"{i:08x}").mkdir(parents=True)
        (known / f"{i:08x}/path").write_text(str(file))
        os.utime(known / f"{i:08x}/path", (1000 + i, 1000 + i))
    for i in [*range(100, 4000), 98]:  # The list skips what is gone, however much that is.
        (place / f"p{i}.project.stc").unlink()
    with start(v, home, [place / "a.txt"], "a.txt") as app:
        app.wait("menus filled")
        sleep(0.8)
        took = []
        for _ in range(5):
            display.focus(v.d, v.root, 1, 0)
            display.sync(v.d, 0)
            sleep(0.5)
            display.wait_window(v, "a.txt")
            sleep(0.3)  # Just when it is looked at.
            edits, begin = app.text().count("edit us="), clock()
            v.key("x")
            wait_for(lambda: app.text().count("edit us=") > edits, "no edit", 10)
            took.append(1000 * (clock() - begin))
            sleep(0.3)
        assert sorted(took)[2] < 60, took
        for _ in range(2):  # Hidden and shown again it has the same list.
            v.key(CTRL, "k")
            v.key(CTRL, "b")
            sleep(0.5)
        sleep(1.5)
        v.click(60, 206)
        app.wait(f"project launch {place / 'p99.project.stc'}")
    print(f"long_history: {sorted(took)[2]:.0f} ms from a key to the text")


TESTS = [opened_last, not_found, new_project, recent_list, long_history, other_ways_in, save_and_reopen, terminals, side_by_side, current_window, moved, outside_changes, damaged, save_as_again]


def run():
    wanted = set(sys.argv[1:])
    for test in TESTS:
        if wanted and test.__name__ not in wanted:
            continue
        with desktop() as (v, home):
            v.env.update(STC_TRACE="1")
            print(test.__name__, flush=True)
            try:
                test(v, home)
            finally:
                # Windows other tests' launches opened must not outlive them.
                # They may run under another name than APP, which can be a script.
                for process in Path("/proc").glob("[0-9]*"):
                    try:
                        of_test = f"HOME={home}".encode() in (process / "environ").read_bytes().split(b"\0")
                        if of_test and Path(os.readlink(process / "exe")).name.startswith("stc"):
                            os.kill(int(process.name), signal.SIGKILL)
                    except OSError:
                        pass
    print("Project file tests passed")


if __name__ == "__main__":
    run()
