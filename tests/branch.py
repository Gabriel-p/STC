"""The git branch at the bottom: its name, how many files changed, and the click.

shown follows saves, commits and checkouts made by other programs. click runs
the program that the settings name, and nothing without one. slow has a git
that takes seconds, which must not be felt while typing.
"""

import re
import subprocess as sp
import sys
import tempfile
from pathlib import Path

from editor import CTRL, desktop, sleep, wait_for
from latex import fake_tool
from project import command, latencies, p95
from projects import focus, make
from workflow import configure, start, type_text


def git(v, folder, *args):
    identity = ["-c", "user.name=n", "-c", "user.email=e@example.org", "-c", "init.defaultBranch=develop"]
    sp.run(["git", *identity, *args], cwd=folder, env=v.env, check=True, capture_output=True)


def repository(v, home):
    repo = make(home, "my repo", {"a.txt": "one\n", "sub/b.txt": "two\n"})
    git(v, repo, "init", "-q")
    git(v, repo, "add", ".")
    git(v, repo, "commit", "-qm", "first")
    return repo


def last(app):
    found = re.findall(r"^branch (\S+) changes=(\d+) ", app.text(), re.M)
    return (found[-1][0], int(found[-1][1])) if found else None


def expect(app, *want):
    wait_for(lambda: last(app) == want, lambda: f"{last(app)}, not {want}:\n{app.text()[-1200:]}", 10)


def outline(v):
    """The bottom bar where the branch goes, in a file without misspelled words."""
    return v.pixels((440, 578, 105, 18))


def shows(v, home):
    configure(home)
    repo = repository(v, home)
    # The home of the tests may be inside a repository itself.
    outside = Path(tempfile.mkdtemp()) / "outside.txt"
    outside.write_text("out\n")
    with start(v, home, [outside], "outside.txt", fresh=True) as app:
        expect(app, "none", 0)
        sleep(0.3)
        empty = outline(v)
        with start(v, home, ["--new-instance", repo / "sub/b.txt"], "b.txt", name="repo") as other:
            focus(v, "b.txt - STC")
            expect(other, "develop", 0)
            wait_for(lambda: outline(v) != empty, "no branch drawn", 5)
            clean = outline(v)
            # Unsaved text does not count; saved text does.
            type_text(v, "more ")
            sleep(0.4)
            assert last(other) == ("develop", 0)
            v.key(CTRL, "s")
            expect(other, "develop", 1)
            sleep(0.2)
            assert outline(v) != clean, "no count drawn"
            (repo / "new.txt").write_text("n\n")
            # Another program commits; coming back to the window shows it.
            focus(v, "outside.txt - STC")
            git(v, repo, "checkout", "-qb", "topic/wide")
            focus(v, "b.txt - STC")
            expect(other, "topic/wide", 2)
            focus(v, "outside.txt - STC")
            git(v, repo, "add", ".")
            git(v, repo, "commit", "-qm", "second")
            head = sp.run(["git", "rev-parse", "HEAD"], cwd=repo, env=v.env, capture_output=True, text=True).stdout[:7]
            git(v, repo, "checkout", "-q", "--detach")
            focus(v, "b.txt - STC")
            expect(other, head, 0)
            v.key(CTRL, "n")  # An untitled file, without a project, is in no repository.
            expect(other, "none", 0)
        focus(v, "outside.txt - STC")
        expect(app, "none", 0)
    (home / ".config/stc/settings-user.ini").write_text("[git]\nshow_status=false\n")
    with start(v, home, [repo / "a.txt"], "a.txt", name="off", fresh=True) as app:
        sleep(1)
        assert last(app) is None, app.text()
    print("shows: branch, saved changes, commits and checkouts of others, a detached commit, none outside and off")


def click(v, home):
    configure(home)
    repo = repository(v, home)
    tool = home / "bin"
    tool.mkdir()
    fake_tool(tool / "merge", 'pwd > "$HOME/ran"; printf "%s|" "$@" >> "$HOME/ran"\n')
    with start(v, home, [repo / "a.txt"], "a.txt", fresh=True) as app:
        expect(app, "develop", 0)
        sleep(0.3)
        v.click(510, 587)
        sleep(0.4)
        assert "program " not in app.text() and app.process.poll() is None
        command(v, "git open repository")
        app.wait("message No program is set.")
        ini = home / ".config/stc/settings-user.ini"
        ini.write_text(f"[git]\nclick_command='{tool}/merge' --new {{repo}} {{file}} {{branch}}\n")
        command(v, "preferences settings")  # Reads the file again.
        app.wait("settings opened")
        v.key(CTRL, "w")
        sleep(0.6)
        assert not (home / "ran").exists()
        v.click(510, 587)
        app.wait("program click_command ok=1")
        wait_for(lambda: (home / "ran").exists() and "develop|" in (home / "ran").read_text(), "not run")
        assert (home / "ran").read_text() == f"{repo}\n--new|{repo}|{repo}/a.txt|develop|", (home / "ran").read_text()
    print("click: nothing by default; then the program of the settings, with the repository, the file and the branch")


def slow(v, home):
    configure(home)
    repo = repository(v, home)
    tool = home / "bin"
    tool.mkdir()
    real = sp.run(["which", "git"], capture_output=True, text=True).stdout.strip()
    fake_tool(tool / "git", f'case "$*" in *porcelain*) echo x >> "$HOME/asked"; sleep 1.5;; esac\nexec {real} "$@"\n')
    v.env["PATH"] = f"{tool}:{v.env['PATH']}"
    with start(v, home, [repo / "a.txt"], "a.txt", fresh=True) as app:
        since = len(app.text())
        for ch in "typed while git looks ":
            type_text(v, ch)
        for _ in range(4):
            v.key(CTRL, "s")
            for ch in "more words ":
                type_text(v, ch)
        times = latencies(app.text(), since)
        assert p95(times) < 30, p95(times)  # The display of the tests adds up to a frame.
        expect(app, "develop", 1)
        sleep(1)
        # After a slow answer git rests, however often the file is saved.
        asked = len((home / "asked").read_text().split())
        assert asked <= 2, asked
    print(f"slow: git took 1.5 s, asked {asked} times; typing p95 {p95(times):.1f} ms over {len(times)} keys")


def run():
    names = sys.argv[1:] or ["shows", "click", "slow"]
    for name in names:
        with desktop() as (v, home):
            v.env.update(STC_TRACE="1")
            globals()[name](v, home)
    print("Branch checks passed")


if __name__ == "__main__":
    run()
