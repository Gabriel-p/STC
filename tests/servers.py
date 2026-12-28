"""Language servers for files that are not Python, with the fake server.

other_files drives everything a server offers in a kind of file STC knows
nothing about. two_servers has one that completes and one that only checks at a
save, and one that is not there. beside_latex checks that STC's own lists,
definitions and build problems keep their place next to a server's. short_list
makes the window of a list too small for its scroll bar. set_up
goes through "Set Up Language Servers", and changed_settings through edits of
the sections while files are open.
"""

import json
import os
import re
import signal
import subprocess as sp
import sys
from pathlib import Path

from editor import CTRL, desktop, selected, sleep, wait_for
from latex import KEYS
from workflow import SHIFT, configure, start

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "bench"))
import display  # noqa: E402

display.WORK = Path("/tmp")  # Outside the repository, whose .git would be the root.

FAKE = f"{sys.executable} {Path(__file__).resolve().parent / 'fake_lsp.py'}"
MORE = KEYS | {"_": (SHIFT, "underscore"), "(": (SHIFT, "parenleft"), ")": (SHIFT, "parenright"), "-": ("minus",), "/": ("slash",)}


def typed(v, text):
    for ch in text:
        v.key(*(MORE.get(ch) or ((SHIFT, ch.lower()) if ch.isupper() else (ch,))))
        sleep(0.02)
    sleep(0.05)


def command(v, name):
    v.key(CTRL, SHIFT, "p")
    sleep(0.3)
    typed(v, name)
    sleep(0.2)
    v.key("Return")


def section(name, files, role="general", **more):
    return f"\n[server {name}]\ncommand={FAKE} {role}\nfiles={files}\n" + "".join(f"{k}={x}\n" for k, x in more.items())


def go(v, line, column=0):
    v.key(CTRL, "Home")
    for _ in range(line - 1):
        v.key("Down")
    for _ in range(column):
        v.key("Right")
    sleep(0.05)


def last(app, pattern):
    found = re.findall(pattern, app.text(), re.M)
    return found[-1] if found else None


def other_files(v, home):
    """Problems, completion, hover, definitions, references, corrections, formatting and saves of a .demo file."""
    log = home / "lsp.log"
    v.env.update(FAKE_LSP_LOG=str(log), FAKE_LSP_DUMP=str(home / "copy"))
    settings = json.dumps({"fake": {"deep": {"key": [1, "\\s"]}}})
    configure(home, section("fake", ".demo", settings=settings, init_options='{"first": true}', root_files="demo.root"))
    folder = home / "work/inner"
    folder.mkdir(parents=True)
    (home / "work/demo.root").write_text("")
    path = folder / "one.DEMO"
    path.write_text("alpha beta\nTODO now\nuse alpha  \n\n")
    with start(v, home, [path], "one.DEMO", fresh=True) as app:
        app.wait("diagnostics one.DEMO server=0 count=1", 10)
        app.wait("python status fake   ✕ 0  ⚠ 1")
        assert f"servers root={home / 'work'} " in app.text(), app.text()[-2000:]
        wait_for(lambda: "reply" in log.read_text(), "no answer about the settings")
        said = log.read_text()
        assert '"languageId": "demo"' in said and "didChangeConfiguration" in said, said
        assert 'reply [{"deep": {"key": [1, "\\\\s"]}}, [1, "\\\\s"], null]' in said, said
        # Typing narrows the list, asks again for a longer word, and replaces the whole key.
        go(v, 4)
        typed(v, "fi")
        app.wait("completion items=4")
        typed(v, "g:")
        typed(v, "tw")
        app.wait("completion items=5")
        sleep(0.4)
        v.key("Return")
        app.save()
        assert path.read_text() == "alpha beta\nTODO now\nuse alpha  \nfig:two\n", path.read_text()
        assert "textDocument/didSave" in log.read_text()
        # A server that sends a snippet all the same.
        go(v, 5)
        typed(v, "for")
        sleep(0.5)
        v.key("Down")
        v.key("Return")
        typed(v, "x")  # Over its first field.
        v.key("Tab")
        typed(v, "y")
        app.save()
        assert path.read_text().endswith("fig:two\nform(x, y)"), path.read_text()
        v.key(SHIFT, "Home")
        v.key("BackSpace")
        # Hover, a definition and the references.
        go(v, 3, 5)
        v.key(CTRL, "k")
        v.key(CTRL, "i")
        app.wait("hover fake hover at 2:5")
        v.key("Escape")
        v.key("F12")
        sleep(0.4)
        assert "Ln 1, Col 1" in last(app, r"^bottom (.*)"), app.text()[-800:]
        v.key(SHIFT, "F12")
        app.wait("message 2 references.")
        sleep(0.3)
        v.key("Escape")
        # The correction of the problem at the caret, and the format command.
        go(v, 2, 1)
        command(v, "quick fix")
        sleep(0.5)
        v.key("Return")
        app.wait("message Done: Fake (todo): Finish it")
        command(v, "format file")
        app.wait("message Formatted.")
        app.save()
        assert path.read_text().startswith("alpha beta\nDONE now\nuse alpha\nfig:two\n"), path.read_text()
        assert (home / "copy").read_text() == path.read_text()
        # The same status before the first problems need not be drawn.
        wait_for(lambda: last(app, r"^python status (.*)$") == "fake", lambda: app.text()[-2000:])
        # The server dies and comes back with the text it needs.
        pid = int(re.findall(r"lsp fake started pid=(\d+)", app.text())[-1])
        os.kill(pid, signal.SIGKILL)
        app.wait("lsp fake ready", 10, count=2)
        typed(v, "TODO")
        app.wait("python status fake   ✕ 0  ⚠ 1", count=2)
        v.key(CTRL, "s")
        v.key(CTRL, "q")
        assert app.process.wait(timeout=10) == 0
    print("other_files: a server gives a .demo file problems, names, definitions, corrections and format")


