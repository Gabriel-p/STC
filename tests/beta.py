"""Milestone 6 checks: installing, updating, restarting and recovering.

Each test runs in the private home of the test desktop, so the installer
writes to that home's ~/.local, never the real one.

update_keeps_text installs the milestone 5 binary, leaves unsaved text by
quitting and by SIGKILL, updates to this build and rolls back, and checks the
text after each step. restart_into_update installs a second build while STC
runs, starts it, and checks the notice and "STC: Restart". crash_guard sends
SIGSEGV while a session is being restored, then checks the crash report, the
skipped session and the guard that leaves unsaved text alone after two failed
starts. newer_journal and corrupt_state check that unreadable state is kept
or ignored. full_disk runs STC with a file size limit, so journal writes and
a save fail, and checks that nothing is lost.
"""

import os
import re
import shutil
import signal
import subprocess as sp
import sys
from pathlib import Path

from editor import CTRL, desktop, sleep, wait_for
from projects import focus
from workflow import APP, SHIFT, configure, journals, start, type_text
from display import wait_window  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
INSTALL = ROOT / "install.sh"
REFERENCE = ROOT / ".local/ref/stc-0.5-6dd3e40cec4b"


def install(v, *args):
    out = sp.run([INSTALL, *map(str, args)], env=v.env, check=True, text=True, capture_output=True)
    return out.stdout


def command(v, name):
    v.key(CTRL, SHIFT, "p")
    sleep(0.3)
    type_text(v, name)
    sleep(0.25)
    v.key("Return")
    sleep(0.25)


def exe_of(pid):
    return os.readlink(f"/proc/{pid}/exe")


def version_dir(home, binary):
    """The installed folder of a binary: <version>-<sha12>."""
    digest = sp.run(["sha256sum", binary], check=True, capture_output=True, text=True).stdout[:12]
    version = sp.run([binary, "--version"], check=True, capture_output=True, text=True).stdout.split()[1]
    return home / ".local/lib/stc/versions" / f"{version}-{digest}"


def uninstall(v, home):
    if (home / ".local/lib/stc").exists():
        install(v, "--uninstall")


def update_keeps_text(v, home):
    if not REFERENCE.exists():
        print("update_keeps_text skipped: no milestone 5 reference binary", flush=True)
        return
    uninstall(v, home)
    configure(home)
    settings = home / ".config/stc"
    (settings / "settings.ini").write_text((settings / "settings-user.ini").read_text())  # As milestone 5 calls it.
    stc = home / ".local/bin/stc"
    out = install(v, "--binary", REFERENCE)
    assert "Installed STC 0.5" in out, out
    assert (home / ".local/share/applications/io.github.stc.Editor.desktop").exists()
    assert (home / ".local/share/icons/hicolor/scalable/apps/io.github.stc.Editor.svg").exists()
    note = home / "notes.py"
    note.write_text("x = 1\n")
    # Milestone 5 leaves an unsaved edit by quitting with hot exit.
    with start(v, home, [note], "notes.py", fresh=True, app=stc) as app:
        assert exe_of(app.process.pid).startswith(str(version_dir(home, REFERENCE)))
        v.key(CTRL, "End")
        type_text(v, "y = 2\n")
        v.key(CTRL, "q")
        assert app.process.wait(timeout=10) == 0
    out = install(v, "--binary", APP)
    assert "stays available" in out, out
    new = version_dir(home, APP)
    assert (new / "data/dictionaries/es_ES.dic").exists() and (new / "data/fonts/DejaVuSansMono.ttf").exists()
    with start(v, home, [], "notes.py", app=stc) as app:
        assert exe_of(app.process.pid).startswith(str(new)), exe_of(app.process.pid)
        app.wait("session restored=1")
        assert app.clipboard() == b"x = 1\ny = 2\n"
        # This build leaves one by crashing.
        type_text(v, "z = 3\n")
        wait_for(lambda: journals(home), "no journal", 5)
        sleep(1.5)  # Journal records are durable within a second.
        app.process.kill()
        app.process.wait(timeout=5)
    out = sp.run([home / ".local/lib/stc/current/install.sh", "--rollback"], env=v.env, check=True,
                 capture_output=True, text=True).stdout
    assert "Switched back to 0.5-" in out, out
    with start(v, home, [], "notes.py", app=stc) as app:
        assert exe_of(app.process.pid).startswith(str(version_dir(home, REFERENCE)))
        app.wait("session restored=1")
        assert app.clipboard() == b"x = 1\ny = 2\nz = 3\n"
        v.key(CTRL, "q")
        assert app.process.wait(timeout=10) == 0
    install(v, "--rollback")
    with start(v, home, [], "notes.py", app=stc) as app:
        assert exe_of(app.process.pid).startswith(str(new))
        app.wait("session restored=1")
        assert app.clipboard() == b"x = 1\ny = 2\nz = 3\n"
        app.save()
        v.key(CTRL, "q")
        assert app.process.wait(timeout=10) == 0
    assert note.read_text() == "x = 1\ny = 2\nz = 3\n"
    out = install(v, "--uninstall")
    assert not (home / ".local/lib/stc").exists() and not stc.exists()
    assert (home / ".local/state/stc").exists(), "uninstall removed the state folder"


