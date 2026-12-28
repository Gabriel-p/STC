"""Milestone 4 workflows: Python language services, runs and prompts.

sync_and_offsets drives a fake server that speaks UTF-16 (and then UTF-8) and
checks that its copy of the text matches the saved file after typing an emoji,
accents and tabs, deleting across lines, undoing, completing and formatting. It
also checks that every diagnostic lands on the bytes the server meant.

slow_server delays every server message by 1.5 s while typing in front of a
diagnostic, then saves with format on save timing out.

The exit test is python_scenario, the DESIGN.md Python scenario with ty and
Ruff: two environments, switching interpreters, formatting, a breakpoint, a run,
inspecting an object, an interrupt, a traceback and a killed language server.
tools_absent repeats the basics with neither tool installed.
"""

import os
import re
import shutil
import signal
import subprocess as sp
import sys
from pathlib import Path

from editor import CTRL, desktop, sleep, wait_for
from workflow import ALT, SHIFT, configure, start, type_text

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "bench"))
import display  # noqa: E402
from display import titles  # noqa: E402
from repl import PROMPT, shows, started  # noqa: E402

# Outside the repository, so that no real .venv above it is found.
display.WORK = Path("/tmp")

HERE = Path(__file__).resolve().parent
FAKE = HERE / "fake_lsp.py"
EMOJI = "U1F600"  # Mapped to a spare keycode for the test.


def latencies(text, since=0):
    return [int(n) / 1000 for n in re.findall(r"edit us=(\d+)", text[since:])]


def p95(values):
    values = sorted(values)
    return values[max(0, int(len(values) * 0.95 + 0.5) - 1)]


def type_paced(v, text, gap=0.03):
    """Types one key per frame so every edit gets its own latency record."""
    for ch in text:
        type_text(v, ch)
        sleep(gap)


def command(v, name):
    v.key(CTRL, SHIFT, "p")
    sleep(0.25)
    type_text(v, name)
    sleep(0.2)
    v.key("Return")
    sleep(0.25)


def python_settings(home, **values):
    configure(home)
    lines = "".join(f"{k}={v}\n" for k, v in values.items())
    (home / ".config/stc/settings-user.ini").write_text("[editor]\n[Python]\n" + lines)


def map_keys(v):
    """Gives the emoji and é keysyms spare keycodes, so they can be typed."""
    sp.run(["xmodmap", "-e", f"keycode 200 = {EMOJI}", "-e", "keycode 201 = eacute"], env=v.env, check=True)


def last_diagnostics(text, name, server=0):
    found = re.findall(rf"diagnostics {re.escape(name)} server={server} count=\d+ version=(\d+) at=(.*)\n", text)
    if not found:
        return None, []
    version, at = found[-1]
    spans = [tuple(map(int, item.split(":")[0].split("-"))) for item in at.split()]
    return int(version), spans


def todo_spans(data):
    spans, at = [], data.find(b"TODO")
    while at >= 0:
        spans.append((at, at + 4))
        at = data.find(b"TODO", at + 4)
    return spans


def check_sync(app, path, dump, name):
    """The server's copy equals the saved file, and diagnostics sit on each TODO."""
    app.save()
    data = path.read_bytes()
    wait_for(lambda: dump.exists() and dump.read_bytes() == data,
             f"server text differs:\n{dump.read_bytes() if dump.exists() else None!r}\n{data!r}", 10)
    wait_for(lambda: last_diagnostics(app.text(), name)[1] == todo_spans(data),
             f"diagnostics {last_diagnostics(app.text(), name)} for {todo_spans(data)}:\n{app.text()[-2000:]}", 10)


def sync_and_offsets(v, home):
    map_keys(v)
    for encoding in ("utf-16", "utf-8"):
        print("sync", encoding, flush=True)
        dump = home / "dump.txt"
        dump.unlink(missing_ok=True)
        python_settings(home, type_checker="pyright", pyright_command=FAKE, ruff="false")
        v.env.update(FAKE_LSP_DUMP=str(dump), FAKE_LSP_ENCODING=encoding)
        path = home / "sync.py"
        path.write_bytes("# café TODO\nx = 'naïve'\t# TODO 😀\n\tTODO\n".encode())
        try:
            with start(v, home, [path], "sync.py", fresh=True) as app:
                app.wait(f"lsp Pyright ready encoding={encoding}", timeout=10)
                app.wait("diagnostics sync.py server=0")
                check_sync(app, path, dump, "sync.py")
                # An emoji and accents in front of a diagnostic on the same line.
                v.key(CTRL, "Home")
                v.key("End")
                for _ in range(4):
                    v.key("Left")
                v.key(EMOJI)
                v.key("eacute")
                v.key("Tab")
                check_sync(app, path, dump, "sync.py")
                # Across lines: join two lines, delete a line, undo, then type after an emoji.
                v.key("Down")
                v.key("End")
                v.key("Delete")
                v.key(CTRL, SHIFT, "k")
                v.key(CTRL, "z")
                check_sync(app, path, dump, "sync.py")
                v.key(CTRL, "End")
                type_text(v, "y = 1  ")
                v.key(EMOJI)
                type_text(v, " TODO   \n")
                check_sync(app, path, dump, "sync.py")
                # Completion inserts the server's best item.
                type_text(v, "z = fa")
                v.key(CTRL, "space")
                app.wait("completion items=3")
                sleep(0.3)
                v.key("Return")
                sleep(0.2)
                check_sync(app, path, dump, "sync.py")
                assert b"z = fake_alpha" in path.read_bytes(), path.read_bytes()
                # Hover asks with the caret's position, here after an emoji.
                v.key(CTRL, "Home")
                v.key("Down")
                v.key("End")
                v.key(CTRL, "k")
                v.key(CTRL, "i")
                app.wait("hover fake hover at 1:")
                hover = re.findall(r"hover fake hover at 1:(\d+)", app.text())[-1]
                line1 = path.read_bytes().split(b"\n")[1].decode()
                expected = len(line1.encode("utf-16-le")) // 2 if encoding == "utf-16" else len(line1.encode())
                assert int(hover) == expected, (hover, expected, line1)
                v.key("Escape")
                # Formatting removes trailing spaces through the server's edits.
                python_settings(home, type_checker="none", ruff_command=FAKE, format_on_save="false")
            # Formatting comes from the lint server.
            with start(v, home, [path], "sync.py", fresh=True) as app:
                app.wait(f"lsp Ruff ready encoding={encoding}", timeout=10)
                app.wait("diagnostics sync.py server=1")
                v.key(CTRL, "k")
                v.key(CTRL, "f")
                app.wait("message Formatted.")
                app.save()
                assert not re.search(rb" +\n", path.read_bytes()), path.read_bytes()
                # A versioned edit for the current text applies.
                todos = path.read_bytes().count(b"TODO")
                command(v, "organize imports")
                app.wait("message Organized imports.")
                app.save()
                assert path.read_bytes().count(b"TODO") == todos - 1 and b"DONE" in path.read_bytes()
        finally:
            for key in ("FAKE_LSP_DUMP", "FAKE_LSP_ENCODING"):
                v.env.pop(key, None)