def two_servers(v, home):
    """The first two of a file work side by side; the second only checks, at a save. A third is left out, and one may be missing."""
    log = home / "two.log"
    v.env.update(FAKE_LSP_LOG=str(log))
    v.env.pop("FAKE_LSP_DUMP", None)
    configure(home, section("checks", ".txt", "checker") + section("names", ".txt;Makefile") + section("third", ".txt"))
    path = home / "a.txt"
    path.write_text("TODO and FIXME\n")
    with start(v, home, [path], "a.txt", fresh=True) as app:
        app.wait("python status checks  names   ✕ 1  ⚠ 1", 10)
        assert "lsp third" not in app.text()
        v.key(CTRL, "End")
        typed(v, "FIXME f")
        app.wait("completion items=4")  # Of the one that has them.
        v.key("Escape")
        assert last(app, r"^python status (.*)") == "checks  names   ✕ 1  ⚠ 1"
        app.save()
        app.wait("python status checks  names   ✕ 2  ⚠ 1")
        # Plain text with another ending has none, and says so.
        (home / "b.other").write_text("x\n")
        v.key(CTRL, "q")
        assert app.process.wait(timeout=10) == 0
    with start(v, home, [home / "b.other"], "b.other", fresh=True) as app:
        sleep(0.5)
        v.key("F12")
        app.wait("message No language server is set up for this kind of file")
        assert "lsp " not in app.text()
    configure(home, "\n[server gone]\ncommand=no-such-program --x\nfiles=.txt\n")
    with start(v, home, [path], "a.txt", fresh=True) as app:
        app.wait("python status gone missing", 10)
        v.key("F12")
        app.wait("message gone: there is no program no-such-program.")
        v.key(CTRL, "End")
        typed(v, "still typing")
        app.save()
        assert path.read_text().endswith("still typing")
    print("two_servers: both add problems, one completes, and a missing one says so")


def beside_latex(v, home):
    """In LaTeX what STC knows comes first, and the server has the rest."""
    configure(home, section("tex", ".tex;.bib"))
    path = home / "paper.tex"
    path.write_text("\\documentclass{article}\n\\begin{document}\n\\label{sec:mine} TODO \\ref{sec:mine} word\n\n\\end{document}\n")
    with start(v, home, [path], "paper.tex", fresh=True) as app:
        app.wait("python status tex   ✕ 0  ⚠ 1", 10)
        go(v, 4)
        typed(v, "forest of prose ")  # Words of the text ask nobody.
        sleep(0.4)
        assert "completion items" not in app.text(), app.text()[-800:]
        typed(v, "\\ref{")
        app.wait("completion items=1 ")  # STC's own: sec:mine.
        v.key("Escape")
        typed(v, "} \\input{fi")
        app.wait("completion items=4")
        v.key("Escape")
        typed(v, "}\\fo")
        app.wait("completion items=4", count=2)
        sleep(0.3)
        v.key("Escape")
        # Its label by STC; the word by the server.
        go(v, 3, 30)
        v.key("F12")
        sleep(0.5)
        assert "Ln 3, Col 1 " in last(app, r"^bottom (.*)") + " ", app.text()[-800:]
        go(v, 4)
        typed(v, "TODO ")
        go(v, 4, 2)
        v.key("F12")  # The first use of the word is the definition, for the fake server.
        sleep(0.5)
        assert "Ln 3, Col 18" in last(app, r"^bottom (.*)"), app.text()[-800:]
        v.key(SHIFT, "F12")
        app.wait("message 2 references.")
        sleep(0.3)
        v.key("Escape")
        app.save()
        v.key(CTRL, "q")
        assert app.process.wait(timeout=10) == 0
    print("beside_latex: its lists and definitions stay, and the server has the rest")