def icon_shows(v, home):
    """The icon is found although another program wrote the theme's index before, and the window has the launcher's class."""
    uninstall(v, home)
    configure(home)
    theme = home / ".local/share/icons/hicolor"
    (theme / "48x48/apps").mkdir(parents=True, exist_ok=True)
    shutil.copy("/usr/share/icons/hicolor/index.theme", theme)
    if not shutil.which("gtk-update-icon-cache"):
        print("icon_shows skipped: no gtk-update-icon-cache", flush=True)
        return
    sp.run(["gtk-update-icon-cache", "-q", "-t", "-f", theme], check=True)
    look = """
import gi, sys
gi.require_version("Gtk", "3.0")
from gi.repository import Gtk
theme = Gtk.IconTheme()
theme.set_search_path([sys.argv[1]])
print(theme.has_icon("io.github.stc.Editor"))
"""

    def found():
        return sp.run(["/usr/bin/python3", "-c", look, theme.parent], env=v.env, check=True, capture_output=True, text=True).stdout.strip()

    assert found() == "False"
    install(v, "--binary", APP)
    assert found() == "True", "the icon index is stale"
    picture = home / ".local/lib/stc/current/data/icons"
    assert (picture / "python.png").exists() and (picture / "LICENSE.txt").exists()
    note = home / "notes.py"
    note.write_text("x = 1\n")
    with start(v, home, [note], "notes.py", fresh=True, app=home / ".local/bin/stc"):
        window = wait_window(v, "notes.py")
        shown = sp.check_output(["xprop", "-id", str(window), "WM_CLASS"], env=v.env, text=True)
        assert '"io.github.stc.Editor"' in shown.split("=")[1].split(",")[1], shown
    install(v, "--uninstall")
    assert found() == "False"


def project_type(v, home):
    """A project file has a type of its own, and the desktop opens it with STC."""
    if not shutil.which("update-mime-database") or not shutil.which("gio"):
        print("project_type skipped: no update-mime-database or gio", flush=True)
        return
    uninstall(v, home)
    configure(home)
    install(v, "--binary", APP)
    (home / "proj").mkdir(exist_ok=True)
    (home / "proj/a.py").write_text("a = 1\n")
    file = home / "proj/my work.project.stc"
    file.write_text("[project]\nformat=1\nfolder=.\n[window]\ncolumns=1\n[group 0]\ntabs=buffer 1;\n"
                    "states=0,0,0,0,1;\nactive=0\n[buffer 1]\npath=a.py\n")

    def gio(*args):
        return sp.run(["gio", *args], env=v.env, check=True, capture_output=True, text=True).stdout

    assert "application/x-stc-project" in gio("info", "-a", "standard::content-type", str(file))
    assert "io.github.stc.Editor.desktop" in gio("mime", "application/x-stc-project")
    # The window it starts would hold a captured output open.
    sp.run(["gio", "open", file], env=v.env, check=True, timeout=10, stdout=sp.DEVNULL, stderr=sp.DEVNULL)
    focus(v, "a.py (my work) - STC")
    # The next launch goes to the window that is open.
    sp.run([home / ".local/bin/stc", file], env=v.env, check=True, timeout=10, stderr=sp.DEVNULL)
    focus(v, "a.py (my work) - STC")
    v.key(CTRL, "q")
    install(v, "--uninstall")
    assert "application/x-stc-project" not in gio("info", "-a", "standard::content-type", str(file))


