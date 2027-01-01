"""Terminals and messages below the editors, and the counts and the caret's place at the bottom.

Run with `python3 tests/terminal.py [test ...]`. The shell is bash in a private home.
"""

import re
import sys
from pathlib import Path

from editor import CTRL, desktop, selected, sleep, wait_for
from project import command, latencies, p95
from window import geometry
from workflow import ALT, SHIFT, configure, start, type_text

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "bench"))
import display  # noqa: E402


def shell(home):
    (home / ".bashrc").write_text("PS1='$ '\n")
    (home / ".hushlogin").touch()


def run_line(v, home, line, name="out"):
    """Types a line that writes to a file and gives back what it wrote."""
    out = home / name
    out.unlink(missing_ok=True)
    type_text(v, f"{line} > {out}\n")
    wait_for(lambda: out.exists() and out.read_text().endswith("\n"), f"nothing from {line}")
    return out.read_text().strip()


def make(home):
    proj = home / "proj"
    (proj / "sub").mkdir(parents=True)
    (proj / "sub/a.py").write_text("x = 1\n")
    (proj / "b.txt").write_text("words here\n")
    return proj


def folders(v, home):
    """Show Terminal starts in the project, Open Terminal Here in the file's folder; one that waits there is used again."""
    configure(home)
    shell(home)
    proj = make(home)
    with start(v, home, [proj, proj / "sub/a.py"], "a.py", fresh=True) as app:
        app.wait("menus filled")
        assert "libvte" not in Path(f"/proc/{app.process.pid}/maps").read_text(), "VTE is loaded before it is needed"
        v.key(CTRL, "grave")
        app.wait("terminal started")
        assert run_line(v, home, "pwd") == str(proj)
        command_from_text(v, "open terminal here")
        app.wait("terminal started", count=2)
        assert run_line(v, home, "pwd") == str(proj / "sub")
        app.wait("terminal name sub")
        # It is where the new one would be, and nothing runs in it.
        command_from_text(v, "open terminal here")
        sleep(0.4)
        assert app.text().count("terminal started") == 2, app.text()[-1500:]
        type_text(v, "cd ..\n")
        app.wait("terminal name proj", count=2)
        command_from_text(v, "open terminal here")
        app.wait("terminal started", count=3)
        # The end of a shell closes its tab, and the last one the panel.
        for left in (2, 1, 0):
            sleep(0.3)
            v.key(CTRL, "d")
            app.wait(f"terminal closed count={left}")
        app.wait("panel hidden")
        type_text(v, "yy")
        app.wait("edit us=")
        assert app.clipboard().startswith(b"yyx = 1"), app.clipboard()
    # From the side bar's menu, for a file and for a folder.
    with start(v, home, [proj, proj / "b.txt"], "b.txt", fresh=True) as app:
        app.wait("menus filled")
        sleep(0.3)
        for y, where, count in ((85, proj, 10), (63, proj / "sub", 8)):
            v.click(80, y, 3)
            sleep(0.3)
            for _ in range(count):
                v.key("Down")
            v.key("Return")
            app.wait(f"folder={where}\n")
            assert run_line(v, home, "pwd") == str(where)
        # Two of them: the first is in front again, and the other can be closed on its tab.
        assert app.text().count("terminal opened") == 2
    # Without a folder it is that of the file, and without a file the home folder.
    with start(v, home, [proj / "b.txt"], "b.txt", fresh=True) as app:
        v.key(CTRL, "grave")
        app.wait("terminal started")
        assert run_line(v, home, "pwd") == str(proj)
    with start(v, home, [], "untitled", fresh=True) as app:
        v.key(CTRL, "grave")
        app.wait("terminal started")
        assert run_line(v, home, "pwd") == str(home)
    print("folders: of the project, the file and the home; a waiting one is used again; the library loads when needed")


def command_from_text(v, name):
    v.key(CTRL, "1")
    sleep(0.1)
    command(v, name)


def to_terminal(v):
    """From the text to the terminal that shows: it is hidden and shown again."""
    v.key(CTRL, "grave")
    sleep(0.2)
    v.key(CTRL, "grave")
    sleep(0.2)


def keys(v, home):
    """The terminal gets the keys that are commands elsewhere, and Ctrl+` hides it with what runs in it."""
    configure(home)
    shell(home)
    (home / "a.txt").write_text("one two")
    with start(v, home, [home / "a.txt"], "a.txt", fresh=True) as app:
        v.key(CTRL, "grave")
        app.wait("terminal started")
        assert run_line(v, home, "echo first") == "first"
        # Ctrl+P is the line before, Ctrl+W deletes a word, Ctrl+K and Ctrl+D do not start a chord.
        v.key(CTRL, "p")
        for _ in range(3):
            v.key(CTRL, "w")
        type_text(v, "echo k")
        v.key(CTRL, "a")
        v.key(CTRL, "k")
        assert run_line(v, home, "echo clean") == "clean"
        assert "palette" not in app.text() and "a.txt" in " ".join(display.titles(v)), app.text()[-800:]
        # Ctrl+C stops a program; its name is on the tab while it runs.
        type_text(v, "sleep 50\n")
        app.wait("terminal name ~ · sleep")
        v.key(CTRL, "c")
        app.wait("terminal name ~\n", count=2)
        # Hidden and shown, the same shell goes on.
        type_text(v, "mark=kept\n")
        v.key(CTRL, "grave")
        app.wait("panel hidden")
        v.key(CTRL, "grave")
        app.wait("panel shown", count=2)
        assert app.text().count("terminal started") == 1
        assert run_line(v, home, "echo $mark") == "kept"
        # Copy and paste, with Shift as in other terminals, and from the palette's commands for the text.
        v.key(CTRL, "1")
        v.key(CTRL, "a")
        v.key(CTRL, "c")
        to_terminal(v)
        type_text(v, "echo ")
        v.key(CTRL, SHIFT, "v")
        sleep(0.2)
        assert run_line(v, home, "") == "one two"
        # Escape in the text leaves the terminal there, and one Ctrl+` hides it.
        v.key(CTRL, "1")
        v.key("Escape")
        sleep(0.2)
        assert app.text().count("panel hidden") == 2, app.text()[-800:]
        v.key(CTRL, "grave")
        app.wait("panel hidden", count=3)
        type_text(v, "in the text ")
        app.wait("edit us=")
        # The next one shows it and goes there.
        v.key(CTRL, "grave")
        assert run_line(v, home, "echo back") == "back"
        assert app.text().count("panel hidden") == 3
    print("keys: shell keys reach the shell; Ctrl+` shows and hides from anywhere; Escape does not close it")


