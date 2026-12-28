"""STC 0.6.5: Python runs and prompts in tabs, after the pythonREPL package.

Run with `python3 tests/repl.py [test ...]`. Each test starts STC in a private
home and reads a REPL tab by selecting all of it and copying.
"""

import re
import shutil
import sys
from pathlib import Path

from editor import CTRL, desktop, put, selected, sleep, wait_for
from project import command
from workflow import ALT, SHIFT, configure, start, type_text

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "bench"))
import display  # noqa: E402

# Outside the repository, so that no real .venv above it is found.
display.WORK = Path("/tmp")

PROMPT = ">>> "


def settings(home, **values):
    configure(home)
    lines = "".join(f"{k}={v}\n" for k, v in values.items())
    (home / ".config/stc/settings-user.ini").write_text("[editor]\n[Python]\n" + lines)


def make_env(folder):
    """An environment whose python is the system one, found through a link."""
    (folder / "bin").mkdir(parents=True)
    (folder / "bin/python").symlink_to(shutil.which("python3"))
    (folder / "pyvenv.cfg").write_text(f"home = /usr/bin\nversion = {sys.version_info[0]}.{sys.version_info[1]}.1\n")
    return folder / "bin/python"


def screen(v):
    """The text of the tab in front. Leaves the caret at its end."""
    put(v, b"")
    v.key(CTRL, "a")
    v.key(CTRL, "Insert")  # Ctrl+C would interrupt when there is no text yet.
    sleep(0.1)
    text = selected(v, "clipboard").decode()
    v.key(CTRL, "End")
    return text


def shows(v, needle, timeout=8):
    seen = [""]

    def check():
        seen[0] = screen(v)
        return needle(seen[0]) if callable(needle) else needle in seen[0]

    wait_for(check, lambda: f"{needle!r} not in:\n{seen[0]}", timeout)
    return seen[0]


def alive(pid):
    try:
        return Path(f"/proc/{pid}/stat").read_text().rsplit(")", 1)[1].split()[0] != "Z"
    except FileNotFoundError:
        return False


def started(app, count=1):
    app.wait("repl started pid=", timeout=15, count=count)
    pid, python, source, cwd, args = re.findall(
        r"repl started pid=(\d+) python=(.*?) source=(.*?) cwd=(.*?) args=(.*)", app.text())[-1]
    return int(pid), python, source, cwd, args


def run_file(v, home):
    """F5 saves every changed file and runs the current one in a new tab."""
    settings(home)
    proj = home / "run"
    proj.mkdir()
    (proj / "helper.py").write_text("value = 1\n")
    (proj / "main.py").write_text("import os, sys, helper\nprint('é', helper.value, os.getcwd())\n"
                                  "print('err', file=sys.stderr)\n")
    with start(v, home, [proj / "main.py", proj / "helper.py"], "helper.py", fresh=True) as app:
        v.key(CTRL, "End")
        type_text(v, "value = 2\n")
        v.key(CTRL, "Page_Up")
        display.wait_window(v, "main.py")
        v.key("F5")
        pid, python, source, cwd, args = started(app)
        assert (source, cwd, args) == ("from PATH", str(proj), str(proj / "main.py")), app.text()
        assert (proj / "helper.py").read_text() == "value = 1\nvalue = 2\n"
        display.wait_window(v, "Python")
        text = shows(v, "***Python ended***")
        assert text == f"[Python interpreter (from PATH): {python}]\n\né 2 {proj}\nerr\n\n***Python ended***\n", text
        # The ended tab is read-only, is not a changed file and closes without a question.
        type_text(v, "x")
        v.key("Return")
        assert screen(v) == text
        # A second run gets a tab of its own.
        v.key(CTRL, "w")
        display.wait_window(v, "main.py")
        v.key("F5")
        started(app, 2)
        assert "dialog" not in app.text() and "panel shown" not in app.text(), app.text()
        # A traceback line opens its file with a double click or the command.
        shows(v, "***Python ended***")
        v.key(CTRL, "w")
        display.wait_window(v, "main.py")
        v.key(CTRL, "End")
        type_text(v, "x = nothing\n")
        v.key("F5")
        started(app, 3)
        shows(v, "NameError")
        command(v, "traceback location")
        app.wait(f"repl location {proj / 'main.py'}:4")
        display.wait_window(v, "main.py")
    print("run_file: saves all, runs in a tab with python -u, read-only at the end, traceback")