def short_list(v, home):
    """The window of a list may, for a moment, be much shorter than the list."""
    configure(home, section("tex", ".tex;.bib"))
    path = home / "paper.tex"
    path.write_text("\\documentclass{article}\n\\begin{document}\n" + "".join(f"\\label{{sec:n{i}}}\n" for i in range(30)) + "\n\\end{document}\n")
    with start(v, home, [path], "paper.tex", fresh=True) as app:
        app.wait("menus filled", 10)
        sleep(0.3)
        go(v, 33)
        before = set(windows(v))
        typed(v, "\\ref{sec")
        app.wait("completion items=30")
        sleep(0.2)
        new = [w for w in windows(v) if w not in before]
        assert new, "no list"
        for height in (40, 20, 5, 1, 150):
            for w in new:
                display.resize(v.d, w, 200, height)
            display.sync(v.d, 0)
            sleep(0.1)
        v.key("Return")
        sleep(0.2)
        app.save()
        assert "\\ref{sec:n" in path.read_text(), path.read_text()[-200:]
    print("short_list: a list shorter than its scroll bar is fine for GTK")


def windows(v):
    """The windows on the screen."""
    text = sp.check_output(["xwininfo", "-root", "-children"], env=v.env, text=True)
    found = [int(x, 16) for x in re.findall(r"^\s+(0x[0-9a-f]+) ", text, re.M)]
    return [w for w in found if "IsViewable" in sp.run(["xwininfo", "-id", str(w)], env=v.env, text=True, capture_output=True).stdout]


def set_up(v, home):
    """A known server is added to the settings from the list, or said how to install."""
    bin_ = home / ".local/bin"
    bin_.mkdir(parents=True, exist_ok=True)
    configure(home)
    ini = home / ".config/stc/settings-user.ini"
    before = ini.read_text()
    path = home / "x.tex"
    path.write_text("\\section{TODO}\n")
    path_was = v.env["PATH"]
    v.env["PATH"] = "/usr/bin:/bin"
    try:
        with start(v, home, [path], "x.tex", fresh=True) as app:
            app.wait("italics on")
            command(v, "set up language servers")
            sleep(0.4)
            v.key("Return")  # LaTeX is first in a LaTeX file.
            app.wait("dialog texlab is not installed")
            sleep(0.4)
            v.key("Alt_L", "o")
            app.wait("message Copied: https://github.com/latex-lsp/texlab/releases")
            assert ini.read_text() == before
            assert selected(v, "clipboard") == b"https://github.com/latex-lsp/texlab/releases"
            program = bin_ / "texlab"
            program.write_text(f"#!/bin/sh\nexec {FAKE} general\n")
            program.chmod(0o755)
            command(v, "set up language servers")
            sleep(0.4)
            v.key("Return")
            app.wait("message texlab is set up for LaTeX and BibTeX")
            app.wait("python status texlab   ✕ 0  ⚠ 1", 10)  # The file that is open has it at once.
            assert ini.read_text().endswith("[server texlab]\ncommand=texlab\nfiles=.tex;.bib;.sty;.cls\n"), ini.read_text()
            assert "settings problems" not in app.text(), app.text()
    finally:
        v.env["PATH"] = path_was
    print("set_up: writes the section of a program that is there, and tells how to get one that is not")


def changed_settings(v, home):
    """A change of the sections takes effect in the open files; wrong ones are not saved."""
    configure(home, section("one", ".demo"))
    ini = home / ".config/stc/settings-user.ini"
    path = home / "c.demo"
    path.write_text("TODO\n")
    with start(v, home, [path], "c.demo", fresh=True) as app:
        app.wait("python status one   ✕ 0  ⚠ 1", 10)
        ini.write_text(ini.read_text().replace("[server one]", "[server two]"))
        app.wait("python status two   ✕ 0  ⚠ 1", 10)
        app.wait("lsp two ready")
        ini.write_text("[editor]\n")
        app.wait("lsp two stopped", 10)
        v.key(CTRL, "End")
        typed(v, "more")
        app.save()
        assert path.read_text() == "TODO\nmore"
        v.key("F12")
        app.wait("message No language server is set up")
        ini.write_text("[editor]\n[server bad]\ncommand=x\nfiles=.demo;.py\nsettings={oops\n[server none]\nfiles=.c\n[server]\n")
        app.wait("settings problems", 10)
        problems = app.text().split("settings problems", 1)[1]
        for words in ("files must be without Python files", "settings must be JSON in one line", "[server none] needs a command", "give the server a name"):
            assert words in problems, problems[:900]
    print("changed_settings: servers follow the settings while files are open")


def run():
    with desktop() as (v, home):
        v.env.update(STC_TRACE="1")
        tests = [other_files, two_servers, beside_latex, short_list, set_up, changed_settings]
        only = sys.argv[1:]
        for test in tests:
            if not only or test.__name__ in only:
                test(v, home)
    print("Language server tests passed")


if __name__ == "__main__":
    run()