def closing(v, home):
    """A program that still runs is asked about, before its tab closes and before STC quits, and ends with them."""
    configure(home)
    shell(home)
    (home / "a.txt").write_text("one\n")
    with start(v, home, [home / "a.txt"], "a.txt", fresh=True) as app:
        v.key(CTRL, "grave")
        app.wait("terminal started")
        pid = int(re.search(r"terminal started pid=(\d+)", app.text()).group(1))
        type_text(v, "sleep 60\n")
        app.wait("· sleep")
        v.key(CTRL, "1")
        v.key(CTRL, "q")
        app.wait("dialog Programs still run in the terminal")
        sleep(0.3)
        v.key("Escape")
        sleep(0.4)
        assert app.process.poll() is None and Path(f"/proc/{pid}").exists()
        v.key(CTRL, "q")
        app.wait("dialog Programs still run in the terminal", count=2)
        sleep(0.3)
        v.key(ALT, "q")
        assert app.process.wait(timeout=10) == 0
        wait_for(lambda: not Path(f"/proc/{pid}").exists(), "the shell still runs")
    # A waiting shell is no reason to ask.
    with start(v, home, [home / "a.txt"], "a.txt", fresh=True) as app:
        v.key(CTRL, "grave")
        app.wait("terminal started")
        sleep(0.4)
        v.key(CTRL, "1")
        v.key(CTRL, "q")
        assert app.process.wait(timeout=10) == 0
        assert "dialog" not in app.text()
    print("closing: asks when a program runs, not for a waiting shell; nothing is left running")


def flood(v, home):
    """Typing in the text stays quick while a program in the terminal prints without pause."""
    configure(home)
    shell(home)
    (home / "a.py").write_text("x = 1\n" * 200)
    with start(v, home, [home / "a.py"], "a.py", fresh=True) as app:
        v.key(CTRL, "grave")
        app.wait("terminal started")
        type_text(v, "yes some words\n")
        app.wait("· yes")
        v.key(CTRL, "1")
        since = len(app.text())
        for ch in "typed_beside = 1\n" * 4:
            type_text(v, ch)
        sleep(0.3)
        times = latencies(app.text(), since)
        assert p95(times) < 60, sorted(times)[-10:]
        to_terminal(v)
        v.key(CTRL, "c")
        app.wait("terminal name ~\n", count=2)
    print(f"flood: typing p95 {p95(times):.1f} ms over {len(times)} keys beside `yes`")


def build(v, home):
    """The output of a LaTeX build takes the terminal's place without taking the keyboard to nowhere."""
    configure(home)
    shell(home)
    (home / "p.tex").write_text("\\documentclass{article}\n\\begin{document}\nx\n\\end{document}\n")
    with start(v, home, [home / "p.tex"], "p.tex", fresh=True) as app:
        v.key(CTRL, "grave")
        app.wait("terminal started")
        command(v, "show or hide build output")
        sleep(0.3)
        v.key(CTRL, "1")
        to_terminal(v)
        assert run_line(v, home, "echo still") == "still"
    print("build: the terminal stays usable around it")


def counts(v, home):
    """The bottom has the lines, words and characters, and a message leaves them there."""
    configure(home)
    body = "one two\r\nthrée\r\n"
    (home / "a.txt").write_bytes(body.encode())
    (home / "big.txt").write_text("four words per line\n" * 100_000)
    with start(v, home, [home / "a.txt"], "a.txt", fresh=True) as app:
        app.wait("bottom 3 Lines, 3 Words, 14 Chars | Ln 1, Col 1")
        type_text(v, "a b ")
        app.wait("bottom 3 Lines, 5 Words, 18 Chars | Ln 1, Col 5")
        v.key(CTRL, "z")
        app.wait("bottom 3 Lines, 3 Words, 14 Chars | Ln 1, Col 1", count=2)
        v.key(CTRL, "n")
        app.wait("bottom 1 Line, 0 Words, 0 Chars | Ln 1, Col 1")
        v.key("x")
        app.wait("bottom 1 Line, 1 Word, 1 Char | Ln 1, Col 2")
        command(v, "reopen closed")
        app.wait("message No recently closed files.")
        type_text(v, "y")
        app.wait("bottom 1 Line, 1 Word, 2 Chars | Ln 1, Col 3")
        command(v, "line endings unix")
    with start(v, home, [home / "big.txt"], "big.txt", fresh=True) as app:
        app.wait("counted words=400000 chars=2000000")
        app.wait("bottom 100001 Lines, 400000 Words, 2000000 Chars | Ln 1, Col 1")
        type_text(v, "more ")
        app.wait("bottom 100001 Lines, 400001 Words, 2000005 Chars | Ln 1, Col 6")
        v.key(CTRL, "w")
    print("counts: of small and large files, after typing and undo, for new tabs")


def changes_a_file(v, home):
    """A file that a command changed is read again when you leave the terminal."""
    configure(home)
    shell(home)
    proj = make(home)
    # The side bar watches the folders that it shows, and this one it does not.
    with start(v, home, [proj / "b.txt"], "b.txt", fresh=True) as app:
        app.wait("menus filled")
        v.key(CTRL, "grave")
        app.wait("terminal started")
        sleep(0.5)
        type_text(v, f"echo from the shell > {proj / 'b.txt'}\n")
        wait_for(lambda: (proj / "b.txt").read_text() == "from the shell\n", "not written")
        v.key(CTRL, "1")
        app.wait("message Reloaded b.txt from disk.")
        sleep(0.3)
        assert app.clipboard() == b"from the shell\n", app.clipboard()
    print("changes_a_file: the tab has the new text")


def new_tab(v, home):
    """A new tab has the page of text files, near white in Mariana, until it becomes code."""
    configure(home)
    (home / "a.py").write_text("x = 1\n")
    (home / "n.txt").write_text("words\n")

    def page():
        data = v.pixels((420, 300, 200, 60))
        pixels = [data[i:i + 3][::-1] for i in range(0, len(data), 4)]
        return tuple(max(set(pixels), key=pixels.count))

    paper, code = (0xFC, 0xFD, 0xFD), (0x30, 0x38, 0x41)
    with start(v, home, [home / "a.py", home / "n.txt"], "n.txt", fresh=True) as app:
        app.wait("minimap group=0 n.txt at")
        wait_for(lambda: page() == paper, page)
        v.key(ALT, "1")
        wait_for(lambda: page() == code, page)
        v.key(CTRL, "n")
        wait_for(lambda: page() == paper, page)
        type_text(v, "kept text")
        command(v, "syntax python")
        wait_for(lambda: page() == code, page)
        command(v, "syntax plain text")
        wait_for(lambda: page() == paper, page)
        sleep(1.2)
        v.key(CTRL, "q")
        app.process.wait(timeout=10)
    with start(v, home, title="untitled") as app:  # The start brings it back.
        wait_for(lambda: page() == paper, page)
        v.key(CTRL, "a")
        v.key("BackSpace")
    print("new_tab: the page of text, also after a restart; code's once it is code")


