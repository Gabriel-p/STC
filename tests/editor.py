"""End-to-end checks using a private display and disposable files."""

import os
import stat
import subprocess as sp
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "bench"))

from stc import APP, b, clock, desktop, launch, sleep

CTRL = "Control_L"


def wait_for(test, reason, timeout=6):
    end = clock() + timeout
    while clock() < end:
        if test():
            return
        sleep(0.015)
    raise AssertionError(reason() if callable(reason) else reason)


def selected(v, selection):
    return sp.check_output(
        ["xclip", "-o", "-selection", selection], env=v.env, timeout=3
    )


def put(v, text, selection="clipboard"):
    """Sets the clipboard. xclip can end before it is its own, and would then take it after a copy of STC."""
    text = text.encode() if isinstance(text, str) else text
    sp.run(["xclip", "-selection", selection], input=text, env=v.env, stdout=sp.DEVNULL, stderr=sp.DEVNULL, check=True, timeout=5)

    def there():
        out = sp.run(["xclip", "-o", "-selection", selection], env=v.env, capture_output=True, timeout=5)
        return out.returncode == 0 and out.stdout == text

    wait_for(there, "the clipboard was not set", 10)


def run():
    with desktop() as (v, home):
        v.env.update(STC_TRACE="1")
        log = home / "trace"
        current = {}

        def saves():
            return log.read_text().count("saved bytes=")

        def saved(data, path=None):
            path = path or current["source"]
            count = saves()
            v.key(CTRL, "s")
            wait_for(lambda: saves() > count, "no save in " + log.read_text())
            actual = path.read_bytes()
            assert actual == data, (path.name, actual[:200], data[:200])
            sleep(0.05)

        def check(name, data, commands, marker="frame "):
            print(name, flush=True)
            source = current["source"] = home / name
            source.write_bytes(data)
            with log.open("w") as f, launch(v, home, name, f):
                wait_for(
                    lambda: marker in log.read_text(),
                    f"no {marker} in {log.read_text()}",
                )
                sleep(0.06)
                commands()
            if "CRITICAL" in log.read_text():
                raise AssertionError(log.read_text())

        for name, marker in (
            ("small.py", "lexer=2 style0=1"),
            ("small.tex", "lexer=14 style0=4"),
            ("mixed.py", "frame "),
            ("accent.tex", "frame "),
            ("empty.txt", "frame "),
            ("refs.bib", "frame "),
        ):
            if name.startswith("small"):
                data = (b.FIX / "source" / name).read_bytes()
            elif name == "mixed.py":
                data = (b.FIX / "stress/edits.py").read_bytes()
            elif name == "empty.txt":
                data = b""
            elif name == "refs.bib":
                data = (b.FIX / "paper/refs.bib").read_bytes()
            else:
                data = "\ufeff% Héllo λ 漢字 😀\r\nα\ncombining a\u0301".encode()
            # Saving an unchanged buffer in place must keep every byte.
            check(name, data, lambda original=data: saved(original), marker)
            # Reopen the bytes STC wrote and save once more.
            check(name, data, lambda original=data: saved(original))

        def multi():
            for _ in range(100):
                v.key(CTRL, "d")
            sleep(0.2)
            v.key("x")
            wait_for(lambda: "selections=100" in log.read_text(), log.read_text())
            saved(b"x = 1\n" * 100)
            v.key(CTRL, "z")
            sleep(0.15)
            saved(original)
            v.key(CTRL, "Shift_L", "z")
            sleep(0.15)
            saved(b"x = 1\n" * 100)

        original = b"shared_name = 1\n" * 100
        check("multi.py", original, multi)

        def clipboard():
            v.key(CTRL, "a")
            v.key(CTRL, "c")
            sleep(0.1)
            assert selected(v, "clipboard") == unicode_text
            assert selected(v, "primary") == unicode_text
            v.key(CTRL, "End")
            v.key(CTRL, "v")
            sleep(0.15)
            saved(unicode_text * 2)

        unicode_text = "résumé αβγ 😀".encode()
        check("unicode.txt", unicode_text, clipboard)

        def compose():
            sp.run(
                ["setxkbmap", "-layout", "us", "-variant", "intl"],
                env=v.env,
                check=True,
            )
            sleep(0.2)
            v.key("apostrophe")  # Physical US apostrophe becomes dead acute with intl.
            v.key("e")
            sleep(0.15)
            saved("é".encode())
            sp.run(
                ["setxkbmap", "-layout", "us", "-variant", ""], env=v.env, check=True
            )

        check("compose.txt", b"", compose)

        def prose():
            v.key("Alt_L", "z")
            for k in ["Page_Down", "Page_Down", "Page_Up", "Page_Up"]:
                v.key(k)
                sleep(0.07)
            v.key(CTRL, "End")
            v.key("x")
            sleep(0.1)
            saved(chapter + b"x")

        chapter = (b.FIX / "paper/source files/chapter00.tex").read_bytes()
        check("chapter.tex", chapter, prose)

        def readonly():
            data = current["source"].read_bytes()
            v.key("x")
            v.key(CTRL, "s")
            sleep(0.2)
            text = log.read_text()
            assert "edit us" not in text and "save " not in text, text
            assert current["source"].read_bytes() == data
            v.key(CTRL, "q")

        check("single.txt", (b.FIX / "stress/single.txt").read_bytes(), readonly)

        def conflict():
            source = current["source"]
            v.key("x")
            sleep(0.1)
            source.write_bytes(b"changed elsewhere")
            v.key(CTRL, "s")
            wait_for(lambda: "changed on disk" in log.read_text(), "conflict prompt")
            sleep(0.2)
            v.key("Escape")
            wait_for(lambda: "answer 0" in log.read_text(), "cancel conflict")
            assert source.read_bytes() == b"changed elsewhere"
            count = saves()
            v.key(CTRL, "s")
            wait_for(
                lambda: log.read_text().count("changed on disk") == 2, "second prompt"
            )
            sleep(0.2)
            v.key("Alt_L", "o")
            wait_for(lambda: saves() > count, "overwrite")
            assert source.read_bytes() == b"xtext"
            # Saving an unmodified buffer over a newer file still asks first.
            source.write_bytes(b"reloaded")
            os.utime(source, (1, 1))
            v.key(CTRL, "s")
            wait_for(
                lambda: log.read_text().count("changed on disk") == 3, "third prompt"
            )
            sleep(0.2)
            v.key("Escape")
            sleep(0.1)

        check("conflict.txt", b"text", conflict)

        def permissions():
            source = current["source"]
            v.key("x")
            saved(b"x#!/bin/sh\n")
            assert stat.S_IMODE(source.stat().st_mode) == 0o751
            link = home / "link.sh"
            assert link.is_symlink() and link.resolve() == source
            leftovers = [p.name for p in home.iterdir() if ".stc-" in p.name]
            assert not leftovers, leftovers

        (home / "perm.sh").write_bytes(b"#!/bin/sh\n")
        (home / "perm.sh").chmod(0o751)
        (home / "link.sh").unlink(missing_ok=True)
        (home / "link.sh").symlink_to("perm.sh")
        current["source"] = home / "perm.sh"
        print("link.sh", flush=True)
        with log.open("w") as f, launch(v, home, "link.sh", f):
            wait_for(lambda: "frame " in log.read_text(), "symlink open")
            sleep(0.06)
            permissions()

        def hardlink():
            source = current["source"]
            v.key("x")
            v.key(CTRL, "s")
            wait_for(lambda: "hard links" in log.read_text(), "hard-link prompt")
            sleep(0.2)
            v.key("Escape")
            wait_for(lambda: "answer 0" in log.read_text(), "cancel hard link")
            assert source.read_bytes() == b"one"
            count = saves()
            v.key(CTRL, "s")
            wait_for(
                lambda: log.read_text().count("hard links") == 2, "second prompt"
            )
            sleep(0.2)
            v.key("Alt_L", "a")
            wait_for(lambda: saves() > count, "save anyway")
            assert source.read_bytes() == b"xone"
            assert (home / "other-link").read_bytes() == b"one"

        (home / "other-link").unlink(missing_ok=True)
        check("hard.txt", b"one", lambda: None)
        os.link(home / "hard.txt", home / "other-link")
        with log.open("w") as f, launch(v, home, "hard.txt", f):
            wait_for(lambda: "frame " in log.read_text(), "hard-link open")
            sleep(0.06)
            hardlink()

        def failures():
            for n, item in enumerate(["binary", "no-folder/missing"], 1):
                sp.run([APP, home / item], env=v.env, check=True, timeout=5)
                wait_for(
                    lambda n=n: log.read_text().count("open failed") == n,
                    "failed open " + item,
                )
            v.key("x")
            sleep(0.1)
            saved(b"xsafe")
            # A missing file in an existing folder opens as a new, empty file.
            sp.run([APP, home / "missing.py"], env=v.env, check=True, timeout=5)
            sleep(0.4)
            v.key("y")
            sleep(0.1)
            saved(b"y", home / "missing.py")
            assert current["source"].read_bytes() == b"xsafe"

        (home / "binary").write_bytes(b"\xff\x00")
        (home / "missing.py").unlink(missing_ok=True)
        check("safe.txt", b"safe", failures)

        # Scintilla's shaped-text cache must draw the same pixels as a fresh
        # Pango layout. The second paint of the top comes from cached runs.
        print("shaped text cache", flush=True)
        mixed = (
            "# Ünïcödé café naïve – “quotes” → ∑ λ π\n"
            "x = 'Ωμέγα'  # 漢字 かな 한글\n"
            "s = 'مرحبا بالعالم'  # עברית\n"
            "e = '🙂👍🏽 e\u0301 a\u0308 ﬁ'\n"
            "\tindented\twith\ttabs\n"
            + "".join(f"def f{i}(x):  # line {i} é\n    return x * {i}\n" for i in range(60))
        )
        (home / "mixed.py").write_text(mixed)
        shots = {}
        for cache in (False, True):
            if cache:
                v.env.pop("STC_NO_SHAPED_CACHE", None)
            else:
                v.env["STC_NO_SHAPED_CACHE"] = "1"
            with log.open("w") as f, launch(v, home, "mixed.py", f):
                wait_for(lambda: "frame " in log.read_text(), "no frame")
                sleep(0.3)
                v.key(CTRL, "End")
                sleep(0.2)
                v.key(CTRL, "Home")
                # Spelling and the scroll bars settle later on a busy computer.
                wait_for(lambda: "misspelled shown" in log.read_text(), "no spelling", 20)
                same = 0
                while same < 3:
                    before = shots.get(cache)
                    sleep(0.2)
                    shots[cache] = v.pixels((241, 0, 559, 600))  # Not the processor and memory monitor.
                    same = same + 1 if before == shots[cache] else 0
        v.env.pop("STC_NO_SHAPED_CACHE", None)
        differing = sum(a != b for a, b in zip(shots[False], shots[True]))
        assert differing == 0, f"shaped text cache changed {differing} bytes"
        print("All editor checks passed")


if __name__ == "__main__":
    run()