def dirty(v, name):
    return any(t.startswith("* ") and f"/{name}" in t for t in titles(v))


def slow_server(v, home):
    """Every server message waits 1.5 s. Typing stays fast, stale diagnostics are
    dropped, and format on save times out to an unformatted save."""
    print("slow server", flush=True)
    map_keys(v)
    dump = home / "slow-dump.txt"
    python_settings(home, type_checker="pyright", pyright_command=FAKE, ruff_command=FAKE,
                    format_on_save="true", format_timeout_ms="1000")
    v.env.update(FAKE_LSP_DELAY_MS="1500", FAKE_LSP_DUMP=str(dump))
    path = home / "slow.py"
    path.write_bytes(b"x = 1  \n# TODO here\n")
    try:
        with start(v, home, [path], "slow.py", fresh=True) as app:
            app.wait("lsp Ruff ready", timeout=15)
            app.wait("lsp Pyright ready", timeout=15)
            app.wait("diagnostics slow.py server=0", timeout=15)
            mark = len(app.text())
            # Type an emoji and text in front of the diagnostic while replies lag.
            v.key(CTRL, "Home")
            v.key("Down")
            v.key(EMOJI)
            sleep(0.03)
            type_paced(v, "abc ")
            v.key(CTRL, "Home")
            v.key("End")
            type_paced(v, " # more text typed while the server is slow")
            sleep(0.2)
            typed = latencies(app.text(), mark)
            # The private X server adds a 16-19 ms floor to every key, so this checks for
            # stalls and for STC's own frame time; the benchmarks judge the 20 ms budget.
            frames = [int(n) / 1000 for n in re.findall(r"edit us=\d+ frame=(\d+)", app.text()[mark:])]
            assert len(typed) >= 40 and max(typed) < 100 and p95(frames) < 8, (typed, frames)
            # Save: Ruff's formatting times out, so the requested text is saved as typed.
            expected = "x = 1   # more text typed while the server is slow\n😀abc # TODO here\n".encode()
            saves = app.saves()
            v.key(CTRL, "s")
            wait_for(lambda: app.saves() > saves, "no save:\n" + app.text()[-2000:], 10)
            app.wait("message Saved slow.py · not formatted: Ruff did not answer in time")
            assert path.read_bytes() == expected, path.read_bytes()
            assert not dirty(v, "slow.py"), titles(v)
            # The late formatting reply must not change the text afterwards.
            sleep(2.5)
            assert not dirty(v, "slow.py"), titles(v)
            # The newest diagnostics, and only those, mark the TODO after the emoji.
            wait_for(lambda: dump.exists() and dump.read_bytes() == expected,
                     lambda: f"server copy differs: {dump.read_bytes()!r}", 15)
            wait_for(lambda: last_diagnostics(app.text(), "slow.py")[1] == todo_spans(expected),
                     f"diagnostics {last_diagnostics(app.text(), 'slow.py')}", 15)
            # Keep typing during a slow save: the newer text stays unsaved.
            saves = app.saves()
            v.key(CTRL, "s")
            sleep(0.2)
            type_text(v, "x")
            wait_for(lambda: app.saves() > saves, "no save", 10)
            assert path.read_bytes() == expected, path.read_bytes()
            assert dirty(v, "slow.py"), titles(v)
            # An edit computed for older text is refused when it arrives.
            command(v, "organize imports")
            type_text(v, "y")
            app.wait("message The text changed since the server computed this", timeout=10)
            app.save()
            assert b"TODO" in path.read_bytes() and b"DONE" not in path.read_bytes(), path.read_bytes()
            print(f"slow server: typing p95 {p95(typed):.1f} ms, slowest {sorted(typed)[-3:]}, frame p95 "
                  f"{p95(frames):.1f} ms over {len(typed)} edits", flush=True)
    finally:
        for key in ("FAKE_LSP_DELAY_MS", "FAKE_LSP_DUMP"):
            v.env.pop(key, None)


def find_tool(name, variable):
    if os.environ.get(variable):
        return os.environ[variable]
    found = shutil.which(name)
    if found:
        return found
    cache = sorted(Path.home().glob(f".cache/uv/archive-v0/*/{name}-*.data/scripts/{name}"))
    return str(cache[-1]) if cache else None