def restart_into_update(v, home):
    uninstall(v, home)
    configure(home)
    stc = home / ".local/bin/stc"
    install(v, "--binary", APP)
    # A second build of the same version: the same program with one more byte.
    other = home / "stc-b"
    shutil.copy(APP, other)
    with other.open("ab") as f:
        f.write(b"\0")
    note, chapter = home / "notes.py", home / "chapter.tex"
    note.write_text("x = 1\n")
    chapter.write_text("Text.\n")
    with start(v, home, [note], "notes.py", fresh=True, app=stc) as app:
        pid = app.process.pid
        v.key(CTRL, "End")
        type_text(v, "w = 4\n")
        out = install(v, "--binary", other)
        assert "A running STC keeps its version" in out, out
        assert exe_of(pid).startswith(str(version_dir(home, APP)))
        # Starting the new build hands the file to the running one, which says so.
        sp.run([stc, chapter], env=v.env, check=True, timeout=10)
        app.wait("build notice version=")
        app.wait("was started while STC")
        app.wait("load chapter.tex")
        command(v, "STC: Restart")
        app.wait("STC restarted.", timeout=15)
        assert app.process.pid == pid
        assert exe_of(pid).startswith(str(version_dir(home, other))), exe_of(pid)
        app.wait("session restored=", count=2)
        sleep(0.5)
        v.key(ALT, "1")
        sleep(0.3)
        assert app.clipboard() == b"x = 1\nw = 4\n"
        v.key(ALT, "2")
        sleep(0.3)
        assert app.clipboard() == b"Text.\n"
        v.key(CTRL, "q")
        assert app.process.wait(timeout=10) == 0
    uninstall(v, home)