def ghosts(app):
    return re.findall(r"terminal suggests \[(.*)\]\n", app.text())


def ghost(app, text):
    """Waits until this is what is suggested; empty for nothing."""
    wait_for(lambda: (ghosts(app) or [""])[-1] == text, lambda: f"suggested {ghosts(app)[-4:]}, not {text!r}")


def suggest(v, home, sh="bash"):
    """The rest of an earlier command shows after the cursor, first of those from this folder, and Right types it."""
    configure(home)
    proj = make(home)
    v.env["SHELL"] = f"/bin/{sh}"
    if sh == "bash":
        shell(home)
        (home / ".bash_history").write_text("echo from the shell\ncd nowhere\n")
    else:
        # As with oh-my-zsh: a prompt with colours and a sign that is not ASCII, and something at the right.
        (home / ".zshrc").write_text("PROMPT='%F{cyan}\u2601  %c%f $ '; RPROMPT='%F{red}right%f'; HISTFILE=~/.zsh_history; HISTSIZE=50; SAVEHIST=50; bindkey -e\n")
        (home / ".zsh_history").write_text(": 1700000000:0;echo from the shell\n: 1700000001:0;cd nowhere\n")
    own = home / ".local/state/stc/terminal-commands"
    with start(v, home, [proj, proj / "b.txt"], "b.txt", fresh=True) as app:
        v.key(CTRL, "grave")
        app.wait("terminal started")
        sleep(0.6)
        assert run_line(v, home, "echo one") == "one"
        app.wait(f"terminal command echo one > {home}/out in {proj}\n")
        assert run_line(v, home, "echo two words") == "two words"
        app.wait("terminal command echo two words")
        type_text(v, "ec")
        ghost(app, f"ho two words > {home}/out")
        type_text(v, "ho o")
        ghost(app, f"ne > {home}/out")
        (home / "out").unlink()
        v.key("Right")
        ghost(app, "")
        v.key("Return")
        wait_for(lambda: (home / "out").exists() and (home / "out").read_text() == "one\n", "Right did not type the rest")
        sleep(0.3)
        # A word at a time, and the shell's history is known too. In the middle of a line nothing is suggested.
        type_text(v, "echo f")
        ghost(app, "rom the shell")
        v.key(CTRL, "Right")
        ghost(app, " the shell")
        v.key(CTRL, "Right")
        ghost(app, " shell")
        v.key("Left")
        ghost(app, "")
        v.key("End")
        ghost(app, " shell")
        v.key(CTRL, "c")
        ghost(app, "")
        # Not a folder that is not there.
        type_text(v, "cd ")
        sleep(0.3)
        ghost(app, "")
        type_text(v, "sub\n")
        app.wait(f"terminal command cd sub in {proj}\n")
        app.wait("terminal name sub")
        type_text(v, "cd ")
        sleep(0.3)
        ghost(app, "")
        type_text(v, "..\n")
        app.wait("terminal command cd .. in")
        # What is typed into a program is not a command, nor is a private line. The shell's own keys count.
        type_text(v, "cat\n")
        app.wait("· cat")
        type_text(v, "echo typed into cat\n")
        v.key(CTRL, "d")
        app.wait("terminal name proj\n", count=2)
        type_text(v, " echo private\n")
        sleep(0.4)  # The shell is ready for the next.
        type_text(v, "read -s word\n")
        sleep(0.3)
        type_text(v, "hidden secret\n")
        sleep(0.3)
        type_text(v, "echo kez")
        v.key("BackSpace")
        type_text(v, "y\n")
        app.wait("terminal command echo key in")
        # After the screen is cleared the line is found again.
        type_text(v, "echo k")
        ghost(app, "ey")
        v.key(CTRL, "l")
        sleep(0.3)
        type_text(v, "e")
        ghost(app, "y")
        v.key(CTRL, "c")
        sleep(0.2)
        # Typed ahead, while the shell is busy.
        type_text(v, "sleep 1\necho ah")
        sleep(1.6)
        type_text(v, "ead\n")
        sleep(0.4)
        type_text(v, "echo last\n")
        app.wait("terminal command echo last in")
        kept = [line.split("\t")[2] for line in own.read_text().splitlines()]
        assert kept[3:] == ["cd sub", "cd ..", "cat", "read -s word", "echo key", "sleep 1", "echo ahead", "echo last"], kept
        assert oct(own.stat().st_mode & 0o777) == "0o600"
        assert "GTK-CRITICAL" not in app.text() and "Gtk-CRITICAL" not in app.text(), app.text()[-1500:]
    # Remembered after a restart, and forgotten on request.
    with start(v, home, [proj, proj / "b.txt"], "b.txt") as app:
        app.wait("terminal started")  # It was open when STC closed.
        sleep(0.6)
        to_terminal(v)
        type_text(v, "echo k")
        ghost(app, "ey")
        command(v, "forget remembered")
        app.wait("confirm Forget the commands")
        sleep(0.3)
        v.key("Return")  # Cancel, unless one chooses otherwise.
        sleep(0.3)
        assert own.exists()
        command(v, "forget remembered")
        app.wait("confirm Forget the commands", count=2)
        sleep(0.3)
        v.key(ALT, "f")
        app.wait("are forgotten")
        assert not own.exists()
    # Off by its setting: nothing is suggested or kept.
    configure(home, "\n[terminal]\nsuggest_commands=false\n")
    with start(v, home, [proj, proj / "b.txt"], "b.txt") as app:
        app.wait("terminal started")
        sleep(0.6)
        to_terminal(v)
        assert run_line(v, home, "echo quiet") == "quiet"
        type_text(v, "echo ")
        sleep(0.3)
        assert not ghosts(app) and not own.exists() and "terminal commands known" not in app.text()
    print(f"suggest: {sh}: from this folder first, whole or by word, across restarts; not passwords, private lines or input of programs")


def suggest_zsh(v, home):
    if not Path("/bin/zsh").exists():
        print("suggest_zsh: skipped, no zsh")
        return
    suggest(v, home, "zsh")