def make_env(root, package, body):
    sp.run([sys.executable, "-m", "venv", "--without-pip", str(root)], check=True)
    site = next(root.glob("lib/python3*/site-packages"))
    (site / package).mkdir()
    (site / package / "__init__.py").write_text(body)


MAIN = """import beta

data = {"name": "é😀", "n": 3}


def save(obj):
    with open("inspect.txt", "w", encoding="utf-8") as f:
        f.write(repr(obj))


def spin():
    while True:
        pass


def fail():
    raise ValueError("broken")


y=[1,2]
print("done", beta.b())
"""


def python_scenario(v, home):
    """The DESIGN.md Python scenario, with ty and Ruff."""
    ty, ruff = find_tool("ty", "TY"), find_tool("ruff", "RUFF")
    if not ty or not ruff:
        print("python scenario SKIPPED: set TY and RUFF to the tools", flush=True)
        return
    print("python scenario", flush=True)
    proj = home / "proj"
    shutil.rmtree(proj, ignore_errors=True)
    proj.mkdir()
    (proj / ".git").mkdir()
    make_env(proj / "envA", "alpha", "def a() -> int:\n    return 1\n")
    make_env(proj / "envB", "beta", "def b() -> str:\n    return 'b'\n")
    (proj / "check.py").write_text("import alpha\nimport beta\n\nprint(alpha, beta)\n")
    (proj / "main.py").write_text(MAIN)
    (proj / "crash.py").write_text("def boom():\n    raise RuntimeError('boom')\nboom()\n")
    python_settings(home, ty_command=ty, ruff_command=ruff)
    check = proj / "check.py"
    alpha, beta = (7, 12), (20, 24)

    def types(name="check.py"):
        return last_diagnostics(app.text(), name, 0)[1]

    with start(v, home, [proj, check], "check.py", fresh=True) as app:
        app.wait("lsp ty ready", timeout=20)
        app.wait("lsp Ruff ready", timeout=20)
        wait_for(lambda: types() == [alpha, beta], f"system Python resolves neither: {types()}", 20)
        # Switch interpreters: each environment resolves only its own package.
        for env, unresolved in (("envA", [beta]), ("envB", [alpha])):
            ready = app.text().count("lsp ty ready")
            command(v, "select interpreter")
            type_text(v, env)
            sleep(0.2)
            v.key("Return")
            app.wait("lsp ty ready", timeout=20, count=ready + 1)
            app.wait(f"python status Python 3.12 · {env}")
            wait_for(lambda: types() == unresolved, f"{env}: {types()}", 20)
        # Format with Ruff, then save.
        v.key(CTRL, "p")
        sleep(0.2)
        type_text(v, "main.py")
        sleep(0.3)
        v.key("Return")
        app.wait("diagnostics main.py server=1", timeout=10)
        v.key(CTRL, "k")
        v.key(CTRL, "f")
        app.wait("message Formatted.")
        # A breakpoint before the last line, then run.
        v.key(CTRL, "End")
        v.key("Up")
        v.key("Home")
        v.key(CTRL, SHIFT, "b")
        v.key("Return")
        v.key("F5")
        _, python, source, _, args = started(app)
        assert (python, source) == (str(proj / "envB/bin/python"), "selected for this project"), (python, source)
        assert args == str(proj / "main.py"), args
        saved = (proj / "main.py").read_text()
        assert "y = [1, 2]" in saved and "breakpoint()\nprint(" in saved, saved
        # Inspect an object from pdb, then let the program finish.
        shows(v, lambda t: t.endswith("(Pdb) "))
        inspect = proj / "inspect.txt"
        type_text(v, "save(data)\n")
        wait_for(lambda: inspect.exists() and inspect.read_text() == "{'name': 'é😀', 'n': 3}",
                 f"pdb did not save the object: {inspect.read_text() if inspect.exists() else None}", 10)
        shows(v, lambda t: t.endswith("save(data)\n(Pdb) "))
        type_text(v, "c\n")
        shows(v, "done b\n\n***Python ended***\n")
        v.key(CTRL, "w")
        display.wait_window(v, "main.py")
        # A prompt in the file's folder imports it, and stops at the breakpoint again.
        v.key(CTRL, "F4")
        _, python, _, cwd, args = started(app, 2)
        assert (python, cwd, args) == (str(proj / "envB/bin/python"), str(proj), "-i"), (python, cwd, args)
        shows(v, lambda t: t.endswith(PROMPT))
        type_text(v, "import main\n")
        shows(v, lambda t: t.endswith("(Pdb) "))
        type_text(v, "c\n")
        shows(v, lambda t: t.endswith("done b\n" + PROMPT))
        # Interrupt a busy loop from the command palette; the prompt survives.
        type_text(v, "main.spin()\n")
        sleep(0.8)
        command(v, "interrupt repl")
        # pdb, active since the breakpoint, stops the loop at its line; leave it.
        shows(v, lambda t: t.endswith("(Pdb) "))
        type_text(v, "save(2)\n")
        wait_for(lambda: inspect.read_text() == "2", "the prompt did not survive the interrupt", 10)
        shows(v, lambda t: t.endswith("save(2)\n(Pdb) "))
        type_text(v, "q\n")
        shows(v, lambda t: t.endswith(PROMPT))
        # Follow a traceback to its innermost frame in main.py.
        type_text(v, "main.fail()\n")
        shows(v, lambda t: t.endswith("ValueError: broken\n" + PROMPT))
        line = saved.splitlines().index('    raise ValueError("broken")') + 1
        command(v, "traceback location")
        app.wait(f"repl location {proj / 'main.py'}:{line}")
        display.wait_window(v, "main.py")
        # Kill the type checker: editing, saving and the prompt still work, and it comes back.
        pid = int(re.findall(r"lsp ty started pid=(\d+)", app.text())[-1])
        ready = app.text().count("lsp ty ready")
        os.kill(pid, signal.SIGKILL)
        app.wait("lsp ty exited")
        v.key(CTRL, "End")
        type_text(v, "z = 1\n")
        app.save()
        assert (proj / "main.py").read_text().endswith("z = 1\n")
        app.wait("lsp ty ready", timeout=20, count=ready + 1)
        while "Python >>" not in " ".join(titles(v)):
            v.key(CTRL, "Page_Down")
            sleep(0.2)
        type_text(v, "main.save(5)\n")
        wait_for(lambda: inspect.read_text() == "5", "the prompt stopped after the server died", 10)
        v.key(CTRL, "w")
        # Double-click a traceback line.
        v.key(CTRL, "p")
        sleep(0.2)
        type_text(v, "crash.py")
        sleep(0.3)
        v.key("Return")
        display.wait_window(v, "crash.py")
        v.key("F5")
        started(app, 3)
        shows(v, "RuntimeError: boom\n\n***Python ended***")
        # Rows: the banner, an empty one, "Traceback (most recent call last):", then the first frame.
        y = int(re.findall(r"minimap group=0 .* at x=\d+ y=(\d+)", app.text())[-1])
        row = int(re.findall(r"repl ended killed=0 row=(\d+)", app.text())[-1])
        v.click(400, y + int(3.5 * row))
        v.click(400, y + int(3.5 * row))
        app.wait(f"repl location {proj / 'crash.py'}:3")
        display.wait_window(v, "crash.py")
        assert "CRITICAL" not in app.text(), app.text()
        v.key(CTRL, "q")
        sleep(0.5)


