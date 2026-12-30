"""Milestone 5 workflows: LaTeX builds, problems, SyncTeX, completion and spelling.

The exit test is latex_scenario, the DESIGN.md LaTeX scenario with the real
latexmk and pdfLaTeX: start in a chapter with spaces in its path, fix a
misspelling, complete a citation, build the main document, fix a deliberate
typo through the build panel, show the place in the PDF through a stand-in for
Flatpak Okular, jump back from the PDF through the inverse search request file,
see the PDF go stale, and cancel a rebuild while typing.

missing_tools, ambiguous_roots and failed_bibliography cover the rest of the
scenario: missing latexmk, engines and Biber, documents that share a chapter,
!TEX root cycles, and a bibliography pass that fails after a good build.
"""

import re
import shlex
import shutil
import subprocess as sp
import sys
from pathlib import Path

from editor import APP, CTRL, desktop, sleep, wait_for
from workflow import SHIFT, configure, start

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "bench"))

ALT = "Alt_L"
KEYS = {
    "\\": ("backslash",),
    "{": (SHIFT, "braceleft"),
    "}": (SHIFT, "braceright"),
    "~": (SHIFT, "asciitilde"),
    ":": (SHIFT, "colon"),
    "%": (SHIFT, "percent"),
    " ": ("space",),
    ".": ("period",),
    ",": ("comma",),
    "\n": ("Return",),
}

MAIN = r"""\documentclass{article}
\begin{document}
\section{Introduction}\label{sec:intro}
\input{source files/chapter 01}
\bibliographystyle{plain}
\bibliography{refs}
\end{document}
"""

CHAPTER = r"""\section{Results}\label{sec:results}
This is teh first chapter, see Section~\ref{sec:intro}.
The \textbff{key} result.
Cited work:
"""

BIB = r"""@book{knuth84,
  author = {Donald E. Knuth},
  title = {The {\TeX}book},
  publisher = {Addison-Wesley},
  year = 1984,
}
@book{lamport94,
  author = {Leslie Lamport},
  title = {{\LaTeX}: A Document Preparation System},
  publisher = {Addison-Wesley},
  year = 1994,
}
"""


def type_tex(v, text, gap=0.0):
    for ch in text:
        if ch in KEYS:
            v.key(*KEYS[ch])
        elif ch.isupper():
            v.key(SHIFT, ch.lower())
        else:
            v.key(ch)
        if gap:
            sleep(gap)
    sleep(0.05)


def command(v, name):
    v.key(CTRL, SHIFT, "p")
    sleep(0.25)
    type_tex(v, name)
    sleep(0.2)
    v.key("Return")
    sleep(0.25)


def goto_line(v, line):
    v.key(CTRL, "g")
    sleep(0.15)
    type_tex(v, str(line))
    v.key("Return")
    sleep(0.15)


def latencies(text, since=0):
    return [int(n) / 1000 for n in re.findall(r"edit us=(\d+)", text[since:])]


def p95(values):
    values = sorted(values)
    return values[max(0, int(len(values) * 0.95 + 0.5) - 1)]


def latex_settings(home, extra=""):
    configure(home)
    (home / ".config/stc/settings-user.ini").write_text("[editor]\n[LaTeX]\n" + extra)


def fake_tool(path, body):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text("#!/bin/sh\n" + body)
    path.chmod(0o755)


def viewer_calls(home):
    log = home / "viewer.log"
    return [line.split("|")[:-1] for line in log.read_text().splitlines()] if log.exists() else []


