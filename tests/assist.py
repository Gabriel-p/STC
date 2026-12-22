"""Help while typing Python: arguments of the call, details of a completion and completions without a server.

Run with `python3 tests/assist.py [test ...]`. The server is tests/fake_lsp.py, and
ty as well when TY names it or it is on PATH.
"""

import re
import sys

from editor import CTRL, desktop, sleep, wait_for
from python import FAKE, find_tool, latencies, p95, python_settings
from workflow import SHIFT, start, type_text


def signatures(app, since=0):
    return re.findall(r"^signature (.*)$", app.text()[since:], re.M)


def last(app, pattern):
    found = re.findall(pattern, app.text(), re.M)
    return found[-1] if found else ""


def arguments(v, home):
    """The card follows the caret through the arguments, closes with the call and stays away after Escape."""
    python_settings(home, type_checker="pyright", pyright_command=FAKE, ruff="false")
    code = home / "a.py"
    code.write_text("def f(first, second, *rest):\n    pass\n\n\n")
    with start(v, home, [code], "a.py", fresh=True) as app:
        app.wait("lsp Pyright ready", timeout=10)
        v.key(CTRL, "End")
        type_text(v, "f(")
        app.wait("active=first: int")
        assert "signature f(first: int, second: str = 'x', *rest) -> None active=first: int" in app.text()
        type_text(v, "1, ")
        app.wait("active=second: str = 'x'")
        type_text(v, "[2, 3], ")  # The commas of the list are its own.
        app.wait("active=*rest")
        v.key("Home")
        app.wait("signature closed")
        v.key("End")
        v.key("Left")
        wait_for(lambda: last(app, r"^signature (.*)$").endswith("active=*rest") or "closed" in last(app, r"^signature (.*)$"), "")
        # Asked for by its key, and refused with Escape until the next call.
        v.key(CTRL, SHIFT, "space")
        wait_for(lambda: "active=" in last(app, r"^signature (.*)$"), lambda: app.text()[-800:])
        v.key("Escape")
        wait_for(lambda: last(app, r"^signature (.*)$") == "closed", lambda: app.text()[-800:])
        since = len(app.text())
        type_text(v, "4")
        sleep(0.4)
        assert not signatures(app, since), signatures(app, since)
        v.key(CTRL, "End")
        # A definition is not a call.
        type_text(v, "\ndef g(")
        sleep(0.4)
        assert not signatures(app, since), signatures(app, since)
        v.key(CTRL, "End")
        type_text(v, "):\n")
        # Typing under the card stays as fast.
        type_text(v, "f(")
        since = len(app.text())
        for ch in "12345678901234567890":
            type_text(v, ch)
        times = latencies(app.text(), since)
        app.save()
        print(f"arguments: shown, followed, closed and refused; typing p95 {p95(times):.1f} ms under the card")
    python_settings(home, type_checker="pyright", pyright_command=FAKE, ruff="false", show_signatures="false")
    with start(v, home, [code], "a.py", fresh=True) as app:
        app.wait("lsp Pyright ready", timeout=10)
        v.key(CTRL, "End")
        type_text(v, "\nf(1,")
        sleep(0.4)
        assert not signatures(app), signatures(app)


def details(v, home):
    """The selected completion shows its kind, type and documentation, and goes with the list."""
    python_settings(home, type_checker="pyright", pyright_command=FAKE, ruff="false")
    code = home / "a.py"
    code.write_text("x = 1\n")
    with start(v, home, [code], "a.py", fresh=True) as app:
        app.wait("lsp Pyright ready", timeout=10)
        v.key(CTRL, "End")
        type_text(v, "fa")
        app.wait("detail fake_alpha: def fake_alpha(a: int) -> str | function")
        v.key("Return")
        sleep(0.2)
        assert app.clipboard() == b"x = 1\nfake_alpha", app.clipboard()
        # A number or a comma opens no list.
        count = app.text().count("completion items=")
        type_text(v, "\n1.5, ")
        sleep(0.4)
        assert app.text().count("completion items=") == count, app.text()[-800:]
    print("details: beside the list, without one for numbers")