def changed_outside(v, home):
    """F5 looks at the disk first, so the tab shows what runs. A tab with changes asks."""
    settings(home)
    proj = home / "outside"
    proj.mkdir()
    main = proj / "main.py"
    main.write_text("print('first')\n")
    with start(v, home, [main], "main.py", fresh=True) as app:
        app.wait("menus filled")
        sleep(0.5)
        main.write_text("print('second')\n")
        v.key("F5")
        app.wait("message Reloaded main.py from disk.")
        display.wait_window(v, "Python")
        assert "\nsecond\n" in shows(v, "***Python ended***")
        v.key(CTRL, "w")
        display.wait_window(v, "main.py")
        sleep(0.3)
        assert app.clipboard() == b"print('second')\n", app.clipboard()
        v.key("End")
        type_text(v, "# mine")
        main.write_text("print('third')\n")
        v.key("F5")
        app.wait("dialog “main.py” changed on disk")
        sleep(0.3)
        v.key("Escape")
        app.wait("message Run cancelled: main.py was not saved.")
        assert main.read_text() == "print('third')\n" and app.text().count("repl started pid=") == 1
    print("changed_outside: the tab is read again before it runs")


def run_what_was_asked(v, home):
    """F5 runs the document that was in front, under its last name, with the text that its tab shows."""
    # They import this file.
    from projects import focus
    from python import FAKE, dirty, python_settings
    from safety import save_over

    script = "from pathlib import Path\nPath(__file__).with_name('result.txt').write_text('%s')\n"
    proj = home / "asked"
    main, other, result = proj / "main.py", proj / "other.py", proj / "result.txt"

    def fresh(text=script % "FIRST"):
        shutil.rmtree(proj, ignore_errors=True)
        proj.mkdir()
        other.write_text("v = 1\n")
        if text:
            main.write_text(text)

    def replace(text):
        (proj / "new").write_text(text)
        (proj / "new").rename(main)

    def shown(app):
        """What ran, and the text of the tab."""
        wait_for(result.exists, lambda: app.text()[-2500:], 15)
        display.wait_window(v, "Python")
        sleep(0.3)
        v.key(CTRL, "w")
        focus(v, ".py")
        sleep(0.3)
        return result.read_text(), app.clipboard().decode()

    # Made after its tab was opened, and a preview, which is no text with changes.
    settings(home)
    for text in ("", "#" + "a" * 270_000 + "\n" + script % "FIRST"):
        fresh(text)
        with start(v, home, [main], "main.py", fresh=True) as app:
            app.wait("menus filled")
            sleep(0.5)
            replace(script % "SECOND")
            v.key("F5")
            app.wait("message Reloaded main.py from disk.")
            assert shown(app) == ("SECOND", script % "SECOND"), app.text()[-2000:]
            assert "unsaved edits" not in app.text()
            type_text(v, "#")  # And the text can be edited.
            wait_for(lambda: dirty(v, "main.py"), "read-only")
            app.process.kill()

    # Changed while a large file is read again, which F5 waits for.
    fresh()
    log = proj / "log.txt"
    log.write_text("short\n")
    with start(v, home, [log, main], "main.py", fresh=True) as app:
        app.wait("menus filled")
        sleep(0.5)
        log.write_text("one two three\n" * (9 << 20))
        v.key("F5")
        sleep(0.25)
        assert "repl opened" not in app.text()
        replace(script % "SECOND")
        assert shown(app) == ("SECOND", script % "SECOND"), app.text()[-2000:]
        app.process.kill()

    v.env["FAKE_LSP_DELAY_MS"] = "2000"
    try:
        python_settings(home, type_checker="none", ruff_command=FAKE, format_on_save="true", format_timeout_ms="9000")

        def formatting(app, tab):
            """The tab is changed, and F5 in the other one waits for its save."""
            app.wait("lsp Ruff ready", 20)
            v.key(ALT, tab)
            focus(v, "other.py")
            type_text(v, "x")
            wait_for(lambda: dirty(v, "other.py"), "not changed")
            v.key(ALT, "2")
            focus(v, "main.py")
            v.key("F5")
            app.wait("message Formatting other.py")

        # Changed while another file is saved.
        fresh()
        with start(v, home, [other, main], "main.py", fresh=True) as app:
            formatting(app, "1")
            replace(script % "SECOND")
            assert shown(app) == ("SECOND", script % "SECOND"), app.text()[-2000:]
            app.process.kill()

        # Changed by you as well: neither text is lost, and nothing runs.
        fresh()
        with start(v, home, [other, main], "main.py", fresh=True) as app:
            formatting(app, "1")
            type_text(v, "#")
            replace(script % "SECOND")
            app.wait("message Not run: main.py changed on disk, and you have changes too.", 10)
            sleep(0.5)
            assert "repl opened" not in app.text() and not result.exists()
            assert app.clipboard().decode() == "#" + script % "FIRST" and main.read_text() == script % "SECOND"
            app.process.kill()

        # Closed meanwhile.
        fresh()
        with start(v, home, [other, main], "main.py", fresh=True) as app:
            formatting(app, "1")
            v.key(CTRL, "w")
            app.wait("message Not run: main.py was closed.", 10)
            sleep(0.5)
            assert "repl opened" not in app.text() and not result.exists()
            app.process.kill()

        # Save As gives it another name.
        fresh()
        with start(v, home, [main], "main.py", fresh=True) as app:
            app.wait("lsp Ruff ready", 20)
            v.key(CTRL, "End")
            type_text(v, "x = 1")
            save_over(v, proj / "copy.py")
            app.wait("message Formatting main.py")
            focus(v, "main.py")
            v.key("F5")
            assert "saved bytes" not in app.text()  # Not yet.
            wait_for(result.exists, lambda: app.text()[-2500:], 15)
            assert re.findall(r"repl started .* args=(.*)", app.text()) == [str(proj / "copy.py")], app.text()[-2000:]
            app.process.kill()
    finally:
        del v.env["FAKE_LSP_DELAY_MS"]
    print("run_what_was_asked: made later, a preview, changed in three ways or closed meanwhile, and with a new name")