def tools_absent(v, home):
    """Without ty or Ruff: setup hints, and editing, saving and running still work."""
    print("tools absent", flush=True)
    python_settings(home)
    saved_path = v.env["PATH"]
    v.env["PATH"] = "/usr/bin:/bin"  # No ty or ruff here on the reference system.
    try:
        path = home / "plain.py"
        path.write_text('print("plain")\n')
        with start(v, home, [path], "plain.py", fresh=True) as app:
            app.wait("python status Python 3.12 · system  ty missing  Ruff missing", timeout=10)
            v.key(CTRL, "End")
            type_text(v, "x = 1\n")
            app.save()
            assert path.read_text() == 'print("plain")\nx = 1\n'
            v.key("F12")
            app.wait("message No name here.")
            v.key(CTRL, "Home")
            v.key("F12")  # Not in the project, and there is no ty to look further.
            app.wait("message No definition of print in the open files or the project. Install ty to find more.")
            v.key(CTRL, "End")
            v.key("F5")
            app.wait("repl started pid=", timeout=10)
            assert "lsp " not in app.text(), app.text()
    finally:
        v.env["PATH"] = saved_path


def format_on_save(v, home):
    """Without Ruff a save says why it did not format, and STC installs it on request; a save right after the start waits for it."""
    print("format on save", flush=True)
    python_settings(home, type_checker="none", format_on_save="true")
    saved_path = v.env["PATH"]
    v.env["PATH"] = "/usr/bin:/bin"
    local = home / ".local/bin"
    local.mkdir(parents=True, exist_ok=True)
    # Stands in for uv: "installs" the fake server under the name asked for.
    uv = local / "uv"
    uv.write_text(f"""#!/bin/sh
echo "$@" >> {home}/uv-ran
[ -e {home}/offline ] && echo "error: no network" && exit 2
printf '#!/bin/sh\\nexec {sys.executable} {FAKE}\\n' > {local}/$3
chmod +x {local}/$3
""")
    uv.chmod(0o755)
    path = home / "fmt.py"
    try:
        path.write_text("x = 1  \n")
        (home / "offline").write_text("")
        with start(v, home, [path], "fmt.py", fresh=True) as app:
            app.wait("Ruff missing")
            app.save()
            app.wait("message Saved fmt.py · not formatted: no Ruff found for this project (Tools > Python > Install ty and Ruff)")
            assert path.read_bytes() == b"x = 1  \n"

            def install(answer):
                asked = app.text().count("dialog Install Ruff?")
                command(v, "install ty and ruff")
                app.wait("dialog Install Ruff?", count=asked + 1)
                sleep(0.4)
                v.key(ALT, answer)

            install("c")  # Cancel.
            app.wait("answer 0")
            assert not (home / "uv-ran").exists()
            install("i")
            app.wait("message ruff could not be installed: error: no network")
            (home / "offline").unlink()
            install("i")
            app.wait("message Ruff installed.")
            app.wait("lsp Ruff ready", timeout=10)
            assert (home / "uv-ran").read_text() == "tool install ruff\n" * 2
            app.save()
            wait_for(lambda: path.read_bytes() == b"x = 1\n", lambda: f"not formatted: {path.read_bytes()}")
            command(v, "install ty and ruff")
            app.wait("message Ruff and ty are installed already.")
        # Saved before Ruff is up: the save waits for it.
        path.write_text("y = 1  \n")
        v.env["FAKE_LSP_DELAY_MS"] = "250"
        with start(v, home, [path], "fmt.py", fresh=True) as app:
            v.key(CTRL, "s")
            app.wait("save waits for Ruff")
            wait_for(lambda: path.read_bytes() == b"y = 1\n", lambda: f"not formatted: {path.read_bytes()}\n{app.text()}")
            app.wait("message Saved")
            assert not dirty(v, "fmt.py"), titles(v)
        # Typed on while the save waits: what is saved is what was there at Ctrl+S.
        for before, saved in ((b"v=1  \n", b"xv=1  \n"), (b"v = 1\n", b"xv = 1\n")):  # Those blanks stay, as the settings say.
            path.write_bytes(before)
            v.env["FAKE_LSP_DELAY_MS"] = "700"
            waits = "save waits for Ruff"
            with start(v, home, [path], "fmt.py", fresh=True) as app:
                v.key("x")
                app.wait("edit us=")
                v.key(CTRL, "s")
                app.wait(waits)
                v.key("y")
                app.wait("message Saved", 8)
                sleep(0.3)
                assert path.read_bytes() == saved, path.read_bytes()
                assert "not formatted: you typed on, and the newer text is not saved" in app.text(), app.text()[-1500:]
                assert dirty(v, "fmt.py"), titles(v)
                assert app.clipboard() == b"xy" + before, app.clipboard()
        # It takes longer than the limit: saved as typed.
        path.write_text("z = 1  \n")
        v.env["FAKE_LSP_DELAY_MS"] = "3000"
        with start(v, home, [path], "fmt.py", fresh=True) as app:
            v.key(CTRL, "s")
            app.wait("message Saved fmt.py · not formatted: Ruff did not answer in time")
            assert path.read_bytes() == b"z = 1  \n"
        v.env.pop("FAKE_LSP_DELAY_MS")
        if ruff := find_tool("ruff", "RUFF"):
            python_settings(home, type_checker="none", format_on_save="true", ruff_command=ruff)
            path.write_text("def f( a,b ):\n  return {'a':a}\n")
            with start(v, home, [path], "fmt.py", fresh=True) as app:
                v.key(CTRL, "s")
                wait_for(lambda: path.read_text() == 'def f(a, b):\n    return {"a": a}\n',
                         lambda: f"not formatted: {path.read_text()}\n{app.text()}")
                sleep(0.3)
                v.key(CTRL, "End")
                type_text(v, "def (\n")
                wait_for(lambda: re.findall(r"diagnostics fmt.py server=1 count=(\d+)", app.text())[-1] != "0", "no syntax error")
                app.save()
                app.wait("message Saved fmt.py · not formatted: it has a syntax error")
            # The imports are sorted too, in the same save and undone with it.
            unsorted = ("from asteca.modules.synthetic import likelihood as lpriv\n"
                        "from asteca.modules.synthetic import stellar_stats as ssf\n"
                        "from asteca.modules.synthetic import generate as sm\n\nimport asteca\n\n"
                        "print( lpriv, ssf, sm, asteca )\n")
            ordered = ("import asteca\nfrom asteca.modules.synthetic import generate as sm\n"
                       "from asteca.modules.synthetic import likelihood as lpriv\n"
                       "from asteca.modules.synthetic import stellar_stats as ssf\n\n"
                       "print(lpriv, ssf, sm, asteca)\n")
            (home / "ruff.toml").write_text('[lint]\nselect = ["E", "F", "I"]\n')
            path.write_text(unsorted)
            with start(v, home, [path], "fmt.py", fresh=True) as app:
                app.wait("lsp Ruff ready", timeout=10)
                v.key(CTRL, "s")
                wait_for(lambda: path.read_text() == ordered, lambda: f"not sorted: {path.read_text()}\n{app.text()}")
                app.wait("message Saved")
                assert not dirty(v, "fmt.py"), titles(v)
                sleep(0.3)
                v.key(CTRL, "a")
                assert app.clipboard().decode() == ordered
            python_settings(home, type_checker="none", ruff_command=ruff, sort_imports_on_save="false")
            path.write_text(unsorted)
            with start(v, home, [path], "fmt.py", fresh=True) as app:
                app.wait("lsp Ruff ready", timeout=10)
                v.key(CTRL, "s")
                wait_for(lambda: path.read_text() == unsorted.replace("( ", "(").replace(" )", ")"),
                         lambda: f"imports moved: {path.read_text()}\n{app.text()}")
            (home / "ruff.toml").unlink()
    finally:
        v.env["PATH"] = saved_path
        v.env.pop("FAKE_LSP_DELAY_MS", None)
        for name in ("uv", "ruff"):
            (local / name).unlink(missing_ok=True)