def crash_guard(v, home):
    configure(home)
    state = home / ".local/state/stc"
    big = home / "big.txt"
    with big.open("w") as f:
        line = "a fairly ordinary line of text for a big file\n"
        f.write(line * (100 * 1024 * 1024 // len(line)))
    note = home / "notes.py"
    note.write_text("x = 1\n")
    with start(v, home, [note, big], fresh=True) as app:
        app.wait("load big.txt", timeout=20)
        v.key(CTRL, "q")
        assert app.process.wait(timeout=10) == 0
    # Crash while the restored big file is still loading.
    with start(v, home, [], name="crash") as app:
        app.wait("session restored=")
        wait_for(lambda: (state / "starting").exists(), "no start marker", 2)
        assert "start guard cleared" not in app.text()
        app.process.send_signal(signal.SIGSEGV)
        assert app.process.wait(timeout=10) == -signal.SIGSEGV
    reports = list((state / "crashes").glob("new-crash-*.txt"))
    assert len(reports) == 1, reports
    report = reports[0].read_text()
    assert "signal: 11" in report and "backtrace:" in report, report
    with start(v, home, [note], "notes.py", name="after") as app:
        app.wait("STC stopped after a memory fault")
        text = app.text()
        assert "skipped the previous session" in text, text[-2000:]
        assert "session restored=0" in text
        assert (state / "session-skipped.ini").exists()
        seen = list((state / "crashes").glob("crash-*.txt"))
        assert len(seen) == 1 and not list((state / "crashes").glob("new-crash-*"))
        if shutil.which("addr2line"):
            wait_for(lambda: "source:" in seen[0].read_text(), "crash report not symbolized", 30)
        app.wait("start guard cleared")
        v.key(CTRL, "q")
        assert app.process.wait(timeout=10) == 0
    big.unlink()

    # After two failed starts, unsaved text stays on disk until a start succeeds.
    with start(v, home, [note], "notes.py", fresh=True) as app:
        v.key(CTRL, "End")
        type_text(v, "y = 2\n")
        wait_for(lambda: journals(home), "no journal", 5)
        sleep(1.5)
        app.process.kill()
        app.process.wait(timeout=5)
    kept = journals(home)
    (state / "starting").write_text("attempts=2\n")
    with start(v, home, [note], "notes.py", name="guarded") as app:
        app.wait("for the next start")
        app.wait("session restored=0 recovered=0")
        assert journals(home) == kept
        v.key(CTRL, "q")
        assert app.process.wait(timeout=10) == 0
    with start(v, home, [], "notes.py", name="recovered") as app:
        app.wait("message Recovered 1 unsaved buffer")
        assert app.clipboard() == b"x = 1\ny = 2\n"
        v.key(CTRL, "q")
        assert app.process.wait(timeout=10) == 0


def newer_journal(v, home):
    configure(home)
    note = home / "notes.py"
    note.write_text("x = 1\n")
    with start(v, home, [note], "notes.py", fresh=True) as app:
        v.key(CTRL, "End")
        type_text(v, "y = 2\n")
        wait_for(lambda: journals(home), "no journal", 5)
        sleep(1.5)
        app.process.kill()
        app.process.wait(timeout=5)
    metas = list((home / ".local/state/stc/recovery").rglob("*.meta"))
    assert len(metas) == 1
    metas[0].write_text(metas[0].read_text().replace("format=1", "format=2"))
    files = sorted(p for p in metas[0].parent.iterdir() if p.name.startswith(metas[0].stem))
    contents = {p: p.read_bytes() for p in files}
    for attempt in range(2):
        with start(v, home, [], name=f"newer{attempt}") as app:
            app.wait("1 unsaved buffer(s) from a different STC version are kept in")
            v.key(CTRL, "q")
            assert app.process.wait(timeout=10) == 0
        assert {p: p.read_bytes() for p in files if p.exists()} == contents, "newer journal changed"


def corrupt_state(v, home):
    state = home / ".local/state/stc"
    shutil.rmtree(state, ignore_errors=True)
    state.mkdir(parents=True)
    garbage = b"\xff\xfe[[[ not ini \x00\n=\n[group 0]\ntabs=;;;\nactive=999999999999\n"
    for name in ("session.ini", "latex.ini", "python.ini", "starting"):
        (state / name).write_bytes(garbage)
    config = home / ".config/stc"
    config.mkdir(parents=True, exist_ok=True)
    (config / "settings-user.ini").write_bytes(garbage)
    note = home / "notes.tex"
    note.write_text("Text.\n")
    with start(v, home, [note], "notes.tex") as app:
        app.wait("dialog settings-user.ini has 3 invalid lines")
        sleep(0.4)
        v.key("Escape")
        sleep(0.3)
        v.key(CTRL, "End")
        type_text(v, "More.\n")
        app.save()
        v.key(CTRL, "q")
        assert app.process.wait(timeout=10) == 0
    assert note.read_text() == "Text.\nMore.\n"
    configure(home)


def full_disk(v, home):
    if not shutil.which("prlimit"):
        print("full_disk skipped: no prlimit", flush=True)
        return
    configure(home)
    limited = home / "limited-stc"
    # A file size limit of 1 MiB: writing a 2 MiB journal or file fails with EFBIG.
    limited.write_text(f"#!/bin/sh\nexec prlimit --fsize=1048576 {APP} \"$@\"\n")
    limited.chmod(0o755)
    data = home / "data.txt"
    data.write_text("0123456789abcdef\n" * (2 * 1024 * 1024 // 17))
    before = data.read_bytes()
    with start(v, home, [data], "data.txt", fresh=True, app=limited) as app:
        v.key(CTRL, "Home")
        type_text(v, "edit ")
        app.wait("are not protected against a crash", timeout=10)
        # The reason is the system's text for EFBIG, in the desktop's language.
        assert re.search(r"could not be written \(.+\)", app.text())
        count = app.text().count("save ")
        v.key(CTRL, "s")
        wait_for(lambda: app.text().count("save ") > count, "no save attempt", 10)
        sleep(0.3)
        assert app.process.poll() is None, "STC ended on a write past the size limit"
        assert data.read_bytes() == before, "the file changed after a failed save"
        assert not [p for p in home.iterdir() if p.name.startswith(".data.txt")], "temporary file left"
        assert "saved bytes=" not in app.text()
        app.wait("dialog Could not save")
        sleep(0.3)
        v.key("Return")
        # Hot exit cannot keep the text without the journal, so quitting asks.
        v.key(CTRL, "q")
        app.wait("dialog Unsaved changes cannot be kept")
        sleep(0.3)
        v.key("Return")  # Cancel, the default.
        app.wait("answer 0", count=2)
        sleep(0.3)
        assert app.process.poll() is None, "quit without the text"
        v.key(CTRL, "q")
        app.wait("dialog Unsaved changes cannot be kept", count=2)
        sleep(0.3)
        v.key(ALT, "q")  # Quit Anyway.
        assert app.process.wait(timeout=10) == 0
    data.unlink()


ALT = "Alt_L"


def run():
    with desktop() as (v, home):
        v.env.update(STC_TRACE="1")
        tests = [update_keeps_text, icon_shows, project_type, restart_into_update, crash_guard, newer_journal, corrupt_state, full_disk]
        only = sys.argv[1:]
        for test in tests:
            if not only or test.__name__ in only:
                test(v, home)
                print(test.__name__, flush=True)
    print("Beta tests passed")


if __name__ == "__main__":
    run()