def words(v, home):
    """Without a server, in a file never saved too, names come from the open files, nearest first, and from Python."""
    python_settings(home, type_checker="ty", ty_command="/none", ruff="false", python_venv_path="/none")
    (home / "other.py").write_text('def orbit_period(axis):\n    """Years per turn."""\n    return axis ** 1.5\n')
    with start(v, home, [home / "other.py"], "other.py", fresh=True) as app:
        app.wait("start guard cleared")
        v.key(CTRL, "n")
        app.wait("new file")
        sleep(0.3)
        v.key(CTRL, SHIFT, "p")
        sleep(0.3)
        type_text(v, "syntax: python")
        sleep(0.2)
        v.key("Return")
        wait_for(lambda: last(app, r"^mode (.*)$") == "Python" and app.text().rindex("mode Python") > app.text().rindex("new file"), lambda: app.text()[-900:])
        type_text(v, "orbital = 3\norb")
        app.wait("detail orbital")
        v.key("Down")
        app.wait("detail orbit_period: def orbit_period(axis) | defined in other.py")
        v.key("Tab")
        type_text(v, "\nretu")
        app.wait("detail return:  | keyword")
        v.key("Tab")
        type_text(v, " x.ax")
        sleep(0.3)
        v.key("Escape")
        # Text and comments have words of their own.
        count = app.text().count("completion words=")
        type_text(v, "\n# orbi")
        sleep(0.4)
        assert app.text().count("completion words=") == count, app.text()[-600:]
        text = app.clipboard()
        assert text == b"orbital = 3\norbit_period\nreturn x.ax\n# orbi", text
        times = [int(n) for n in re.findall(r"completion words=\d+ us=(\d+)", app.text())]
        print(f"words: from this file, the other one and Python, in at most {max(times) / 1000:.1f} ms")


def with_ty(v, home):
    """The same with ty: keyword arguments, methods and a missing name."""
    ty = find_tool("ty", "TY")
    if not ty:
        print("with_ty SKIPPED: set TY to the tool")
        return
    proj = home / "proj"
    proj.mkdir()
    code = proj / "k.py"
    code.write_text("from pathlib import Path\n\n\ndef orbit(axis: float, e: float = 0.0, *, steps: int = 100) -> float:\n"
                    '    """The distance."""\n    return axis * steps + e\n\n\n')
    python_settings(home, ty_command=ty, ruff="false")
    with start(v, home, [code], "k.py", fresh=True) as app:
        app.wait("lsp ty ready", timeout=15)
        v.key(CTRL, "End")
        type_text(v, "orbit(1.0,")
        wait_for(lambda: last(app, r"^signature orbit.*active=(.*)$").startswith("e: float"), lambda: app.text()[-800:])
        type_text(v, " steps=")
        wait_for(lambda: last(app, r"^signature orbit.*active=(.*)$").startswith("steps"), lambda: app.text()[-800:])
        type_text(v, "3)")
        app.wait("signature closed")
        type_text(v, "\nPath().read_t")
        wait_for(lambda: "read_text(" in last(app, r"^detail (read_text: .*)$"), lambda: app.text()[-1200:])
        v.key("Return")
        sleep(0.2)
        assert app.clipboard().endswith(b"\norbit(1.0, steps=3)\nPath().read_text"), app.clipboard()
    print("with_ty: arguments by place and by name, and a method's type")


TESTS = [arguments, details, words, with_ty]


def run():
    wanted = set(sys.argv[1:])
    for test in TESTS:
        if wanted and test.__name__ not in wanted:
            continue
        with desktop() as (v, home):
            v.env.update(STC_TRACE="1")
            print(test.__name__, flush=True)
            test(v, home)
    print("Assist tests passed")


if __name__ == "__main__":
    run()
