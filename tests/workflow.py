"""Milestone 2 workflows: crash recovery, hot exit, sessions, tabs, search and settings.

The exit test is kill_during_save: STC is killed with SIGKILL at several points
of a 100 MiB save. Each time the file must hold exactly the old or the new
bytes, and the next launch must recover the unsaved text.
"""

import hashlib
import os
import re
import shutil
import signal
import subprocess as sp
import sys
from contextlib import contextmanager
from pathlib import Path

from editor import APP, CTRL, clock, desktop, selected, sleep, wait_for

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "bench"))
from display import wait_window  # noqa: E402

SHIFT = "Shift_L"
ALT = "Alt_L"
SHIFTED = {
    "~": "asciitilde",
    "<": "comma",
    ">": "period",
    "*": "asterisk",
    "(": "parenleft",
    ")": "parenright",
    ":": "colon",
    "_": "underscore",
    "#": "numbersign",
    '"': "quotedbl",
    "+": "plus",
    "$": "dollar",
    "%": "percent",
    "&": "ampersand",
}
PLAIN = {" ": "space", "/": "slash", "-": "minus", "=": "equal", ".": "period", ",": "comma", "\n": "Return", "[": "bracketleft", "]": "bracketright"}


def type_text(v, text):
    for ch in text:
        if ch in SHIFTED:
            v.key(SHIFT, SHIFTED[ch])
        elif ch in PLAIN:
            v.key(PLAIN[ch])
        elif ch.isupper():
            v.key(SHIFT, ch.lower())
        else:
            v.key(ch)
    sleep(0.05)


def digest(path):
    with path.open("rb") as f:
        return hashlib.file_digest(f, "sha256").hexdigest()


class App:
    """One STC process with its trace, started with or without files."""

    def __init__(self, v, home, log):
        self.v, self.home, self.log = v, home, log

    def text(self):
        return self.log.read_text()

    def saves(self):
        return self.text().count("saved bytes=")

    def wait(self, needle, timeout=6, count=1):
        wait_for(
            lambda: self.text().count(needle) >= count,
            lambda: f"no {needle!r} in:\n{self.text()[-3000:]}",
            timeout,
        )

    def settle(self, timeout=10):
        """Waits until it has done what the keys asked for: it takes no processor time for a while."""
        def used():
            return sum(map(int, Path(f"/proc/{self.process.pid}/stat").read_text().rsplit(")", 1)[1].split()[11:13]))

        sleep(0.05)
        end, before = clock() + timeout, used()
        while clock() < end:
            sleep(0.1)
            if (now := used()) == before:
                return
            before = now

    def save(self, chords=((CTRL, "s"),), timeout=20):
        count = self.saves()
        for chord in chords:
            self.v.key(*chord)
        wait_for(lambda: self.saves() > count, "no save:\n" + self.text()[-3000:], timeout)
        sleep(0.05)

    def clipboard(self):
        self.v.key(CTRL, "a")
        self.v.key(CTRL, "c")
        sleep(0.15)
        self.v.key(CTRL, "End")
        for _ in range(20):  # On a busy computer the first copy can take longer to be there.
            try:
                return selected(self.v, "clipboard")
            except sp.CalledProcessError:
                sleep(0.2)
        return selected(self.v, "clipboard")


@contextmanager
def start(v, home, args=(), title="STC", fresh=False, name="trace", app=None):
    state = home / ".local/state/stc"
    if fresh:
        shutil.rmtree(state, ignore_errors=True)
    log = home / name
    with log.open("w") as f:
        begin = clock()
        p = sp.Popen([app or APP, *args], env=v.env, cwd=home, stderr=f)
        try:
            # A restored session titles the window before it is mapped, and
            # focusing an unmapped window is an X error, so wait for a frame.
            # An empty window without a session tells of its font only.
            wait_for(lambda: re.search("^frame |^start guard|^editor font", log.read_text(), re.M), "no first frame", 20)
            wait_window(v, title, timeout=20)
            running = App(v, home, log)
            running.process, running.started = p, begin
            yield running
        finally:
            if p.poll() is None:
                p.terminate()
            p.wait(timeout=10)
    # GTK reports misuse, such as a callback touching a destroyed widget, only here.
    problems = [line for line in log.read_text().splitlines() if "-CRITICAL **" in line]
    assert not problems, "\n".join(problems)


def journals(home):
    return sorted(p.name for p in (home / ".local/state/stc").rglob("*.meta"))


def configure(home, settings="", keymap=""):
    config = home / ".config/stc"
    config.mkdir(parents=True, exist_ok=True)
    (config / "settings-user.ini").write_text("[editor]\n" + settings + ("\n[keys]\n" + keymap if keymap else ""))