def restarted_while_formatting(v, home):
    """A save that waits for Ruff ends when the servers restart, and later saves work."""
    print("restarted while formatting", flush=True)
    path = home / "again.py"
    path.write_text("x = 1  \n")
    python_settings(home, type_checker="none", ruff_command=FAKE, format_on_save="true", format_timeout_ms="30000")
    v.env["FAKE_LSP_DELAY_MS"] = "1500"
    try:
        with start(v, home, [path], "again.py", fresh=True) as app:
            app.wait("lsp Ruff ready", timeout=15)
            v.key(CTRL, "End")
            type_text(v, "y = 2")
            v.key(CTRL, "s")
            app.wait("message Formatting again.py")
            command(v, "restart language servers")
            wait_for(lambda: path.read_text() == "x = 1  \ny = 2", lambda: f"not saved: {path.read_text()}\n{app.text()[-1500:]}")
            app.wait("lsp Ruff ready", count=2, timeout=15)
            type_text(v, "3  ")
            v.key(CTRL, "s")
            wait_for(lambda: path.read_text() == "x = 1\ny = 23", lambda: f"not saved again: {path.read_text()}\n{app.text()[-1500:]}")
    finally:
        del v.env["FAKE_LSP_DELAY_MS"]


def encoded_while_formatting(v, home):
    """Save with Encoding while a save waits for Ruff: the file has the encoding and what Ruff made of the text."""
    print("encoded while formatting", flush=True)
    path = home / "enc.py"
    bom, wide = b"\xef\xbb\xbf", b"\xff\xfe" + "xv=1\n".encode("utf-16-le")
    not_all = "the newer text is not saved"
    # Keys after Ctrl+S, what is in the file then, whether something is unsaved, and the editor's text.
    ways = ((["b"], bom + b"xv=1\n", False, b"xv=1\n"),
            (["b", "l"], wide, False, b"xv=1\n"),
            (["b", "s"], bom + b"xv=1\n", False, b"xv=1\n"),
            # What is typed after the request stays out, and so does the format.
            (["b", "y"], bom + b"xv=1  \n", True, b"xyv=1  \n"),
            # Before it: a save of its own, with both.
            (["y", "b"], bom + b"xyv=1\n", False, b"xyv=1\n"))
    v.env["FAKE_LSP_DELAY_MS"] = "900"
    try:
        for keys, saved, unsaved, text in ways:
            python_settings(home, type_checker="none", ruff_command=FAKE, format_on_save="true", format_timeout_ms="8000")
            with (home / ".config/stc/settings-user.ini").open("a") as f:
                f.write("\n[keys]\nencoding_utf_8_bom=ctrl+alt+b\nencoding_utf_16_le=ctrl+alt+l\n")
            path.write_bytes(b"v=1  \n")
            with start(v, home, [path], "enc.py", fresh=True) as app:
                app.wait("lsp Ruff ready", timeout=15)
                v.key("x")
                app.wait("edit us=")
                v.key(CTRL, "s")
                app.wait("message Formatting enc.py")
                for key in keys:
                    v.key("y") if key == "y" else v.key(CTRL, "s") if key == "s" else v.key(CTRL, ALT, key)
                wait_for(lambda: path.read_bytes() == saved, lambda: f"{keys}: {path.read_bytes()}\n{app.text()[-1500:]}", 15)
                sleep(1.5)  # Nothing is written over it.
                assert path.read_bytes() == saved, (keys, path.read_bytes())
                assert dirty(v, "enc.py") == unsaved, (keys, titles(v))
                assert (not_all in app.text()) == ("y" in keys), (keys, app.text()[-1500:])
                v.key(CTRL, "a")
                assert app.clipboard() == text, (keys, app.clipboard())
                assert path.read_bytes() == saved, (keys, path.read_bytes())
    finally:
        del v.env["FAKE_LSP_DELAY_MS"]
    print("encoded_while_formatting: formatted, in the new encoding, and saved")


