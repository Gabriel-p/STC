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
from display import wait_window
from projects import focus, make, run_stc
from window import bar_item
from workflow import ALT, configure, start, type_text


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
    return v.pixels((480, 578, 130, 18))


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
            other.wait("message gone", timeout=12)  # The counts and the branch are back where they were.
            sleep(0.3)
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


def at_once(v, home):
    """The branch comes and goes with the tab, before git has said anything, and follows what is done in a terminal."""
    configure(home)
    repo = repository(v, home)
    outside = Path(tempfile.mkdtemp()) / "outside.txt"
    outside.write_text("out\n")
    # A git that takes two seconds.
    slow = home / "slow"
    fake_tool(slow / "git", 'sleep 2\nexec /usr/bin/git "$@"\n')
    before = v.env["PATH"]
    v.env["PATH"] = f"{slow}:{before}"
    try:
        with start(v, home, [outside, repo / "a.txt"], "a.txt", fresh=True) as app:
            wait_for(lambda: last(app) == ("develop", 0), lambda: f"{last(app)}", 1.8)
            v.key(ALT, "1")
            wait_window(v, "outside.txt")
            wait_for(lambda: last(app) == ("none", 0), lambda: f"{last(app)}", 0.6)
            v.key(ALT, "2")
            wait_for(lambda: last(app) == ("develop", 0), lambda: f"{last(app)}", 0.6)
    finally:
        v.env["PATH"] = before
    with start(v, home, [repo / "a.txt"], "a.txt", name="fast", fresh=True) as app:
        expect(app, "develop", 0)
        type_text(v, "more ")
        v.key(CTRL, "s")
        expect(app, "develop", 1)
        # Without leaving the window, as from its own terminal.
        for args, want in ((("commit", "-qam", "second"), ("develop", 0)), (("checkout", "-qb", "side"), ("side", 0))):
            sleep(0.6)
            git(v, repo, *args)
            wait_for(lambda: last(app) == want, lambda: f"{last(app)}, not {want}:\n{app.text()[-900:]}", 3)  # noqa: B023
        # A worktree has its files elsewhere.
        git(v, repo, "worktree", "add", "-q", "-b", "tree", str(home / "worktree"))
    with start(v, home, [home / "worktree/a.txt"], "a.txt", name="wt", fresh=True) as app:
        expect(app, "tree", 0)
        sleep(0.6)
        git(v, home / "worktree", "checkout", "-qb", "leaf")
        wait_for(lambda: last(app) == ("leaf", 0), lambda: f"{last(app)}:\n{app.text()[-900:]}", 3)
    print("at_once: with the tab, before a slow git; commits and checkouts while the window stays in front; worktrees")