def kill_during_save(v, home):
    configure(home)
    big = home / "big.txt"
    line = b"%08d the quick brown fox jumps over the lazy dog, again and again\n"
    original = b"".join(line % i for i in range(1_650_000))
    assert len(original) > 100 * 1024 * 1024
    old = hashlib.sha256(original).hexdigest()
    edited = original + b"TAILEND"
    new = hashlib.sha256(edited).hexdigest()
    outcomes = []
    for delay in (0.0, 0.05, 0.15, 0.3, 0.5, 0.8, 1.2, 2.0):
        if not big.exists() or digest(big) != old:
            big.write_bytes(original)
        with start(v, home, [big], "big.txt", fresh=True) as app:
            app.wait("frame ", 20)
            v.key(CTRL, "End")
            type_text(v, "TAIL")
            # Wait for the first checkpoint, as after a pause in typing.
            wait_for(lambda: journals(home), "no journal", 15)
            sleep(0.3)
            type_text(v, "END")  # These records reach the journal with the save.
            v.key(CTRL, "s")
            app.wait("message Saving big.txt")
            sleep(delay)
            app.process.send_signal(signal.SIGKILL)
            app.process.wait()
        on_disk = digest(big)
        assert on_disk in (old, new), f"torn file after kill at {delay}s"
        leftovers = [p.name for p in home.iterdir() if ".stc-" in p.name]
        state = "new" if on_disk == new else "old"
        with start(v, home, [big], "big.txt", name="trace2") as app:
            app.wait("frame ", 20)
            if state == "old":
                app.wait("recovered big.txt conflict=0", 20)
                # Abandoned temporary files are removed after two seconds.
                sleep(2.2)
                app.save()
                assert digest(big) == new, "recovered text was not saved"
            else:
                sleep(0.5)
                assert "conflict=1" not in app.text(), app.text()
            assert not [p for p in home.iterdir() if ".stc-" in p.name]
            sleep(0.3)
            assert not journals(home), journals(home)
        outcomes.append((delay, state, len(leftovers)))
        print(f"kill at {delay:.2f}s: disk={state} leftover_temp={len(leftovers)}", flush=True)
    assert {s for _, s, _ in outcomes} == {"old", "new"}, outcomes
    big.unlink()


def hot_exit_and_session(v, home):
    configure(home)
    names = [f"f{i:02d}.py" for i in range(30)]
    for i, name in enumerate(names):
        (home / name).write_text(f"value_{i:02d} = {i}\n" * 50)
    with start(v, home, [home / n for n in names], fresh=True) as app:
        app.wait("frame ")
        v.key(CTRL, "n")
        sleep(0.2)
        type_text(v, "hot")
        sleep(0.2)
        v.key(CTRL, "q")
        assert app.process.wait(timeout=10) == 0
    assert not app.text().count("dialog "), "hot exit asked a question"
    (home / "f07.py").unlink()
    with start(v, home) as app:
        app.wait("frame ")
        app.wait("session restored=")
        first_ms = (clock() - app.started) * 1000
        line = re.search(r"session restored=(\d+) recovered=(\d+) missing=(\d+) crashed=(\d+)", app.text())
        assert line.groups() == ("1", "0", "1", "0"), line.group(0)
        frame = re.search(r"frame since_start_us=(\d+)", app.text())
        assert app.clipboard() == b"hot"
        # The other 29 tabs load when shown.
        v.key(ALT, "1")
        sleep(0.3)
        assert app.clipboard() == b"value_00 = 0\n" * 50
        print(
            f"session: 30 tabs, 1 missing, first frame {int(frame.group(1)) / 1000:.1f} ms "
            f"after process start, window ready {first_ms:.0f} ms",
            flush=True,
        )
        v.key(CTRL, "q")
        assert app.process.wait(timeout=10) == 0
    for name in names:
        (home / name).unlink(missing_ok=True)


def shortened_file(v, home):
    """A file that lost text between two sessions: the caret goes to its end, and typing works there."""
    configure(home)
    f = home / "short.py"
    f.write_text("value = (1, 2)\n" * 20)
    with start(v, home, [f], "short.py", fresh=True) as app:
        v.key(CTRL, "End")
        sleep(0.2)
        v.key(CTRL, "q")
        assert app.process.wait(timeout=10) == 0
    f.write_text("x = 1\n")
    with start(v, home, [], "short.py") as app:
        app.wait("session restored=")
        sleep(0.3)
        type_text(v, "y = 2\n")
        app.save()
        v.key(CTRL, "q")
        assert app.process.wait(timeout=10) == 0
    assert f.read_text() == "x = 1\ny = 2\n", f.read_text()