def config_pickup(v, home):
    """The servers hear of settings files that change, appear or go, in the folders above the open files."""
    print("config pickup", flush=True)
    proj = home / "configured"
    (proj / "deep/er").mkdir(parents=True)
    path = proj / "deep/er/a.py"
    path.write_text("import os\nimport abc\n\nprint(os, abc)\n")
    config = proj / "pyproject.toml"
    config.write_text("[tool.ruff]\n")
    log = home / "heard"
    v.env["FAKE_LSP_LOG"] = str(log)
    python_settings(home, type_checker="pyright", pyright_command=FAKE, ruff_command=FAKE, format_on_save="false")

    def heard():
        text = log.read_text() if log.exists() else ""
        return [(m[1], int(m[2])) for m in re.finditer(r'didChangeWatchedFiles \{"changes": \[\{"uri": "file://([^"]+)", "type": (\d)\}\]', text)]

    def tells(file, kind, count=2):
        wait_for(lambda: heard().count((str(file), kind)) == count, lambda: f"not told of {file} {kind}: {heard()}\n{app.text()[-900:]}")
        assert len(heard()) == count, heard()
        log.unlink()

    try:
        with start(v, home, [path], "a.py", fresh=True) as app:
            app.wait("lsp Pyright ready", timeout=10)
            app.wait("lsp Ruff ready", timeout=10)
            app.wait("config folders watched=")
            log.unlink()
            config.write_text("[tool.ruff]\nline-length = 100\n")
            tells(config, 2)
            # As editors save it: a new file in the place of the old one.
            fresh = proj / "new"
            fresh.write_text("[tool.ruff]\nline-length = 90\n")
            fresh.replace(config)
            tells(config, 2)
            ty = proj / "deep/ty.toml"
            ty.write_text("")
            tells(ty, 1)
            ty.unlink()
            tells(ty, 3)
            (proj / "notes.toml").write_text("")  # No settings.
            sleep(0.6)
            assert not heard(), heard()
    finally:
        del v.env["FAKE_LSP_LOG"]
    if ruff := find_tool("ruff", "RUFF"):
        # Its problems change with the file, without a restart.
        config.write_text('[tool.ruff.lint]\nselect = ["F"]\n')
        python_settings(home, type_checker="none", ruff_command=ruff, format_on_save="false")
        with start(v, home, [path], "a.py", fresh=True) as app:
            app.wait("lsp Ruff ready", timeout=10)
            app.wait("diagnostics a.py server=1 count=0", timeout=10)
            app.wait("config folders watched=")
            config.write_text('[tool.ruff.lint]\nselect = ["F", "I"]\n')
            app.wait("diagnostics a.py server=1 count=1", timeout=10)
            assert app.text().count("lsp Ruff started") == 1, app.text()


def server_crash(v, home):
    """A crashing server restarts with backoff, then gives up with a message."""
    print("server crash", flush=True)
    python_settings(home, type_checker="pyright", pyright_command="/bin/false", ruff="false")
    path = home / "crash_server.py"
    path.write_text("x = 1\n")
    with start(v, home, [path], "crash_server.py", fresh=True) as app:
        app.wait("lsp Pyright exited", count=5, timeout=20)
        app.wait("message Pyright exited with status 1 5 times in three minutes")
        v.key(CTRL, "End")
        type_text(v, "y = 2\n")
        app.save()
        assert path.read_text() == "x = 1\ny = 2\n"