def prompt(v, home):
    """A prompt's input is edited, sent and recalled; its output cannot change."""
    settings(home)
    path = home / "a.txt"
    path.write_text("hello\n")
    with start(v, home, [path], "a.txt", fresh=True) as app:
        v.key(CTRL, "F4")
        pid, _, source, cwd, args = started(app)
        assert (source, cwd, args) == ("from PATH", str(home), "-i"), app.text()
        display.wait_window(v, "Python >>")
        head = shows(v, lambda t: t.endswith(PROMPT))
        assert re.search(r"^minimap group=0 Python.* at x=\d+", app.text(), re.M), app.text()  # As beside a file.
        # And its lines are numbered.
        data = v.pixels((262, 38, 40, 22))
        assert sum(data[i] > 110 for i in range(0, len(data), 4)) > 5, "no line numbers"
        type_text(v, "x = 41\n")
        shows(v, lambda t: t.endswith("41\n" + PROMPT))
        type_text(v, "print(x)\n")
        text = shows(v, lambda t: t.endswith("print(x)\n41\n" + PROMPT))
        assert text == head + "x = 41\n" + PROMPT + "print(x)\n41\n" + PROMPT, text
        # The start of the input stops Backspace, Ctrl+Backspace, Left and Home.
        for keys in (["BackSpace"], [CTRL, "BackSpace"], ["Left"], [SHIFT, "Left"], ["Home"]):
            v.key(*keys)
        type_text(v, "bc")
        v.key("Home")
        v.key("BackSpace")
        v.key("Left")
        type_text(v, "a")
        assert screen(v) == text + "abc"
        v.key(SHIFT, "Home")
        v.key("BackSpace")
        type_text(v, "one two")
        v.key(CTRL, "BackSpace")
        assert screen(v) == text + "one "
        v.key(CTRL, "BackSpace")
        v.key(CTRL, "BackSpace")
        assert screen(v) == text
        # Undo covers what is being typed, not the output.
        type_text(v, "zz")
        for _ in range(4):
            v.key(CTRL, "z")
        assert screen(v) == text
        # Line commands and typing with the caret in the output do nothing.
        type_text(v, "q")
        for keys in ([CTRL, SHIFT, "k"], [CTRL, SHIFT, "Up"], [CTRL, SHIFT, "d"], [CTRL, "slash"], [CTRL, "j"]):
            v.key(*keys)
        v.key(CTRL, "Home")
        type_text(v, "typed")
        v.key("Delete")
        v.key("BackSpace")
        v.key(CTRL, "v")
        assert screen(v) == text + "q"
        v.key("Escape")  # Clears the input.
        assert screen(v) == text
        # History, by what was typed.
        v.key("Up")
        assert screen(v) == text + "print(x)"
        v.key("Up")
        assert screen(v) == text + "x = 41"
        v.key("Down")
        v.key("Down")
        assert screen(v) == text
        type_text(v, "x")
        v.key("Up")
        assert screen(v) == text + "x = 41"
        v.key("Escape")
        # Enter sends the input wherever the caret is.
        type_text(v, "input()")
        v.key(CTRL, "Home")
        v.key("Return")
        sleep(0.3)
        type_text(v, "abc\n")
        text = shows(v, lambda t: t.endswith("input()\nabc\n'abc'\n" + PROMPT))
        # Output that comes while typing goes before the input.
        type_text(v, "import threading\n")
        sleep(0.3)
        type_text(v, "threading.Timer(1, print, (7,)).start()\n")
        sleep(0.2)
        type_text(v, "typing")
        text = shows(v, lambda t: "\n" + PROMPT + "7\n" in t)
        assert text.endswith(PROMPT + "7\ntyping"), text
        type_text(v, "z")
        assert screen(v).endswith("typingz")
        # Ctrl+L leaves the prompt line only.
        v.key(CTRL, "l")
        app.wait("repl cleared")
        v.key("Return")
        text = shows(v, lambda t: t.endswith(PROMPT))
        assert "import threading" not in text, text
        # Ctrl+C copies a selection, and interrupts when there is none.
        type_text(v, "while True: pass\n\n")
        sleep(0.5)
        v.key(CTRL, "a")
        v.key(CTRL, "c")
        sleep(0.5)
        copied = selected(v, "clipboard").decode()
        assert copied.endswith(PROMPT + "while True: pass\n\n... "), repr(copied[-60:])
        assert "KeyboardInterrupt" not in screen(v)
        v.key(CTRL, "c")
        shows(v, lambda t: t.endswith("KeyboardInterrupt\n" + PROMPT))
        assert alive(pid)
        # An interrupt keeps the prompt; Kill ends it.
        type_text(v, "while True: pass\n\n")
        sleep(0.5)
        command(v, "interrupt repl")
        shows(v, lambda t: t.endswith("KeyboardInterrupt\n" + PROMPT))
        v.click(500, 300, 3)  # The context menu; its last entry is End Python Process.
        app.wait("repl menu")
        sleep(0.3)
        v.key("Up")
        v.key("Return")
        shows(v, "\n***Python stopped***\n")
        assert not alive(pid)
        v.key(CTRL, "c")  # Nothing to interrupt any more.
        sleep(0.2)
        assert "Nothing is running" not in app.text()
        # Closing a tab stops its process.
        v.key(CTRL, "F4")
        pid = started(app, 2)[0]
        v.key(CTRL, "w")
        wait_for(lambda: not alive(pid), "the process outlived its tab", 5)
        # So does leaving STC, and the session does not bring the tab back.
        v.key(CTRL, "F4")
        pid = started(app, 3)[0]
        v.key(CTRL, "s")
        app.wait("message A tab that runs Python is not a file")
        v.key(CTRL, "q")
        assert app.process.wait(timeout=10) == 0
        wait_for(lambda: not alive(pid), "the process outlived STC", 5)
        assert "dialog" not in app.text() and not list((home / ".local/state/stc").rglob("*.meta"))
    with start(v, home, [], "a.txt") as app:
        sleep(0.5)
        assert "repl opened" not in app.text(), app.text()
    print("prompt: input, history, protected output, clear, interrupt, kill, close and quit")