def select_keys(v, home, sh="bash"):
    """Shift with the arrows, Home and End selects from the cursor; what is selected is copied, or replaced while it is typed."""
    configure(home)
    shell(home)
    if sh == "zsh":
        (home / ".zshrc").write_text("PROMPT='%F{cyan}\u2601  %c%f $ '; RPROMPT='%F{red}right%f'; bindkey -e\n")
    v.env["SHELL"] = f"/bin/{sh}"
    long = "".join(f"word{i:03d}-" for i in range(40))
    (home / "a.txt").write_text("sí日本no " + long)
    log = home / "keys"
    with start(v, home, [home / "a.txt"], "a.txt", fresh=True) as app:
        v.key(CTRL, "grave")
        app.wait("terminal started")
        sleep(0.6)

        def press(*keys, times=1):
            sleep(0.15)  # The shell has moved its cursor.
            for _ in range(times):
                v.key(*keys)

        def has(text):
            seen = lambda: (re.findall(r"terminal selected (.*)\n", app.text()) or [""])[-1]
            wait_for(lambda: seen() == (f"[{text}]" if text else "nothing"), lambda: f"selected {seen()!r}, not {text!r}")

        def runs(text):
            """Enter runs the line, which writes this."""
            log.unlink(missing_ok=True)
            v.key("Home")
            type_text(v, "echo ")
            v.key("End")
            type_text(v, f" > {log}\n")
            wait_for(lambda: log.exists() and log.read_text().endswith("\n"), "the line did not run")
            assert log.read_text() == text + "\n", log.read_text()
            sleep(0.3)

        # Letters, words and the whole line, not further than the command.
        type_text(v, "alpha beta gamma")
        sleep(0.2)
        press(SHIFT, "Left", times=3)
        has("mma")
        v.key(SHIFT, "Right")
        has("ma")
        v.key(CTRL, SHIFT, "Left")
        has("gamma")
        v.key(CTRL, SHIFT, "Left")
        has("beta gamma")
        v.key(SHIFT, "Home")
        has("alpha beta gamma")
        press(SHIFT, "Left", times=2)
        has("alpha beta gamma")
        # Copied as it is, and it is still selected.
        v.key(CTRL, SHIFT, "c")
        sleep(0.2)
        assert selected(v, "clipboard") == b"alpha beta gamma", selected(v, "clipboard")
        v.key(SHIFT, "End")
        has("")
        # Replaced by what is typed, before and after the cursor; deleted; pasted over.
        press(SHIFT, "Left", times=5)
        has("gamma")
        type_text(v, "delta")
        v.key("Home")
        press(CTRL, SHIFT, "Right")
        has("alpha")
        type_text(v, "omega")
        press(SHIFT, "End")
        has(" beta delta")
        v.key("BackSpace")
        press(SHIFT, "Home")
        has("omega")
        v.key(CTRL, SHIFT, "v")
        sleep(0.2)
        runs("alpha beta gamma")
        # Left and Right go to an end of it, and Escape leaves it.
        type_text(v, "one two")
        press(SHIFT, "Left", times=3)
        has("two")
        v.key("Left")
        type_text(v, "x")
        press(SHIFT, "End")
        has("two")
        v.key("Right")
        type_text(v, "y")
        press(SHIFT, "Left", times=2)
        has("oy")
        v.key("Escape")
        has("")
        type_text(v, "z")
        runs("one xtwoyz")
        # Letters of two cells and of several bytes, and a line that is longer than a row.
        v.key(CTRL, "1")
        v.key(CTRL, "a")
        v.key(CTRL, "c")
        to_terminal(v)
        v.key(CTRL, SHIFT, "v")
        sleep(0.4)
        v.key(SHIFT, "Home")
        sleep(0.2)
        v.key(CTRL, SHIFT, "c")
        sleep(0.2)
        assert selected(v, "clipboard").decode() == "sí日本no " + long, selected(v, "clipboard")
        v.key("Left")
        press(SHIFT, "Right", times=4)
        has("sí日本")
        v.key("Delete")
        v.key("End")
        press(SHIFT, "Left", times=300)
        v.key("BackSpace")
        sleep(0.3)
        runs("no " + long[:20])
        # Above the command is what was printed: it is copied, and typing goes on in the command.
        type_text(v, "seq 3\n")
        sleep(0.4)
        type_text(v, "ab")
        sleep(0.2)
        v.key(SHIFT, "Up")
        v.key(SHIFT, "Home")
        sleep(0.2)
        v.key(CTRL, SHIFT, "c")
        sleep(0.2)
        assert selected(v, "clipboard").decode().startswith("3\n"), selected(v, "clipboard")
        type_text(v, "c")
        has("")
        runs("abc")
        # A selection of the mouse is not one of the keys: Backspace deletes one letter.
        type_text(v, "abcdef")
        press(SHIFT, "Left", times=2)
        has("ef")
        v.click(300, geometry(v, "a.txt")[1] - 80)
        sleep(0.2)
        v.key("BackSpace")
        runs("abcde")
        # Programs that take each key have these too.
        (home / "raw.py").write_text("import os, tty, sys\ntty.setraw(0)\nprint('ready', flush=True)\nopen('got', 'wb').write(os.read(0, 20))\n")
        type_text(v, "python3 raw.py\n")
        app.wait("· python3")
        sleep(0.5)
        v.key(SHIFT, "Left")
        wait_for(lambda: (home / "got").exists() and (home / "got").read_bytes() == b"\x1b[1;2D", "a program did not get Shift+Left")
        assert "CRITICAL" not in app.text(), app.text()[-1500:]
    print(f"select_keys: {sh}: by letters, words and rows; copied, replaced, deleted, pasted over; programs get the keys")


def select_keys_zsh(v, home):
    if not Path("/bin/zsh").exists():
        print("select_keys_zsh: skipped, no zsh")
        return
    select_keys(v, home, "zsh")


def middle_click(v, home):
    """A middle click pastes what is selected in the file, shows that line and takes the keyboard to the terminal."""
    configure(home)
    shell(home)
    (home / "a.txt").write_text("echo pasted\nrest\n")
    with start(v, home, [home / "a.txt"], "a.txt", fresh=True) as app:
        v.key(CTRL, "grave")
        app.wait("terminal started")
        assert run_line(v, home, "echo ready") == "ready"
        type_text(v, "seq 80\n")
        sleep(0.4)
        v.key(CTRL, "1")
        v.key(SHIFT, "End")
        sleep(0.2)
        x, y = 500, geometry(v, "a.txt")[1] - 80
        for _ in range(5):
            v.click(x, y, 4)  # Up in what was printed.
        sleep(0.2)
        v.click(x, y, 2)
        sleep(0.3)
        out = home / "out"
        out.unlink()
        type_text(v, f" > {out}\n")
        wait_for(lambda: out.exists() and out.read_text() == "pasted\n", "the keyboard did not go to the terminal")
        assert "edit us=" not in app.text(), "the file was changed"
    print("middle_click: pastes at the prompt, and the keyboard goes there")