def project_trust(v, home):
    """Tools inside a project run only after its interpreter is chosen."""
    print("project trust", flush=True)
    python_settings(home, type_checker="none")
    saved_path = v.env["PATH"]
    v.env["PATH"] = "/usr/bin:/bin"
    proj = home / "trust"
    shutil.rmtree(proj, ignore_errors=True)
    make_env(proj / ".venv", "pkg", "")
    marker = home / "project-ruff-ran"
    marker.unlink(missing_ok=True)
    ruff = proj / ".venv/bin/ruff"
    ruff.write_text(f"#!/bin/sh\ntouch {marker}\nexec {sys.executable} {FAKE}\n")
    ruff.chmod(0o755)
    path = proj / "t.py"
    path.write_text("x = 1  # TODO\n")
    try:
        with start(v, home, [proj, path], "t.py", fresh=True) as app:
            app.wait("python status Python 3.12 · .venv  Ruff: allow…", timeout=10)
            app.wait("message Ruff in .venv: click the Python status to allow it.")
            sleep(1)
            assert not marker.exists(), "the project's ruff ran before the project was trusted"
            command(v, "select interpreter")
            type_text(v, "Use this project")
            sleep(0.2)
            v.key("Return")
            app.wait("lsp Ruff ready", timeout=10)
            assert marker.exists()
            app.wait("diagnostics t.py server=1 count=1")
            # Trust is remembered for the next launch, and it can be withdrawn.
            v.key(CTRL, "q")
        marker.unlink()
        with start(v, home, [proj, path], "t.py") as app:
            app.wait("lsp Ruff ready", timeout=10)
            assert marker.exists()
            marker.unlink()
            command(v, "select interpreter")
            type_text(v, "Stop using")
            sleep(0.2)
            v.key("Return")
            app.wait("message STC no longer runs the tools in this project")
            wait_for(lambda: app.text().rfind("Ruff: allow…") > app.text().rfind("no longer runs"), "Ruff still allowed", 10)
            sleep(1)
            assert not marker.exists()
            v.key(CTRL, "q")
        # venv_tools=always allows every project.
        python_settings(home, type_checker="none", venv_tools="always")
        with start(v, home, [proj, path], "t.py") as app:
            app.wait("lsp Ruff ready", timeout=10)
            assert marker.exists()
            marker.unlink()
            v.key(CTRL, "q")
        # An environment named in the settings, by its folder or its python, is the user's own choice.
        for named in (proj / ".venv", proj / ".venv/bin/python"):
            python_settings(home, type_checker="none", python_venv_path=named)
            other = home / "elsewhere.py"
            other.write_text("x = 1  # TODO\n")
            with start(v, home, [other], "elsewhere.py", fresh=True) as app:
                app.wait("python status Python 3.12 · trust/.venv", timeout=10)
                app.wait("lsp Ruff ready", timeout=10)
                assert marker.exists() and "allow" not in app.text(), app.text()
                marker.unlink()
                v.key(CTRL, "q")
    finally:
        v.env["PATH"] = saved_path


def hover_paint(v, home):
    """Diagnostics that arrive while the card is open neither close it nor crash the window."""
    print("hover paint", flush=True)
    delay = v.env.get("FAKE_LSP_DELAY_MS")
    v.env["FAKE_LSP_DELAY_MS"] = "1800"
    python_settings(home, type_checker="none", ruff_command=FAKE, format_on_save="false")
    path = home / "h.py"
    path.write_text("def area(r):\n    return r  # TODO\n\n\n" + "x = area(2)  # TODO\n" * 40)
    with start(v, home, [path], "h.py", fresh=True) as app:
        app.wait("lsp Ruff ready", timeout=15)
        app.wait("minimap group=0 h.py at")
        sleep(2)
        top = int(re.findall(r"minimap group=0 h\.py at x=\d+ y=(\d+)", app.text())[-1])
        for i in range(3):
            v.key(CTRL, "End")
            type_text(v, "a = 1  # x")
            v.key(CTRL, "Home")
            sleep(0.2)
            v.move(500, top + 13 * 22)
            v.move(326 + 5 * 9 + i, top + (6 + i) * 22 + 11)
            wait_for(lambda: app.text().count("hover shown") > i, "no card", 5)
            seen = app.text().count("hover closed")
            sleep(2.2)  # The answer to the edit comes in this time.
            assert app.process.poll() is None, f"crashed: {app.process.returncode}"
            assert app.text().count("hover closed") == seen, "the diagnostics closed the card"
            v.move(600, top + 300)
            app.wait("hover closed", count=seen + 1)
    if delay is None:
        del v.env["FAKE_LSP_DELAY_MS"]
    else:
        v.env["FAKE_LSP_DELAY_MS"] = delay
    print("hover_paint: the card survives diagnostics")