def discovery(v, home):
    """Which Python: the setting, the nearest .venv above the file, then PATH."""
    settings(home)
    proj = home / "proj"
    deep = proj / "pkg/deep"
    deep.mkdir(parents=True)
    outer = make_env(proj / ".venv")
    inner = make_env(proj / "pkg/.venv")
    fixed = make_env(home / "fixed")
    for folder in (deep, proj, home):
        (folder / "f.py").write_text("import os\nprint(os.environ.get('VIRTUAL_ENV'), os.environ.get('FROM_PROFILE'))\n")
    # The login shell's PATH and variables reach Python.
    other = home / "opt/bin"
    other.mkdir(parents=True)
    (other / "python3").symlink_to(shutil.which("python3"))
    (home / ".profile").write_text(f'echo noise\nexport FROM_PROFILE=yes\nexport PATH="{other}:$PATH"\n')
    cases = [
        ({}, deep, inner, "auto-detected"),
        ({}, proj, outer, "auto-detected"),
        ({}, home, other / "python3", "from PATH"),
        ({"python_venv_path": "~/fixed"}, deep, fixed, "python_venv_path setting"),
        ({"python_venv_path": "~/gone"}, deep, inner, "auto-detected"),
    ]
    for values, folder, python, source in cases:
        settings(home, type_checker="none", ruff="false", **values)
        with start(v, home, [proj, folder / "f.py"], "f.py", fresh=True) as app:
            v.key("F5")
            got = started(app)
            assert got[1:3] == (str(python), source), (got, python, source)
            text = shows(v, "***Python ended***")
            assert f"[Python interpreter ({source}): {python}]\n\n" in text, text
            env = python.parent.parent if source != "from PATH" else None
            assert f"\n{env} yes\n" in text, text
            if "gone" in str(values):
                assert text.startswith("[python_venv_path: "), text
            # The language servers get the same environment.
            if folder != home:
                assert f" python={python} " in app.text(), app.text()
    (home / ".profile").unlink()
    print("discovery: setting, nearest .venv, PATH of the login shell")