def latex_scenario(v, home):
    proj = home / "thesis"
    (proj / "source files").mkdir(parents=True, exist_ok=True)
    (proj / "main.tex").write_text(MAIN)
    chapter = proj / "source files/chapter 01.tex"
    chapter.write_text(CHAPTER)
    (proj / "refs.bib").write_text(BIB)
    # A stand-in for Flatpak Okular: the flatpak command logs its arguments.
    bin_dir = home / "bin"
    fake_tool(bin_dir / "flatpak", 'printf "%s|" "$@" >> "$HOME/viewer.log"; echo >> "$HOME/viewer.log"\n')
    (home / ".local/share/flatpak/app/org.kde.okular").mkdir(parents=True, exist_ok=True)
    # latexmk that waits first while $HOME/slow exists, for cancelling.
    fake_tool(
        bin_dir / "slow-latexmk",
        'echo $$ > "$HOME/wrapper.pid"\nwhile [ -e "$HOME/slow" ]; do sleep 0.1; done\nexec latexmk "$@"\n',
    )
    latex_settings(home, f"latexmk_command={bin_dir / 'slow-latexmk'}\n")
    saved_path = v.env["PATH"]
    v.env["PATH"] = f"{bin_dir}:{saved_path}"
    try:
        with start(v, home, [proj, chapter], "chapter 01.tex", fresh=True) as app:
            # The main document is found from the chapter: it includes it.
            app.wait("latex status main.tex", timeout=10)
            # Spelling: teh is marked, and Ctrl+. offers the fix.
            wait_for(
                lambda: any(int(n) >= 1 for n in re.findall(r"spell chapter 01\.tex words=\d+ misspelled=(\d+)", app.text())),
                lambda: "no spelling marks:\n" + app.text()[-2000:],
                10,
            )
            goto_line(v, 2)
            for _ in range(9):
                v.key("Right")
            v.key(CTRL, "period")
            app.wait("spell suggest word=teh")
            sleep(0.2)
            v.key("Return")
            sleep(0.2)
            # Complete a citation: two entries, narrowed by the typed prefix.
            goto_line(v, 4)
            v.key("End")
            since = len(app.text())
            type_tex(v, " \\cite{", gap=0.03)
            app.wait("completion items=2")
            type_tex(v, "kn", gap=0.03)
            sleep(0.3)
            v.key("Return")
            sleep(0.2)
            type_tex(v, "}.", gap=0.03)
            typed = latencies(app.text(), since)
            # Build: the chapter is saved first, and the typo stops pdfLaTeX.
            v.key(CTRL, "b")
            app.wait("latex build start root=" + str(proj / "main.tex"))
            app.wait("latex build done", timeout=60)
            text = app.text()
            assert "\\cite{knuth84}." in chapter.read_text(), chapter.read_text()
            assert "teh" not in chapter.read_text(), chapter.read_text()
            done = re.findall(r"latex build done root=\S+ status=(\d+) errors=(\d+)", text)[-1]
            assert done[0] != "0" and done[1] == "1", done
            assert f"latex problem severity=1 source=LaTeX at={chapter}:3 message=Undefined control sequence" in text
            app.wait("latex marks chapter 01.tex")
            # The build output opens without taking the keyboard.
            app.wait("latex panel shown focus=0")
            app.wait("latex panel at x=")
            # Fix the typo through the panel: double-click the error line.
            x, y, line = map(int, re.findall(r"latex panel at x=(\d+) y=(\d+) line=(\d+)", app.text())[-1])
            v.click(x + 40, y + line // 2)
            v.click(x + 40, y + line // 2)
            app.wait(f"latex jump {chapter}:3")
            # Resting the pointer on the mark shows the message.
            app.wait("latex mark at x=")
            x, y, line = map(int, re.findall(r"latex mark at x=(\d+) y=(\d+) line=(\d+)", app.text())[-1])
            v.move(x + 4, y + line // 2)
            sleep(0.1)
            v.move(x + 6, y + line // 2)
            app.wait("hover tip Undefined control sequence", timeout=5)
            v.move(2, 2)  # Away again, which hides it.
            sleep(0.2)
            type_tex(v, "\\textbf")  # Replaces the selected \textbff.
            sleep(0.2)
            v.key(CTRL, "b")
            app.wait("latex build done", count=2, timeout=90)
            done = re.findall(r"latex build done root=\S+ status=(\d+) errors=(\d+)", app.text())[-1]
            assert done == ("0", "0"), app.text()[-4000:]
            assert "The \\textbf{key} result." in chapter.read_text()
            # The PDF shows the caret's place: Flatpak Okular, without raising it.
            wait_for(lambda: viewer_calls(home), "viewer not started", 5)
            call = viewer_calls(home)[-1]
            assert call[:4] == ["run", "org.kde.okular", "--unique", "--noraise"], call
            assert call[4] == f"{proj / 'main.pdf'}#src:3{chapter}", call
            # SyncTeX maps that line of the chapter into the PDF.
            out = sp.run(
                ["synctex", "view", "-i", f"3:1:{chapter}", "-o", str(proj / "main.pdf")],
                capture_output=True,
                text=True,
                check=True,
            ).stdout
            assert "Page:1" in out, out
            # Inverse search: the command for Flatpak Okular appends to a file STC watches.
            command(v, "inverse search")
            app.wait("latex inverse setup kind=okular-flatpak command=")
            template = re.search(r"latex inverse setup kind=okular-flatpak command=(.*)\n", app.text()).group(1)
            okular = template.replace("%f", shlex.quote(str(proj / "main.tex"))).replace("%l", "5")
            sp.run(["sh", "-c", okular], check=True, env=v.env)
            app.wait(f"latex inverse {proj / 'main.tex'}:5")
            # Opened, and written to a while later or in two parts.
            request = Path(shlex.split(okular)[2].split(">> ")[1].strip("'\""))
            for line, parts, gap in ((6, [f"{proj}/main.tex:6\n"], 0.3), (7, [f"{proj}/main.tex:7\n"], 0.06), (8, [f"{proj}/main.tex:8"], 0.1),
                                     (9, [f"{proj}/main.tex", ":9\n"], 0.22), (12, [f"{proj}/main.tex:1", "2\n"], 0.22)):
                with request.open("a") as f:
                    for part in parts:
                        sleep(gap)
                        f.write(part)
                        f.flush()
                app.wait(f"latex inverse {proj / 'main.tex'}:{line}")
            wait_for(lambda: not list(request.parent.glob("inverse-search*")), "requests stay behind", 3)
            assert f"latex inverse {proj / 'main.tex'}:1\n" not in app.text(), "it jumped to a part of the number"
            # Typing makes the PDF stale.
            type_tex(v, "%")
            wait_for(
                lambda: re.search(r"latex status main\.tex  ✓.*PDF stale", app.text()),
                lambda: "PDF not stale:\n" + app.text()[-2000:],
                5,
            )
            # Cancel a rebuild while typing.
            (home / "slow").touch()
            v.key(CTRL, "b")
            app.wait("latex build start", count=3)
            app.wait("latex status main.tex  building")
            since = len(app.text())
            type_tex(v, " still typing", gap=0.03)
            typed += latencies(app.text(), since)
            pid = int((home / "wrapper.pid").read_text())
            v.key(CTRL, ALT, "c")
            app.wait("latex build cancelled")
            app.wait("latex status main.tex  cancelled")
            wait_for(lambda: not Path(f"/proc/{pid}").exists(), "the build kept running", 3)
            (home / "slow").unlink()
            print(f"latex typing p95={p95(typed):.1f} ms max={max(typed):.1f} ms n={len(typed)}", flush=True)
            assert p95(typed) < (60 if "asan" in str(APP) else 20), typed
            v.key(CTRL, "q")
            assert app.process.wait(timeout=10) == 0
    finally:
        v.env["PATH"] = saved_path


def missing_tools(v, home):
    proj = home / "missing"
    proj.mkdir(exist_ok=True)
    main = proj / "main.tex"
    main.write_text("\\documentclass{article}\n\\begin{document}\nHello.\n\\end{document}\n")
    latex_settings(home)
    saved_path = v.env["PATH"]
    try:
        # No latexmk at all.
        empty = home / "empty-bin"
        empty.mkdir(exist_ok=True)
        v.env["PATH"] = str(empty)
        with start(v, home, [main], "main.tex", fresh=True) as app:
            app.wait("latex status main.tex", timeout=10)
            v.key(CTRL, "b")
            app.wait("message latexmk was not found on PATH")
            app.wait("latex status main.tex  cannot build")
            app.wait("latex panel shown focus=0")
            v.key(CTRL, "q")
        # latexmk, but not the engine the document asks for.
        only = home / "only-latexmk"
        only.mkdir(exist_ok=True)
        if not (only / "latexmk").exists():
            (only / "latexmk").symlink_to("/usr/bin/latexmk")
        v.env["PATH"] = str(only)
        main.write_text("% !TEX program = xelatex\n" + main.read_text())
        with start(v, home, [main], "main.tex", fresh=True) as app:
            app.wait("latex status main.tex", timeout=10)
            v.key(CTRL, "b")
            app.wait("message xelatex was not found on PATH")
            v.key(CTRL, "q")
        # biblatex needs Biber, which is not installed here.
        v.env["PATH"] = saved_path
        main.write_text(
            "\\documentclass{article}\n\\usepackage{biblatex}\n\\addbibresource{refs.bib}\n"
            "\\begin{document}\nHello \\cite{knuth84}.\n\\printbibliography\n\\end{document}\n"
        )
        (proj / "refs.bib").write_text(BIB)
        with start(v, home, [main], "main.tex", fresh=True) as app:
            app.wait("latex status main.tex", timeout=10)
            v.key(CTRL, "b")
            app.wait("latex build done", timeout=60)
            app.wait("latex problem severity=1 source=STC at=" + str(main) + ":0 message=This document uses biblatex with Biber")
            v.key(CTRL, "q")
    finally:
        v.env["PATH"] = saved_path


def ambiguous_roots(v, home):
    proj = home / "shared"
    proj.mkdir(exist_ok=True)
    for name in ("a", "b"):
        (proj / f"{name}.tex").write_text(
            f"\\documentclass{{article}}\n\\begin{{document}}\nDocument {name}.\n\\input{{common}}\n\\end{{document}}\n"
        )
    common = proj / "common.tex"
    common.write_text("Shared text.\n")
    # !TEX root comments that point at each other.
    (proj / "x.tex").write_text("% !TEX root = y.tex\nx\n")
    (proj / "y.tex").write_text("% !TEX root = x.tex\ny\n")
    latex_settings(home, "view_after_build=false\n")
    with start(v, home, [proj, common], "common.tex", fresh=True) as app:
        v.key(CTRL, "b")
        app.wait("palette 3 items=2")
        sleep(0.3)
        type_tex(v, "b.tex")
        sleep(0.2)
        v.key("Return")
        app.wait("latex build start root=" + str(proj / "b.tex"))
        app.wait("latex build done", timeout=60)
        # The choice is remembered.
        v.key(CTRL, "b")
        app.wait("latex build start root=" + str(proj / "b.tex"), count=2)
        app.wait("latex build done", count=2, timeout=60)
        assert app.text().count("palette 3 items=2") == 1, "asked again"
        v.key(CTRL, "q")
    with start(v, home, [proj, proj / "x.tex"], "x.tex") as app:
        v.key(CTRL, "b")
        app.wait("message The !TEX root comments form a cycle: x.tex → y.tex → x.tex.")
        v.key(CTRL, "q")
    # Only the first 64 KiB of a file are read to find its document, but a
    # \documentclass further on still counts.
    late = home / "late"
    late.mkdir(exist_ok=True)
    notes = "".join(f"% preamble note {i:05d} {'x' * 60}\n" for i in range(1200))
    (late / "late.tex").write_text(notes + "\\documentclass{article}\n\\begin{document}\nLate.\n\\end{document}\n")
    (late / "long chapter.tex").write_text("% !TEX root = late.tex\n" + "Words in a long chapter.\n" * 5000)
    for name in ("late.tex", "long chapter.tex"):
        with start(v, home, [late, late / name], name) as app:
            app.wait("latex status late.tex", timeout=10)
            v.key(CTRL, "q")


def failed_bibliography(v, home):
    proj = home / "bib"
    proj.mkdir(exist_ok=True)
    main = proj / "main.tex"
    main.write_text(
        "\\documentclass{article}\n\\begin{document}\nSee \\cite{knuth84}.\n"
        "\\bibliographystyle{plain}\n\\bibliography{refs}\n\\end{document}\n"
    )
    bib = proj / "refs.bib"
    bib.write_text(BIB)
    latex_settings(home, "view_after_build=false\n")
    with start(v, home, [proj, main], "main.tex", fresh=True) as app:
        v.key(CTRL, "b")
        app.wait("latex build done", timeout=60)
        assert re.findall(r"latex build done root=\S+ status=(\d+) errors=(\d+)", app.text())[-1] == ("0", "0")
        app.wait("latex status main.tex  ✓")
        good = (proj / "main.pdf").stat().st_mtime
        # Break the bibliography: a missing comma after a field.
        bib.write_text(BIB.replace("author = {Donald E. Knuth},", "author = {Donald E. Knuth}"))
        v.key(CTRL, "End")
        type_tex(v, "%")  # Changes the text, so latexmk runs again.
        v.key(CTRL, "b")
        app.wait("latex build done", count=2, timeout=60)
        text = app.text()
        assert re.findall(r"latex build done root=\S+ status=(\d+) errors=(\d+)", text)[-1][0] != "0", text[-3000:]
        assert f"latex problem severity=1 source=BibTeX at={bib}:3 message=I was expecting a `,' or a `}}'" in text, text[-3000:]
        app.wait("[pdf from failed build]")
        assert (proj / "main.pdf").stat().st_mtime >= good
        # F6 goes to the problem in the bibliography, which gets the mark.
        v.key("F6")
        app.wait(f"latex jump {bib}:3")
        app.wait("latex marks refs.bib")
        v.key(CTRL, "q")


def snippets_and_navigation(v, home):
    proj = home / "snip"
    proj.mkdir(exist_ok=True)
    main = proj / "main.tex"
    main.write_text(
        "\\documentclass{article}\n\\begin{document}\nSee \\cite{knuth84} and \\ref{sec:a}.\n"
        "\\section{A}\\label{sec:a}\nWordz here.\n\n\\end{document}\n"
        "% \\bibliography{refs}\n"
    )
    (proj / "refs.bib").write_text(BIB)
    main.write_text(main.read_text().replace("% \\bibliography{refs}\n", "").replace(
        "\\end{document}", "\\bibliography{refs}\n\\end{document}"))
    latex_settings(home, "view_after_build=false\n")
    ini = home / ".config/stc/settings-user.ini"
    with start(v, home, [proj, main], "main.tex", fresh=True) as app:
        app.wait("latex status main.tex", timeout=10)
        # \begin{fig… completes to a figure with fields visited by Tab.
        goto_line(v, 6)
        type_tex(v, "\\begin{fig", gap=0.03)
        app.wait("completion items=")
        sleep(0.3)
        v.key("Return")
        sleep(0.2)
        v.key("Tab")  # Keep \linewidth in field 1.
        type_tex(v, "plot.pdf")
        v.key("Tab")
        type_tex(v, "A plot")
        v.key("Tab")
        type_tex(v, "plot")
        v.key("Tab")  # Leaves the snippet after \end{figure}.
        type_tex(v, "%")
        app.save()
        text = main.read_text()
        figure = (
            "\\begin{figure}[htbp]\n\t\\centering\n\t\\includegraphics[width=\\linewidth]{plot.pdf}\n"
            "\t\\caption{A plot}\n\t\\label{fig:plot}\n\\end{figure}%\n"
        )
        assert figure.replace("\t", "    ") in text, text
        # F12 on a citation key opens the bibliography entry, and on a reference the label.
        goto_line(v, 3)
        for _ in range(11):
            v.key("Right")
        v.key("F12")
        app.wait("load refs.bib")
        sleep(0.3)
        v.key(CTRL, "w")
        sleep(0.3)
        # The personal dictionary: add a word, and it is accepted from then on.
        goto_line(v, 5)
        v.key("Right")
        v.key("Right")
        v.key(CTRL, "period")
        app.wait("spell suggest word=Wordz")
        sleep(0.2)
        v.key("End")  # The last two rows: add and ignore.
        v.key("Up")
        v.key("Return")
        app.wait('message Added "Wordz"')
        assert "added_words=Wordz\n" in ini.read_text(), ini.read_text()
        v.key(CTRL, "q")


def problems_without_panel(v, home):
    """F6 goes to a warning of a good build, whose output was never shown."""
    proj = home / "quiet"
    proj.mkdir(exist_ok=True)
    main = proj / "main.tex"
    main.write_text("\\documentclass{article}\n\\begin{document}\nSee \\ref{nowhere}.\n\\end{document}\n")
    latex_settings(home, "view_after_build=false\nbuild_panel=never\n")
    with start(v, home, [proj, main], "main.tex", fresh=True) as app:
        v.key(CTRL, "b")
        app.wait("latex build done", timeout=60)
        assert "latex panel shown" not in app.text()
        v.key("F6")
        app.wait(f"latex jump {main}:3")
        v.key(CTRL, "q")


def built_from_disk(v, home):
    """Ctrl+B reads a file again that another program changed, and then builds it."""
    proj = home / "outside"
    proj.mkdir(exist_ok=True)
    doc = proj / "doc.tex"
    text = "\\documentclass{article}\n\\begin{document}\n%s\n\\end{document}\n"
    doc.write_text(text % "Old.")
    latex_settings(home, "view_after_build=false\nbuild_panel=never\n")
    with start(v, home, [proj, doc], "doc.tex", fresh=True) as app:
        app.wait("menus filled")
        sleep(0.5)
        doc.write_text(text % "New.")
        v.key(CTRL, "b")
        app.wait("message Reloaded doc.tex from disk.")
        app.wait("latex build done", timeout=60)
        said = app.text()
        assert said.index("message Reloaded doc.tex") < said.index("latex build start"), said[-1500:]
        assert app.clipboard().decode() == text % "New."
        v.key(CTRL, "q")


def build_what_was_asked(v, home):
    """Ctrl+B builds the document that was in front, whatever is by the time that files are read or saved."""
    from projects import focus
    from safety import save_over

    proj = home / "asked"
    log, one, two = proj / "output.txt", proj / "first.tex", proj / "second.tex"
    text = "\\documentclass{article}\n\\begin{document}\n%s\n\\end{document}\n"
    latex_settings(home, "view_after_build=false\nbuild_panel=never\n")
    proj.mkdir()
    for close in (False, True):
        log.write_text("short\n")
        one.write_text(text % "One.")
        two.write_text(text % "Two.")
        with start(v, home, [log, two, one], "first.tex", fresh=True) as app:
            app.wait("menus filled")
            sleep(0.8)
            log.write_text("one two three\n" * (64 << 16))  # 56 MiB take a while to read.
            v.key(CTRL, "b")
            sleep(0.05)
            v.key(*((CTRL, "w") if close else (ALT, "2")))
            if close:
                app.wait("message Not building: first.tex was closed.", 20)
                sleep(0.5)
                assert "latex build start" not in app.text(), app.text()[-2000:]
            else:
                app.wait("latex build done", 60)
                said = app.text()
                assert said.index("message Reloaded output.txt") < said.index("latex build start"), said[-2000:]
                assert [p.name for p in proj.glob("*.pdf")] == ["first.pdf"], said[-2000:]
            app.process.kill()

    # Changed while a large file is read again.
    log.write_text("short\n")
    one.write_text(text % "First.")
    with start(v, home, [log, one], "first.tex", fresh=True) as app:
        app.wait("menus filled")
        sleep(0.8)
        log.write_text("one two three\n" * (9 << 20))
        v.key(CTRL, "b")
        sleep(0.25)
        assert "latex build start" not in app.text()
        (proj / "new").write_text(text % "Second.")
        (proj / "new").rename(one)
        app.wait("latex build done", 60)
        assert "Second." in sp.run(["pdftotext", proj / "first.pdf", "-"], capture_output=True, text=True, check=True).stdout
        assert app.clipboard().decode() == text % "Second."
        app.process.kill()

    # Save As gives it another name. A large text takes a while to be written.
    shutil.rmtree(proj)
    proj.mkdir()
    one.write_text(text % "One." + "% one two three\n" * (3 << 20))
    with start(v, home, [one], "first.tex", fresh=True) as app:
        app.wait("menus filled", 20)
        sleep(1)
        save_over(v, proj / "copy.tex")
        app.wait("message Saving first.tex", 10)
        focus(v, ".tex")
        v.key(CTRL, "b")
        app.wait("latex build start", 30)
        assert re.findall(r"latex build start root=(\S+)", app.text()) == [str(proj / "copy.tex")], app.text()[-2000:]
        app.wait("latex build done", 60)
        assert [p.name for p in proj.glob("*.pdf")] == ["copy.pdf"]
        app.process.kill()
    print("build_what_was_asked: after a change of tab, closed, changed, and with a new name")


def built_after_restart(v, home):
    """Ctrl+B saves a chapter whose changes came back with the session, though its tab was not shown yet."""
    from projects import focus

    proj = home / "back"
    proj.mkdir()
    main, chapter = proj / "main.tex", proj / "chapter.tex"
    latex_settings(home, "view_after_build=false\nbuild_panel=never\n")
    main.write_text("\\documentclass{article}\n\\begin{document}\n\\input{chapter}\n\\end{document}\n")
    chapter.write_text("fore\n")
    with start(v, home, [chapter, main], "main.tex", fresh=True) as app:
        app.wait("menus filled")
        v.key(ALT, "1")
        focus(v, "chapter.tex")
        type_tex(v, "be")
        v.key(ALT, "2")
        focus(v, "main.tex")
        v.key(CTRL, "q")
        assert app.process.wait(timeout=10) == 0
    assert chapter.read_text() == "fore\n"
    with start(v, home, [], "main.tex") as app:
        app.wait("menus filled")
        sleep(0.5)
        v.key(CTRL, "b")
        app.wait("latex build done", 60)
        assert chapter.read_text() == "before\n", app.text()[-2000:]
        assert "before" in sp.run(["pdftotext", proj / "main.pdf", "-"], capture_output=True, text=True, check=True).stdout
        app.process.kill()
    print("built_after_restart: with the text that was not saved")


def local_package(v, home):
    """Ctrl+B saves the style file of the document, and one that this loads, from either tab."""
    from projects import focus

    proj = home / "style"
    proj.mkdir()
    main, style, more = proj / "main.tex", proj / "paperdefs.sty", proj / "more.sty"
    latex_settings(home, "view_after_build=false\nbuild_panel=never\n")
    main.write_text("\\documentclass{article}\n\\usepackage{paperdefs}\n\\begin{document}\n\\mytitle\\mymore\n\\end{document}\n")
    style.write_text("%\n% !TEX root = main.tex\n\\RequirePackage{more}\n\\newcommand{\\mytitle}{fore}\n")
    more.write_text("%\n\\newcommand{\\mymore}{hind}\n")

    def pdf():
        return sp.run(["pdftotext", proj / "main.pdf", "-"], capture_output=True, text=True, check=True).stdout

    def add(line, letters):
        goto_line(v, line)
        v.key("End")
        v.key("Left")
        for _ in range(4):
            v.key("Left")
        type_tex(v, letters)

    with start(v, home, [more, style, main], "main.tex", fresh=True) as app:
        app.wait("menus filled")
        for tab, name, line, letters in (("1", "more.sty", 2, "be"), ("2", "paperdefs.sty", 4, "be")):
            v.key(ALT, tab)
            focus(v, name)
            add(line, letters)
        v.key(ALT, "3")
        focus(v, "main.tex")
        v.key(CTRL, "b")
        app.wait("latex build done", 60)
        assert "beforebehind" in pdf(), (pdf(), style.read_text(), more.read_text())
        v.key(ALT, "2")
        focus(v, "paperdefs.sty")
        type_tex(v, "ca")
        v.key(CTRL, "b")
        app.wait("latex build done", 60, count=2)
        assert "becaforebehind" in pdf(), (pdf(), style.read_text())
        app.process.kill()
    print("local_package: built with the unsaved text of both, also from the style's tab")


def queued_build(v, home):
    """Ctrl+B during a build saves then; the rerun builds that text, not later typing."""
    proj = home / "queued"
    proj.mkdir(exist_ok=True)
    doc = proj / "doc.tex"
    doc.write_text("\\documentclass{article}\n\\begin{document}\nText.\n\\end{document}\n")
    wrapper = home / "bin/slow-latexmk"
    fake_tool(wrapper, 'while [ -e "$HOME/slow" ]; do sleep 0.1; done\nexec latexmk "$@"\n')
    latex_settings(home, f"latexmk_command={wrapper}\nview_after_build=false\nbuild_panel=never\n")
    (home / "slow").touch()
    try:
        with start(v, home, [proj, doc], "doc.tex", fresh=True) as app:
            v.key(CTRL, "End")
            type_tex(v, "% one")
            v.key(CTRL, "b")
            app.wait("latex build start")
            type_tex(v, " two")
            v.key(CTRL, "b")
            wait_for(lambda: doc.read_text().endswith("% one two"), lambda: "not saved at Ctrl+B: " + doc.read_text(), 5)
            type_tex(v, " three")
            sleep(0.3)
            (home / "slow").unlink()
            app.wait("latex build done", count=2, timeout=60)
            sleep(0.5)
            assert app.text().count("latex build start") == 2, app.text()[-2000:]
            assert doc.read_text().endswith("% one two"), "saved text typed after Ctrl+B: " + doc.read_text()
            v.key(CTRL, "s")
            wait_for(lambda: doc.read_text().endswith("% one two three"), "the last edit was lost", 5)
            v.key(CTRL, "q")
    finally:
        (home / "slow").unlink(missing_ok=True)


def run():
    with desktop() as (v, home):
        v.env.update(STC_TRACE="1")
        tests = [
            latex_scenario,
            missing_tools,
            ambiguous_roots,
            failed_bibliography,
            problems_without_panel,
            snippets_and_navigation,
            built_from_disk, build_what_was_asked, built_after_restart, local_package, queued_build,
        ]
        only = sys.argv[1:]
        for test in tests:
            if not only or test.__name__ in only:
                test(v, home)
    print("LaTeX tests passed")


if __name__ == "__main__":
    run()