def move_tabs(v, home):
    """A terminal's tab is dragged to another place, in the bar and in the column, and the order is kept."""
    configure(home)
    shell(home)
    for name in ("one", "second-folder", "three"):
        (home / name).mkdir()
    (home / "a.txt").write_text("text\n")

    def places(text):
        return [tuple(map(int, p)) for p in re.findall(r"terminal tab at x=(\d+) y=(\d+)", text)]

    def hold(x, y):
        v.move(x, y)
        display.button(v.d, 1, 1, 0)
        display.sync(v.d, 0)
        sleep(0.1)

    def go(x0, y0, x1, y1, steps=12):
        for i in range(1, steps + 1):
            v.move(x0 + (x1 - x0) * i // steps, y0 + (y1 - y0) * i // steps)
            sleep(0.02)

    def release():
        display.button(v.d, 1, 0, 0)
        display.sync(v.d, 0)
        sleep(0.2)

    def moves(app):
        return re.findall(r"terminal moved from=(\d) to=(\d)", app.text())

    with start(v, home, [home / "a.txt"], "a.txt", fresh=True) as app:
        v.key(CTRL, "grave")
        app.wait("terminal started")
        for i, name in enumerate(("one", "second-folder", "three")):
            if i:
                command(v, "new terminal")
                app.wait("terminal started", count=i + 1)
            sleep(0.4)
            type_text(v, f"cd {home}/{name}\n")
            app.wait(f"terminal name {name}\n")
        sleep(0.4)
        seen = places(app.text())  # The first one stays where it is, and the others come after it.
        (x1, y), (x2, _), (x3, _) = min(seen), *sorted(set(seen[-4:]))[-2:]
        # The last one to the front, past both: one by one, and never back.
        hold(x3, y)
        go(x3, y, x1, y)
        release()
        assert moves(app) == [("2", "1"), ("1", "0")], moves(app)
        assert run_line(v, home, "pwd") == str(home / "three")  # It is in front, with the keyboard.
        # A click that trembles does not move it, and a short one shows nothing.
        sleep(0.3)
        held, plain = app.text().count("terminal tab held"), v.pixels((x1 - 8, y - 9, 4, 18))
        v.click(x1, y)
        sleep(0.3)
        assert app.text().count("terminal tab held") == held
        hold(x1, y)
        v.move(x1 + 3, y)
        # Held, it lights up, until it is let go.
        app.wait("terminal tab held", count=held + 1)
        wait_for(lambda: v.pixels((x1 - 8, y - 9, 4, 18)) != plain, "a tab that is held looks as before")
        release()
        v.move(x1, y - 200)
        wait_for(lambda: v.pixels((x1 - 8, y - 9, 4, 18)) == plain, "the tab stays lit")
        assert len(moves(app)) == 2
        # Far beyond the end at once: it is the last.
        hold(x1, y)
        v.move(x1 + 20, y)
        v.move(780, y)
        v.move(781, y)
        release()
        assert moves(app)[-1][1] == "2", moves(app)
        hold(x1, y)
        go(x1, y, x2 + 90, y)
        release()
        assert moves(app)[-1] == ("0", "1"), moves(app)  # second-folder, one, three
        # In the column as well.
        command(v, "stack tabs vertically")
        app.wait("terminal tabs vertical")
        sleep(0.4)
        column = places(app.text().split("terminal tabs vertical")[-1])
        x, top, low = column[-1][0], min(p[1] for p in column), max(p[1] for p in column)
        hold(x, low)
        go(x, low, x, top - 6)
        release()
        assert moves(app)[-2:] == [("2", "1"), ("1", "0")], moves(app)  # three, second-folder, one
        assert run_line(v, home, "pwd") == str(home / "three")
        # Closing counts from the new places: the one after it comes to the front.
        sleep(0.2)
        v.key(CTRL, "d")
        app.wait("terminal closed count=2")
        sleep(0.3)
        assert run_line(v, home, "pwd") == str(home / "second-folder")
        sleep(1.5)
        v.key(CTRL, "1")  # There Ctrl+Q is not for the shell.
        v.key(CTRL, "q")
        app.process.wait(timeout=10)
    kept = (home / ".local/state/stc/session.ini").read_text()
    order = [Path(p).name for p in re.findall(r"=(.*)", kept) for p in p.split(";") if Path(p).name in ("one", "second-folder", "three")]
    assert order[:2] == ["second-folder", "one"], kept
    print("move_tabs: in the bar and in the column, one place after the other; the order is kept")


def button(v, home):
    """The button beside the gear shows and hides the terminal, which stays beside the side bar on either side."""
    configure(home)
    shell(home)
    proj = make(home)

    def colour(x, y):
        return tuple(v.pixels((x, y, 1, 1))[:3][::-1])

    with start(v, home, [proj, proj / "b.txt"], "b.txt", fresh=True) as app:
        app.wait("menus filled")
        _, height = geometry(v, "b.txt")
        x, y = int(re.search(r"terminal button at x=(\d+) y=(\d+)", app.text()).group(1)), height - 14
        side = colour(100, height - 200)
        v.click(x, y)
        app.wait("terminal started")
        assert run_line(v, home, "pwd") == str(proj)
        assert colour(100, height - 200) == side, "the terminal is below the side bar"
        assert colour(700, height - 60) != side
        # Hidden from the text too, and the shell goes on.
        v.key(CTRL, "1")
        v.click(x, y)
        app.wait("panel hidden")
        v.click(x, y)
        app.wait("panel shown", count=2)
        assert run_line(v, home, "echo again") == "again"
        assert app.text().count("terminal started") == 1
        command(v, "move side bar to the other")
        app.wait("sidebar side=right")
        sleep(0.4)
        width, _ = geometry(v, "b.txt")
        assert colour(width - 100, height - 200) == side
        assert colour(100, height - 60) != side
    print("button: shows and hides the terminal, which never goes below the side bar")


def stacked(v, home):
    """The tabs go to a column at the left and back, from the menu of the bar; a tab's menu makes another like it."""
    configure(home)
    shell(home)
    proj = make(home)
    ini = home / ".config/stc/settings-user.ini"
    with start(v, home, [proj, proj / "sub/a.py"], "a.py", fresh=True) as app:
        app.wait("menus filled")
        command(v, "open terminal here")
        app.wait("terminal started")
        app.wait("terminal name sub")
        top = int(re.findall(r"terminal tab at x=\d+ y=(\d+)", app.text())[-1])

        def tab():
            x, y = map(int, re.findall(r"terminal tab at x=(\d+) y=(\d+)", app.text())[-1])
            return x, y

        # On the tab: Duplicate, Close Terminal, and the way the tabs are placed.
        x, _ = tab()
        v.click(x, top, 3)
        app.wait("terminal menu bar=1 tab=1")
        sleep(0.2)
        v.key("Down")
        v.key("Return")
        app.wait("terminal started", count=2)
        assert run_line(v, home, "pwd") == str(proj / "sub")
        # Beside the tabs, where the menu is about none of them.
        width, _ = geometry(v, "a.py")
        v.click(width - 120, top, 3)
        app.wait("terminal menu bar=1 tab=0")
        sleep(0.2)
        v.key("Up")
        v.key("Return")
        app.wait("terminal tabs vertical")
        assert "[terminal]\nvertical_tabs=true\n" in ini.read_text(), ini.read_text()
        sleep(0.5)
        first, second = [tuple(map(int, t)) for t in re.findall(r"terminal tab at x=(\d+) y=(\d+)", app.text())[-2:]]
        assert first[0] == second[0] and abs(first[1] - second[1]) > 20, (first, second)
        # The keys still go to a terminal, and a click chooses another.
        assert run_line(v, home, "echo there") == "there"
        v.click(*min(first, second, key=lambda t: t[1]))
        assert run_line(v, home, "echo first") == "first"
        if len(sys.argv) > 2:
            v.shot(sys.argv[2])
        v.key(CTRL, "d")
        app.wait("terminal closed count=1")
        v.key(CTRL, "1")
        v.key(CTRL, "q")
        assert app.process.wait(timeout=10) == 0
    with start(v, home, [proj / "b.txt"], "b.txt", name="again", fresh=True) as app:
        v.key(CTRL, "grave")
        app.wait("terminal tabs vertical")
        app.wait("terminal started")
        command(v, "stack tabs vertically")
        app.wait("terminal tabs horizontal")
        to_terminal(v)
        assert run_line(v, home, "echo back") == "back"
        assert "CRITICAL" not in app.text(), app.text()[-1500:]
    print("stacked: a column and back, remembered; Duplicate and New Terminal from the bar")


def tab_menu(v, app, downs):
    """Runs an entry of the menu of the tab placed last."""
    app.wait("terminal tab at x=")
    x, y = map(int, re.findall(r"terminal tab at x=(\d+) y=(\d+)", app.text())[-1])
    count = app.text().count("terminal menu bar=1 tab=1")
    v.click(x, y, 3)
    app.wait("terminal menu bar=1 tab=1", count=count + 1)
    sleep(0.2)
    for _ in range(downs):
        v.key("Down")
    v.key("Return")


def names(v, home):
    """A tab's menu gives it a name that stays, and closes all of them, after asking about what runs."""
    configure(home)
    shell(home)
    proj = make(home)
    with start(v, home, [proj, proj / "b.txt"], "b.txt", fresh=True) as app:
        app.wait("menus filled")
        v.key(CTRL, "grave")
        app.wait("terminal name proj")
        app.wait("terminal started")
        tab_menu(v, app, 2)
        app.wait("prompt Change Name")
        sleep(0.3)
        type_text(v, " tests \n")
        app.wait("terminal name tests")
        sleep(0.3)
        type_text(v, "cd sub\n")
        assert run_line(v, home, "pwd") == str(proj / "sub")
        sleep(0.6)
        assert app.text().rstrip().count("terminal name") == 2, app.text()[-1500:]
        # Emptied, it follows the folder again. Accepted as it is, it goes on doing so.
        for count, typed in enumerate(["\b\n", "\n"]):
            tab_menu(v, app, 2)
            app.wait("prompt Change Name", count=count + 2)
            sleep(0.3)
            if typed[0] == "\b":
                v.key("BackSpace")
            v.key("Return")
            app.wait("terminal name sub")
            sleep(0.3)
        type_text(v, "cd ..\n")
        app.wait("terminal name proj", count=2)
        # All of them, once a program is no reason to stay.
        tab_menu(v, app, 1)
        app.wait("terminal started", count=2)
        type_text(v, "sleep 60\n")
        app.wait("· sleep")
        pids = re.findall(r"terminal started pid=(\d+)", app.text())
        tab_menu(v, app, 4)
        app.wait("confirm Close all terminals?")
        sleep(0.3)
        v.key("Escape")
        sleep(0.4)
        assert all(Path(f"/proc/{pid}").exists() for pid in pids)
        tab_menu(v, app, 4)
        app.wait("confirm Close all terminals?", count=2)
        sleep(0.3)
        v.key(ALT, "a")
        app.wait("terminal closed count=0 all=2")
        app.wait("panel hidden")
        wait_for(lambda: not any(Path(f"/proc/{pid}").exists() for pid in pids), "a shell still runs")
        type_text(v, "yy")
        app.wait("edit us=")
        command(v, "terminal close all tabs")
        app.wait("message No terminal is open.")
        assert "CRITICAL" not in app.text(), app.text()[-1500:]
    print("names: given, kept in another folder, taken back; Close All Tabs asks once")


def beside(v, home):
    """The messages share the panel with a terminal, half each, and have all of it without one."""
    configure(home)
    shell(home)
    proj = make(home)

    def place(share, at_right):
        def there():
            found = re.findall(r"messages at x=(\d+) width=(\d+) of (\d+)", app.text())
            if not found:
                return False
            x, width, whole = map(int, found[-1])
            return abs(width - whole * share) < 12 and (x > whole * 0.4) == at_right
        wait_for(there, lambda: str(re.findall(r"messages at.*", app.text())[-3:]))

    with start(v, home, [proj, proj / "b.txt"], "b.txt", fresh=True) as app:
        app.wait("menus filled")
        command(v, "show messages")
        place(1, False)
        # A terminal opened after them goes to their left.
        v.key(CTRL, "grave")
        app.wait("terminal started")
        place(0.5, True)
        assert run_line(v, home, "echo left") == "left"
        columns = int(run_line(v, home, "tput cols"))
        # Without the messages it has the whole panel, and keeps the keyboard.
        width, _ = geometry(v, "b.txt")
        v.click(width - 16, int(re.findall(r"terminal tab at x=\d+ y=(\d+)", app.text())[-1]))
        app.wait("panel hidden")
        assert int(run_line(v, home, "tput cols")) > columns * 1.8
        command(v, "show messages")
        place(0.5, True)
        to_terminal(v)
        assert abs(int(run_line(v, home, "tput cols")) - columns) < 2
        if len(sys.argv) > 2:
            v.shot(sys.argv[2])
        # The terminal hidden or closed, they have it all.
        v.key(CTRL, "t")
        app.wait("panel hidden", count=2)
        place(1, False)
        v.key(CTRL, "t")
        place(0.5, True)
        v.key(CTRL, "d")
        app.wait("terminal closed count=0")
        place(1, False)
        # Escape in the text hides them, and a terminal alone does not bring them back.
        v.key(CTRL, "1")
        v.key("Escape")
        app.wait("panel hidden", count=4)
        v.key(CTRL, "t")
        app.wait("terminal started", count=2)
        assert int(run_line(v, home, "tput cols")) > columns * 1.8
        assert "CRITICAL" not in app.text(), app.text()[-1500:]
    print("beside: messages at the right half of a terminal, in either order, and all of it without one")


def sizes(v, home):
    """The height of the panel and its division come back at the next start, and stay while its parts go and come."""
    from window import drag
    configure(home)
    shell(home)
    proj = make(home)

    def last(app):
        return tuple(map(int, re.findall(r"panel height=(\d+) split=(\d+) of (\d+)", app.text())[-1]))

    def near(app, height, share):
        def there():
            if "panel height=" not in app.text():
                return False
            high, at, width = last(app)
            return abs(high - height) < 2 and abs(at / width - share) < 0.01
        wait_for(there, lambda: f"{re.findall('panel height.*', app.text())[-4:]}, not {height} and {share}")

    def quits(app):
        v.key(CTRL, "1")
        v.key(CTRL, "q")
        assert app.process.wait(timeout=10) == 0
        assert "CRITICAL" not in app.text(), app.text()[-1500:]

    with start(v, home, [proj, proj / "b.txt"], "b.txt") as app:
        app.wait("menus filled")
        v.key(CTRL, "t")
        app.wait("terminal started")
        app.wait("panel height=")
        sleep(0.3)
        width, height = geometry(v, "b.txt")
        first = last(app)[0]
        top = int(re.findall(r"terminal tab at x=\d+ y=(\d+)", app.text())[-1]) - 17
        drag(v, 600, top, 600, top - 90)
        high = last(app)[0]
        assert 80 < high - first < 100, (first, high)
        command(v, "show messages")
        near(app, high, 0.5)
        left, at = width - last(app)[2], last(app)[1]
        drag(v, left + at, height - 100, left + at + 100, height - 100)
        share = last(app)[1] / last(app)[2]
        assert share > 0.6, last(app)
        # Hidden and shown again, also after the side bar gave its place.
        command(v, "show messages")
        command(v, "toggle side bar")
        sleep(0.4)
        command(v, "show messages")
        wait_for(lambda: last(app)[2] > width - 10, "the panel is not wider")
        near(app, high, share)
        command(v, "toggle side bar")
        sleep(0.4)
        near(app, high, share)
        quits(app)
    with start(v, home, [proj / "b.txt"], "b.txt", name="again") as app:
        app.wait("terminal started")
        near(app, high, share)
        places = re.findall(r"messages at x=(\d+) width=\d+ of (\d+)", app.text())
        assert abs(int(places[-1][0]) / int(places[-1][1]) - share) < 0.01, places
        type_text(v, "yy")  # The keyboard is in the text.
        assert app.clipboard().startswith(b"yy"), app.clipboard()
        v.key(CTRL, "z")
        command(v, "show messages")
        sleep(0.3)
        quits(app)
    # Only the terminal was left open. The rest is kept for when they are asked for.
    with start(v, home, [proj / "b.txt"], "b.txt", name="third") as app:
        app.wait("terminal started")
        sleep(0.5)
        assert "messages at" not in app.text()
        command(v, "show messages")
        near(app, high, share)
        command(v, "terminal close all tabs")
        app.wait("terminal closed count=0")
        command(v, "show messages")
        app.wait("panel hidden", count=2)
        quits(app)
    # The first panel of a session has that height too, whatever is in it.
    with start(v, home, [proj / "b.txt"], "b.txt", name="fourth") as app:
        app.wait("start guard cleared")
        command(v, "show messages")
        app.wait("messages at x=0")
        sleep(0.3)
        _, height = geometry(v, "b.txt")
        assert "panel height=" not in app.text(), "it was " + str(high) + ", " + str(last(app))
        quits(app)
    print("sizes: the height, and the division with the messages, after a restart, a hidden part and a wider window")


FULL = """import os, signal, sys
def draw(*_):
    wide, high = os.get_terminal_size()
    bar = "\\x1b[48;2;220;30;30m" + " " * wide + "\\x1b[0m"
    rows = [f"\\x1b[{n};1Hrow {n}\\x1b[K" for n in range(2, high)]
    sys.stdout.write(f"\\x1b[1;1H{bar}" + "".join(rows) + f"\\x1b[{high};1H{bar}")
    sys.stdout.flush()
signal.signal(signal.SIGWINCH, draw)
sys.stdout.write("\\x1b[?1049h\\x1b[?25l")
draw()
while True:
    signal.pause()
"""


def steady(v, home):
    """A full-screen program keeps its place while the terminal gets lower: its last line stays, and its first does not blink."""
    configure(home)
    shell(home)
    proj = make(home)
    (home / "full.py").write_text(FULL)
    with start(v, home, [proj, proj / "b.txt"], "b.txt", fresh=True) as app:
        app.wait("menus filled")
        v.key(CTRL, "t")
        app.wait("terminal started")
        sleep(0.3)
        width, height = geometry(v, "b.txt")

        def bars():
            """Where the first pixel rows of the red bars are, by a column in the middle of the terminal."""
            p = v.pixels((width - 200, 0, 1, height))
            red = [p[4 * y + 2] > 180 and p[4 * y + 1] < 80 for y in range(height)]
            return [y for y in range(1, height) if red[y] and not red[y - 1]]

        type_text(v, f"python3 {home}/full.py\n")
        wait_for(lambda: len(bars()) == 2, lambda: f"bars at {bars()}")
        sleep(0.3)
        last = bars()[-1]
        top = int(re.findall(r"terminal tab at x=\d+ y=(\d+)", app.text())[-1]) - 17
        v.move(600, top)
        display.button(v.d, 1, 1, 0)
        seen = []
        for y in range(top, top + 90, 2):
            v.move(600, y)
            sleep(0.025)
            seen.append(bars())
        display.button(v.d, 1, 0, 0)
        display.sync(v.d, 0)
        assert all(s and s[-1] == last for s in seen), (last, seen)
        # A slow computer may show a frame before the program has drawn.
        assert sum(len(s) < 2 for s in seen) <= 2, seen
        sleep(0.3)
        assert len(bars()) == 2 and bars()[-1] == last, (last, bars())
    print("steady: a full-screen program does not jump while the terminal is resized")


def late_size(v, home):
    """The window changes its size while the terminal comes back, as when a maximized one gets its place late."""
    from display import resize, sync, wait_window
    configure(home)
    shell(home)
    proj = make(home)
    with start(v, home, [proj, proj / "b.txt"], "b.txt") as app:
        app.wait("menus filled")
        v.key(CTRL, "t")
        app.wait("terminal started")
        app.wait("panel height=")
        sleep(0.3)
        command(v, "show messages")
        sleep(0.4)
        first = re.findall(r"panel height=(\d+)", app.text())[-1]
        v.key(CTRL, "1")
        v.key(CTRL, "q")
        assert app.process.wait(timeout=10) == 0
    session = home / ".local/state/stc/session.ini"
    for turn in range(3):
        with start(v, home, [proj / "b.txt"], "b.txt", name=f"late{turn}") as app:
            window, high = wait_window(v, "b.txt"), 0
            for _ in range(400):
                high = (high + 7) % 120
                resize(v.d, window, 800, 480 + high)
                sync(v.d, 0)
                if "messages at" in app.text():
                    break
                sleep(0.004)
            resize(v.d, window, 800, 600)
            sync(v.d, 0)
            app.wait("messages at")
            sleep(0.6)
            v.key(CTRL, "1")
            v.key(CTRL, "q")
            assert app.process.wait(timeout=10) == 0
            assert "CRITICAL" not in app.text(), app.text()[-1500:]
        kept = re.findall(r"^panel_height=(\d+)", session.read_text(), re.M)
        assert kept == [first], f"{kept}, not {first}: {re.findall('panel height.*', app.text())}"
        assert "messages_at" not in session.read_text(), re.findall("panel height.*", app.text())
    print("late_size: the panel keeps its height and division when the window gets its size after it")


def first_frame(v, home):
    """The room of the terminal is there from the first frame on, so the text does not move when it comes."""
    configure(home)
    shell(home)
    proj = make(home)

    def drawn(app):
        return re.findall(r"^panel drawn height=(\d+) of (\d+)", app.text(), re.M)

    def quits(app):
        v.key(CTRL, "1")
        v.key(CTRL, "q")
        assert app.process.wait(timeout=10) == 0
        assert "CRITICAL" not in app.text(), app.text()[-1500:]

    with start(v, home, [proj, proj / "b.txt"], "b.txt") as app:
        app.wait("menus filled")
        v.key(CTRL, "t")
        app.wait("terminal started")
        app.wait("panel height=")
        sleep(0.3)
        height = re.findall(r"panel height=(\d+)", app.text())[-1]
        quits(app)
    for with_messages in (False, True):
        with start(v, home, [proj / "b.txt"], "b.txt", name=f"back{with_messages}") as app:
            app.wait("terminal started")
            sleep(0.5)
            assert len(drawn(app)) == 1 and drawn(app)[0][0] == height, (height, drawn(app))
            assert set(re.findall(r"panel height=(\d+)", app.text())) <= {height}, re.findall("panel height.*", app.text())
            assert app.text().index("panel drawn") < app.text().index("terminals back"), "the terminal came first"
            type_text(v, "yy")  # The keyboard is in the text.
            assert app.clipboard().startswith(b"yy"), app.clipboard()
            v.key(CTRL, "z")
            if with_messages:
                app.wait("messages at")
            else:
                command(v, "show messages")
                sleep(0.4)
            quits(app)
    session = (home / ".local/state/stc/session.ini").read_text()
    assert f"\npanel_height={height}\n" in session, session
    # Hidden before they come, they stay so until they are asked for.
    with start(v, home, [proj / "b.txt"], "b.txt", name="hidden") as app:
        app.wait("terminal started")
        command(v, "show terminal")
        sleep(0.3)
        quits(app)
    with start(v, home, [proj / "b.txt"], "b.txt", name="stays") as app:
        app.wait("menus filled")
        sleep(0.5)
        assert "panel drawn" not in app.text() and "terminals back" not in app.text(), app.text()[-1500:]
        v.key(CTRL, "t")
        app.wait("terminal started")
        sleep(0.3)
        assert drawn(app)[-1][0] == height, (height, drawn(app))
        quits(app)
    print("first_frame: the panel, with and without messages, is as high as it stays")


def messages(v, home):
    """The panel lists what was said at the bottom and what the tools did."""
    configure(home)
    (home / "a.txt").write_text("words\n")
    with start(v, home, [home / "a.txt"], "a.txt", fresh=True) as app:
        app.wait("menus filled")
        command(v, "file copy path")
        app.wait("message Copied")
        command(v, "show messages")
        app.wait("messages lines=")
        # The keyboard stays in the text; what comes later is added, and said twice it is one line.
        type_text(v, "zz")
        app.wait("edit us=")
        command(v, "reopen closed")
        command(v, "reopen closed")
        app.wait("message No recently closed files.", count=2)
        sleep(0.4)
        lines = int(re.findall(r"messages lines=(\d+)", app.text())[-1])
        assert lines == len(set(re.findall(r"note.*", app.text()))), app.text()[-1500:]
        v.key("Escape")
        app.wait("panel hidden")
        # A click on a message opens it.
        command(v, "reopen closed")
        app.wait("message No recently closed files.", count=3)
        _, height = geometry(v, "a.txt")
        v.click(int(re.findall(r"said at x=(\d+)", app.text())[-1]) + 12, height - 14)
        app.wait("panel shown", count=2)
    print("messages: listed, added to, joined when repeated, opened by a click on one")


def run():
    tests = [folders, keys, closing, flood, build, counts, changes_a_file, new_tab, suggest, suggest_zsh, select_keys, select_keys_zsh, middle_click, move_tabs, button, stacked, names, beside, sizes, steady, late_size, first_frame, messages]
    wanted = sys.argv[1:]
    for test in tests:
        if wanted and test.__name__ not in wanted:
            continue
        with desktop() as (v, home):
            v.env.update(STC_TRACE="1", SHELL="/bin/bash")
            test(v, home)
    print("Terminal tests passed")


if __name__ == "__main__":
    run()