def panes(v, home):
    """The tab opens in the next pane, in a fixed one or in place."""
    path = home / "p.py"
    path.write_text("print('ran')\n")
    for value, groups in (("true", [0, 1]), ("2", [0, 0, 2]), ("false", [0, 0]), ("7", [0, 0])):
        settings(home, open_repl_in_group=value)
        with start(v, home, [path], "p.py", fresh=True) as app:
            for n, group in enumerate(groups):
                if n:
                    v.key(CTRL, "w")
                    v.key(CTRL, "k")
                    v.key(CTRL, "Right" if n == 1 else "Down")
                    app.wait("pane created", count=n)
                    v.key(CTRL, "1")
                    sleep(0.4)
                v.key("F5")
                started(app, n + 1)
                got = re.findall(r"repl opened group=(\d)", app.text())[-1]
                assert got == str(group), (value, n, got, group)
                shows(v, "ran\n\n***Python ended***")
    print("panes: next pane, fixed group, same pane")


def options(v, home):
    """view_auto_close and history_arrows."""
    settings(home, view_auto_close="true", history_arrows="false")
    path = home / "o.py"
    path.write_text("print('ran')\n")
    with start(v, home, [path], "o.py", fresh=True) as app:
        v.key("F5")
        app.wait("repl ended", timeout=10)
        display.wait_window(v, "o.py")
        v.key(CTRL, "F4")
        started(app, 2)
        text = shows(v, lambda t: t.endswith(PROMPT))
        type_text(v, "a = 1\n")
        text = shows(v, lambda t: t.endswith("a = 1\n" + PROMPT))
        v.key(ALT, "p")
        shows(v, lambda t: t == text + "a = 1")
        v.key(ALT, "n")
        shows(v, lambda t: t == text)
        type_text(v, "exit()\n")
        app.wait("repl ended", timeout=10, count=2)
        display.wait_window(v, "o.py")
    print("options: view_auto_close, history_arrows")