def marked(v, home):
    """The side bar marks files with unsaved changes and those that git has not committed, and the folders that hide them."""
    configure(home)
    repo = make(home, "repo", {"a.txt": "one\n", "b.txt": "two\n", "c d.txt": "t\n", "sub/deep/e.txt": "e\n", "calm/f.txt": "f\n", ".gitignore": "*.log\n"})
    other = make(home, "plain", {"g.txt": "g\n", "inner/h.txt": "h\n"})  # Not a repository, but inner is one.
    git(v, repo, "init", "-q")
    git(v, repo, "add", ".")
    git(v, repo, "commit", "-qm", "first")
    git(v, other / "inner", "init", "-q")

    def marks():
        found = re.findall(r"^tree marks(.*)$", app.text(), re.M)
        return dict(part.rsplit("=", 1) for part in found[-1].replace("c d", "c_d").split()) if found else {}

    def expect_marks(**want):
        want = {k.replace("__", "/").replace("_txt", ".txt"): m for k, m in want.items()}
        wait_for(lambda: {k: m for k, m in marks().items() if k != "."} == want, lambda: f"{marks()}, not {want}:\n{app.text()[-900:]}", 8)

    with start(v, home, [repo, repo / "a.txt"], "a.txt", fresh=True) as app:
        expect(app, "develop", 0)
        sleep(0.6)
        side = (200, 30, 39, 180)
        clean = v.pixels(side)
        bar = (225, 30, 14, 180)  # Where a scroll bar would be, at its widest.
        free = v.pixels(bar)
        type_text(v, "more ")
        expect_marks(a_txt="*")
        sleep(0.2)
        assert v.pixels(side) != clean, "nothing drawn"
        assert v.pixels(bar) == free, "drawn where the scroll bar goes"
        app.save()
        expect_marks(a_txt="M")
        (repo / "c d.txt").write_text("changed\n")
        (repo / "sub/deep/e.txt").write_text("changed\n")
        (repo / "new").mkdir()
        (repo / "new/n.txt").write_text("n\n")
        (repo / "x.log").write_text("ignored\n")
        expect_marks(a_txt="M", c_d_txt="M", sub="M", new="N")
        # A file in closed folders, opened without the side bar following it there.
        v.key(CTRL, "p")
        sleep(0.3)
        type_text(v, "deep/e")
        sleep(0.4)
        v.key("Return")
        wait_window(v, "e.txt")
        app.wait("revealed sub/deep/e.txt")
        type_text(v, "more ")
        expect_marks(a_txt="M", c_d_txt="M", sub="*M", sub__deep="*M", sub__deep__e_txt="*M", new="N")
        # In one column, however deep the row is.
        sleep(0.3)
        x, y, w, h = 190, 30, 49, 260
        shot = v.pixels((x, y, w, h))
        ends = []
        for row in range(0, h - 21, 22):
            cells = [[shot[4 * (w * (row + i) + j):][:3] for j in range(w)] for i in range(22)]
            plain = cells[2][w - 1]
            drawn = [j for line in cells[4:18] for j in range(20, w) if max(abs(p - q) for p, q in zip(line[j], plain)) > 60]
            if drawn:
                ends.append(x + max(drawn))
        assert len(ends) == 4 and max(ends) - min(ends) <= 3, ends
        app.save()
        git(v, repo, "add", ".")
        git(v, repo, "commit", "-qm", "second")
        focus(v, "e.txt")
        v.key(CTRL, "s")
        command(v, "refresh folders")
        run_stc(v, home, "--no-project")  # Gives the window the focus again.
        wait_for(lambda: marks() == {}, lambda: str(marks()), 8)
        sleep(0.3)
        # A second folder, whose subfolder is a repository of its own.
        run_stc(v, home, other / "inner/h.txt")
        wait_window(v, "h.txt")
        leave = app.process
        v.key(CTRL, "q")
        assert leave.wait(timeout=10) == 0
    print("marked: unsaved and uncommitted files, also in closed folders, and none once committed")


def click(v, home):
    configure(home)
    repo = repository(v, home)
    tool = home / "bin"
    tool.mkdir()
    fake_tool(tool / "merge", 'pwd > "$HOME/ran"; printf "%s|" "$@" >> "$HOME/ran"\n')
    with start(v, home, [repo / "a.txt"], "a.txt", fresh=True) as app:
        expect(app, "develop", 0)
        sleep(0.3)
        v.click(bar_item(app, "branch"), 587)
        sleep(0.4)
        assert "program " not in app.text() and app.process.poll() is None
        command(v, "git open repository")
        app.wait("message No program is set.")
        ini = home / ".config/stc/settings-user.ini"
        ini.write_text(f"[git]\nclick_command='{tool}/merge' --new {{repo}} {{file}} {{branch}}\n")
        app.wait("message settings-user.ini changed on disk; its settings are in force.")
        sleep(0.3)
        assert not (home / "ran").exists()
        v.click(bar_item(app, "branch"), 587)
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
    names = sys.argv[1:] or ["shows", "marked", "click", "slow"]
    for name in names:
        with desktop() as (v, home):
            v.env.update(STC_TRACE="1")
            globals()[name](v, home)
    print("Branch checks passed")


if __name__ == "__main__":
    run()