def editing_workflow(v, home):
    configure(
        home,
        settings="ensure_newline_at_eof_on_save=true\n[Python]\ntab_size=2\n",
        keymap="save = ctrl+k ctrl+s\n",
    )
    code, other = home / "code.py", home / "other.py"
    code.write_text("alpha = 1\nbeta = alpha\n")
    other.write_text("print(1)\n")
    save = ((CTRL, "k"), (CTRL, "s"))
    with start(v, home, [code], "code.py", fresh=True) as app:
        app.wait("frame ")
        # Ctrl+S is rebound, so it must not save.
        v.key(CTRL, "s")
        sleep(0.3)
        assert "saved bytes" not in app.text()
        # Replace all through the find bar.
        v.key(CTRL, "h")
        sleep(0.2)
        type_text(v, "alpha")
        v.key("Tab")
        type_text(v, "gamma")
        v.key(CTRL, ALT, "Return")
        sleep(0.2)
        v.key("Escape")
        sleep(0.2)
        # Python auto-indent with the per-language tab size, then dedent.
        v.key(CTRL, "End")
        type_text(v, "def f(x):\nreturn x\ny")
        # Toggle a comment with the added Ctrl+4 binding.
        v.key(CTRL, "Home")
        v.key(CTRL, "4")
        sleep(0.1)
        app.save(save)
        assert code.read_text() == "# gamma = 1\nbeta = gamma\ndef f(x):\n  return x\ny\n", repr(
            code.read_text()
        )
        # Two columns: move other.py to the right group and edit both.
        sp.run([APP, other], env=v.env, cwd=home, check=True, timeout=5)
        app.wait("frame ", count=2)
        v.key(ALT, SHIFT, "2")
        sleep(0.2)
        v.key(CTRL, SHIFT, "2")
        sleep(0.3)
        v.key(CTRL, "Home")
        type_text(v, "Z")
        app.save(save)
        v.key(CTRL, "1")
        sleep(0.2)
        v.key(CTRL, "Home")
        type_text(v, "Q")
        app.save(save)
        assert other.read_text() == "Zprint(1)\n", repr(other.read_text())
        assert code.read_text().startswith("Q# gamma"), repr(code.read_text())
        if os.environ.get("STC_SHOT"):
            v.shot(Path(os.environ["STC_SHOT"]))
        # Close, then reopen the closed tab.
        v.key(CTRL, "2")
        v.key(CTRL, "w")
        sleep(0.2)
        v.key(CTRL, SHIFT, "t")
        sleep(0.4)
        assert app.clipboard() == b"Zprint(1)\n"
        v.key(CTRL, "q")
        assert app.process.wait(timeout=10) == 0
    # The layout returns with the session.
    with start(v, home, title="other.py") as app:
        app.wait("frame ")
        assert "columns=2" in (home / ".local/state/stc/session.ini").read_text()


def view_cache(v, home):
    """Each group caches up to eight laid-out views; switching must stay correct."""
    configure(home)
    names = [f"t{i:02d}.txt" for i in range(10)]
    for i, name in enumerate(names):
        (home / name).write_text(f"word word word {i:02d}\n")
    with start(v, home, [home / n for n in names], "t09.txt", fresh=True) as app:
        app.wait("frame ")
        # Two selections survive switching away and back.
        v.key(ALT, "1")
        sleep(0.2)
        v.key(CTRL, "d")
        v.key(CTRL, "d")
        v.key(CTRL, "Tab")
        sleep(0.15)
        v.key(CTRL, SHIFT, "Tab")
        sleep(0.15)
        type_text(v, "X")
        app.save()
        assert (home / "t00.txt").read_text() == "X X word 00\n"
        # Cycle through more tabs than cached views, twice, checking each text.
        for step in range(1, 21):
            v.key(CTRL, "Tab")
            sleep(0.08)
            i = step % 10
            expected = "X X word 00\n" if i == 0 else f"word word word {i:02d}\n"
            assert app.clipboard() == expected.encode(), (step, app.clipboard())
        # A second view of t01 in the right group edits the same buffer.
        v.key(ALT, "2")
        sleep(0.15)
        v.key(CTRL, SHIFT, "p")
        sleep(0.2)
        type_text(v, "new view into")
        v.key("Return")
        sleep(0.3)
        v.key(CTRL, "Home")
        type_text(v, "R")
        v.key(CTRL, "1")
        sleep(0.15)
        assert app.clipboard() == b"Rword word word 01\n"
        # Revert from the right group while the left still caches the old text.
        v.key(ALT, "3")
        sleep(0.15)
        (home / "t01.txt").write_text("from disk\n")
        v.key(CTRL, "2")
        sleep(0.15)
        v.key(CTRL, SHIFT, "p")
        sleep(0.2)
        type_text(v, "revert")
        v.key("Return")
        app.wait("dialog Discard")
        sleep(0.2)
        v.key(ALT, "d")
        app.wait("Reloaded t01.txt")
        v.key(CTRL, "1")
        v.key(ALT, "2")
        sleep(0.2)
        assert app.clipboard() == b"from disk\n", app.clipboard()
        assert "CRITICAL" not in app.text()


def run():
    with desktop() as (v, home):
        v.env.update(STC_TRACE="1")
        for test in (editing_workflow, view_cache, hot_exit_and_session, shortened_file, kill_during_save):
            if sys.argv[1:] and test.__name__ not in sys.argv[1:]:
                continue
            print(test.__name__, flush=True)
            test(v, home)
        print("All workflow checks passed")


if __name__ == "__main__":
    run()