def output(v, home):
    """Progress bars, colours, a flood, and a tab in a hidden and a second view."""
    settings(home)
    path = home / "bar.py"
    path.write_text("import sys, time\nfor i in range(4):\n    sys.stderr.write(f'\\r{i * 25}%')\n    time.sleep(0.12)\n"
                    "print('\\r\\x1b[32mdone\\x1b[0m')\nname = input('Name? ')\nprint('Hi', name)\n")
    flood = home / "flood.py"
    flood.write_text("import sys\ni = 0\nwhile True:\n    i += 1\n    sys.stdout.write(f'line {i} ' + 'x' * 60 + '\\n')\n")
    with start(v, home, [path, flood], "flood.py", fresh=True) as app:
        v.key(CTRL, "Page_Up")
        v.key("F5")
        started(app)
        v.key(CTRL, "Page_Up")  # The output comes while another tab is in front.
        sleep(1)
        command(v, "Next")
        while "Python" not in " ".join(display.titles(v)):
            v.key(CTRL, "Page_Down")
            sleep(0.2)
        shows(v, lambda t: t.endswith("]\n\ndone\nName? "))
        type_text(v, "Ada\n")
        shows(v, "Name? Ada\nHi Ada\n\n***Python ended***")
        v.key(CTRL, "w")
        sleep(0.2)
        while "flood.py" not in " ".join(display.titles(v)):
            v.key(CTRL, "Page_Down")
            sleep(0.2)
        v.key("F5")
        pid = started(app, 2)[0]
        sleep(4)
        rss = int(re.search(r"VmRSS:\s+(\d+)", Path(f"/proc/{app.process.pid}/status").read_text())[1]) // 1024
        # STC answers while the flood runs.
        clock = display.clock()
        command(v, "kill repl")
        app.wait("repl ended killed=1", timeout=5)
        took = display.clock() - clock
        assert not alive(pid)
        assert took < 3 and rss < 400, (took, rss)
        v.key(CTRL, "w")
    print(f"output: progress bar, colours, input(), flood killed after {took:.1f} s at {rss} MiB")


def cells(v, home):
    """F9 sends the selection, the "# %%" cell or the statement to a prompt that keeps its variables."""
    settings(home)
    f = home / "work.py"
    f.write_text("import math\n\n\ndef area(r):\n    return math.pi * r ** 2\n\n\nr = 2\nround(area(r), 3)\n")
    with start(v, home, [f], "work.py", fresh=True) as app:
        sleep(0.4)
        for n in range(4):  # Statement by statement, with the caret going on.
            v.key("F9")
            app.wait("run statement line=", count=n + 1)
        started(app)
        app.wait("cell sent line=9", timeout=10)
        lines = re.findall(r"^run statement line=(\d+)", app.text(), re.M)
        assert lines == ["1", "4", "8", "9"], lines
        # The file kept the focus, and the prompt is in a pane beside it.
        type_text(v, "x")
        assert app.clipboard().decode() == f.read_text() + "x"
        v.key("BackSpace")
        v.key(CTRL, "2")
        text = shows(v, lambda t: t.endswith("12.566\n" + PROMPT))
        assert "import math\n" in text and "__stc_cell__" not in text and "def area(r):\n" in text, text
        type_text(v, "r + 1\n")  # Its variables are there to type with.
        shows(v, lambda t: t.endswith("3\n" + PROMPT))
    # Cells, an error with the file's own line numbers, and the selection.
    f.write_text("a = 1\n# %% One\nb = a + 1\n\nprint('b is', b)\n# %% Two\nc = b / 0\n")
    with start(v, home, [f], "work.py", fresh=True) as app:
        sleep(0.4)
        v.key(SHIFT, "F9")
        app.wait("run cell line=1")
        app.wait("cell sent line=1", timeout=10)
        v.key(SHIFT, "F9")
        v.key("F9")
        app.wait("cell sent line=6", timeout=10)
        v.key(CTRL, "2")
        text = shows(v, lambda t: "ZeroDivisionError" in t and t.endswith(PROMPT))
        assert "\nb is 2\n" in text and f'File "{f}", line 7, in <module>' in text and "c = b / 0" in text, text
        assert "__stc_cell__" not in text and "<stdin>" not in text, text
        v.key(CTRL, "1")
        v.key(CTRL, "Home")
        v.key("Down")
        v.key("Down")
        v.key(SHIFT, "End")
        v.key("F9")
        app.wait("run selection line=3")
        app.wait("cell sent line=3")
        # The editor's text runs, which need not be saved. A closed prompt is replaced.
        v.key(CTRL, "End")
        type_text(v, "# %%\nlast = 5\n")
        v.key("Up")
        command(v, "python kill")
        sleep(0.3)
        v.key("F9")
        app.wait("cell sent line=8", timeout=10)
        assert f.read_text().endswith("c = b / 0\n")


TESTS = [run_file, changed_outside, run_what_was_asked, prompt, discovery, panes, options, output, cells]


def run():
    wanted = set(sys.argv[1:])
    for test in TESTS:
        if wanted and test.__name__ not in wanted:
            continue
        with desktop() as (v, home):
            v.env.update(STC_TRACE="1")
            print(test.__name__, flush=True)
            test(v, home)
    print("REPL tests passed")


if __name__ == "__main__":
    run()