def hover_card(v, home):
    """The card over a name shows its definition, stays under the pointer and goes there with a click."""
    print("hover card", flush=True)
    python_settings(home, type_checker="none", ruff="false")
    proj = home / "hover"
    (proj / "lib").mkdir(parents=True, exist_ok=True)
    (proj / "lib/shapes.py").write_text('def area(radius: float, *, unit="pc") -> float:\n    """The area of a disc."""\n    return radius\n')
    path = proj / "main.py"
    path.write_text("from lib.shapes import area\n\nprint(area(2), here(3))\n\n\ndef here(x, y=1):\n    return x\n")

    def shown(count):
        wait_for(lambda: app.text().count("hover shown") >= count, lambda: f"no card:\n{app.text()[-1500:]}", 5)
        return map(int, re.findall(r"hover shown group=0 x=(\d+) y=(\d+) w=(\d+) h=(\d+)", app.text())[-1])

    def point(x, y):
        v.move(x + 3, y)
        sleep(0.05)
        v.move(x, y)

    with start(v, home, [proj, path], "main.py", fresh=True) as app:
        app.wait("index files=")
        app.wait("italics on")
        app.wait("minimap group=0 main.py at")
        sleep(0.5)
        found = re.findall(r"minimap group=0 main\.py at x=(\d+) y=(\d+)", app.text())[-1]
        top = int(found[1])
        # Line 3, `print(area(2), here(3))`: about 9 px a character from x=326 with these settings.
        left, line3 = 326, top + 2 * 22 + 11
        # No card on the name in its own definition (line 6), only where it is used.
        point(left + 5 * 9, top + 5 * 22 + 11)
        app.wait("hover on a definition")
        sleep(0.4)
        assert "hover shown" not in app.text(), app.text()[-1500:]
        point(left + 17 * 9, line3)  # here
        x, y, w, h = shown(1)
        app.wait("hover by name def here(x, y=1)")
        # The pointer crosses onto the card, which stays; then leaves it, and it goes.
        v.move(left + 17 * 9, line3 + 16)
        sleep(0.1)
        v.move(x + w // 2, y + h // 2)
        sleep(1)
        assert "hover closed" not in app.text(), f"the card closed under the pointer:\n{app.text()[-1500:]}"
        v.move(x + w // 2, y + h + 120)
        app.wait("hover closed")
        # area is defined in another file of the project: its link opens that file.
        point(left + 8 * 9, line3)
        x, y, w, h = shown(2)
        app.wait("hover by name def area(radius: float")
        v.click(x + 60, y + h - 14)  # Go to Definition.
        display.wait_window(v, "shapes.py")
        # Escape closes the card and nothing else; F12 finds definitions by name too.
        v.key(CTRL, "w")
        display.wait_window(v, "main.py")
        v.key(CTRL, "Home")
        v.key("Down")
        v.key("Down")
        for _ in range(8):
            v.key("Right")
        v.key(CTRL, "k")
        v.key(CTRL, "i")
        shown(3)
        v.key("Escape")
        app.wait("hover closed", count=3)
        v.key("F12")
        display.wait_window(v, "shapes.py")
        v.key(CTRL, "q")
        assert app.process.wait(timeout=10) == 0


def hover_fixes(v, home):
    """The card over a problem offers its fixes, and a click makes them."""
    print("hover fixes", flush=True)
    path = home / "fixes.py"

    def card(count, line, fixes):
        top = int(re.findall(r"minimap group=0 fixes\.py at x=\d+ y=(\d+)", app.text())[-1])
        v.move(326 + 3 * 9 + 3, top + line * 22 + 11)
        sleep(0.05)
        v.move(326 + 3 * 9, top + line * 22 + 11)
        wait_for(lambda: app.text().count("hover shown") >= count, lambda: f"no card:\n{app.text()[-1500:]}", 5)
        x, y, w, h, n = map(int, re.findall(r"hover shown group=0 x=(\d+) y=(\d+) w=(\d+) h=(\d+) places=\d+ fixes=(\d+)", app.text())[-1])
        assert n == fixes, (n, app.text()[-1500:])
        sleep(0.25)  # It is on the screen from the next frame; a click before that goes to the text.
        # The last link; one line of about 22 px each.
        return lambda k: v.click(x + 60, y + h - 19 - 22 * (fixes - 1 - k))

    def saved(text):
        app.save()
        wait_for(lambda: path.read_text() == text, lambda: f"{path.read_text()!r}\n{app.text()[-1500:]}", 5)

    python_settings(home, type_checker="none", ruff_command=FAKE, format_on_save="false")
    path.write_text("a = 1\nTODO = 2\nTODO = 3\n")
    with start(v, home, [path], "fixes.py", fresh=True) as app:
        app.wait("diagnostics fixes.py server=1 count=2", timeout=15)
        app.wait("minimap group=0 fixes.py at")
        sleep(0.5)
        card(1, 1, 2)(0)
        app.wait("message Done: Fake (todo): Finish it")
        app.wait("hover closed")
        saved("a = 1\nDONE = 2\nTODO = 3\n")
        app.wait("diagnostics fixes.py server=1 count=1")
        sleep(0.3)
        card(2, 2, 2)(1)
        saved("a = 1\nDONE = 2\nTODO = 3  # noqa\n")
        v.key(CTRL, "z")  # In one step.
        saved("a = 1\nDONE = 2\nTODO = 3\n")
    # A server that does not answer in time does not hold the card.
    v.env["FAKE_LSP_DELAY_MS"] = "1500"
    try:
        with start(v, home, [path], "fixes.py", fresh=True) as app:
            app.wait("diagnostics fixes.py server=1 count=1", timeout=15)
            sleep(0.5)
            card(1, 2, 0)
    finally:
        del v.env["FAKE_LSP_DELAY_MS"]
    if ruff := find_tool("ruff", "RUFF"):
        python_settings(home, type_checker="none", ruff_command=ruff, format_on_save="false")
        (home / "ruff.toml").write_text('[lint]\nselect = ["E", "F", "I"]\n')
        path.write_text("import sys\nimport os\n\nprint(os, sys)\n")
        with start(v, home, [path], "fixes.py", fresh=True) as app:
            app.wait("diagnostics fixes.py server=1 count=1", timeout=15)
            sleep(0.5)
            card(1, 0, 2)(0)
            app.wait("Organize imports")
            saved("import os\nimport sys\n\nprint(os, sys)\n")
        (home / "ruff.toml").unlink()
    print("hover_fixes: offered under the problem, made with a click, undone in one step")


def run():
    with desktop() as (v, home):
        v.env.update(STC_TRACE="1")
        tests = [sync_and_offsets, slow_server, restarted_while_formatting, encoded_while_formatting, config_pickup, server_crash, tools_absent, format_on_save, project_trust, hover_paint, hover_card, hover_fixes, python_scenario]
        only = sys.argv[1:]
        for test in tests:
            if not only or test.__name__ in only:
                test(v, home)
    print("Python tests passed")


if __name__ == "__main__":
    run()
