"""Suggestions of GitHub Copilot, with a server that stands for GitHub's.

typing has suggestions that are typed over, taken, taken by words and refused.
asked is with automatic=false, and goes through several answers. beside_names
has the list of names open at the same time. signing_in turns Copilot on in the
menu, downloads its server and signs in. projects turns it off for one folder.
off_by_default makes sure that nothing starts before that.
"""

import base64
import hashlib
import http.server
import json
import os
import re
import sys
import tarfile
import threading
from pathlib import Path

from editor import CTRL, desktop, sleep, wait_for
from python import titles
from servers import command, go
from workflow import ALT, configure, start, type_text

HERE = Path(__file__).resolve().parent
LONG = "that the stars of the cluster " * 6 + "are old."
ON = "[Copilot]\nenabled=true\n[Python]\ntype_checker=none\nruff=false\n"


def prepare(v, home, signed=True, **more):
    program = home / "fake-copilot"
    program.write_text(f"#!/bin/sh\nexec {sys.executable} {HERE / 'fake_copilot.py'} \"$@\"\n")
    program.chmod(0o755)
    log, account = home / "copilot.log", home / "account"
    log.write_text("")
    account.unlink(missing_ok=True)
    if signed:
        account.write_text("")
    v.env.update(FAKE_COPILOT_LOG=str(log), FAKE_COPILOT_ACCOUNT=str(account), FAKE_COPILOT_DELAY_MS="0")
    v.env.update(more)
    return program


def sent(home, method):
    return [m.get("params") for m in map(json.loads, (home / "copilot.log").read_text().splitlines()) if m.get("method") == method]


def typing(v, home):
    program = prepare(v, home)
    configure(home, ON.replace("enabled=true\n", f"enabled=true\ncommand={program}\n"))
    path = home / "work/area.py"
    path.parent.mkdir()
    path.write_text("def area(r):\n\nx = 1\n")
    with start(v, home, [path], "area.py", fresh=True) as app:
        app.wait("copilot status Copilot\n")
        sleep(0.3)
        assert "lsp Copilot started" not in app.text(), "it started before anything was typed"
        # Several lines, which make room below the caret and leave the file alone.
        go(v, 1)
        v.key("End")
        v.key("Return")
        app.wait("copilot account OK", 10)
        app.wait('copilot shows «"""Of a circle."""» +3')
        sleep(0.3)
        v.shot(str(home / "below.png"))
        shown = sent(home, "textDocument/didShowCompletion")
        assert len(shown) == 1 and shown[0]["item"]["command"]["arguments"] == ["id0"], shown
        app.save()
        assert path.read_text() == "def area(r):\n    \n\nx = 1\n", path.read_text()
        # Typing what it says goes on with it, without asking again.
        asks = len(sent(home, "textDocument/inlineCompletion"))
        type_text(v, '""')
        app.wait('copilot shows «"Of a circle."""')
        sleep(0.4)
        assert len(sent(home, "textDocument/inlineCompletion")) == asks
        # The next word, then all of it, in steps that Undo takes back.
        v.key(CTRL, "Right")
        v.key(CTRL, "Right")
        app.wait("copilot took a word", count=2)
        assert [p["acceptedLength"] for p in sent(home, "textDocument/didPartiallyAcceptCompletion")] == [7, 9]
        v.key("Tab")
        app.wait("copilot took all")
        app.wait("copilot asks", count=2)
        app.save()
        whole = 'def area(r):\n    """Of a circle."""\n    square = r * r\n\n    return 3 * square\n\nx = 1\n'
        assert path.read_text() == whole, path.read_text()
        assert sent(home, "workspace/executeCommand") == [{"command": "github.copilot.didAcceptCompletionItem", "arguments": ["id0"]}]
        v.key(CTRL, "z")
        app.save()
        assert path.read_text().startswith('def area(r):\n    """Of\n'), path.read_text()
        # Something else than it says hides it, and so do Escape and the arrows.
        v.key(CTRL, "End")
        for away in ("q", "Escape", "Left"):
            hides, shows = app.text().count("copilot hides"), app.text().count("copilot shows")
            type_text(v, "\nslow = ")
            wait_for(lambda: app.text().count("copilot shows «1»") and app.text().count("copilot shows") > shows, "nothing shown")
            v.key(away)
            wait_for(lambda: app.text().count("copilot hides") > hides, "still there after " + away)
            v.key("End")
        # With brackets that were closed already, and lines between them.
        type_text(v, "\nprint(")
        app.wait('copilot shows «"hello", end=""[)]»')
        v.key("Tab")
        type_text(v, "\ncall(")
        app.wait("copilot shows «» +3")
        sleep(0.3)
        v.shot(str(home / "between.png"))
        v.key("Tab")
        app.wait("copilot took all", count=3)
        app.save()
        assert path.read_text().endswith('\nprint("hello", end="")\ncall(\n    first,\n    second,\n)'), path.read_text()
        said = sent(home, "initialize")[0]
        assert said["workspaceFolders"] == [] and said["rootUri"] is None and said["initializationOptions"]["editorInfo"]["name"] == "STC", said
        assert sent(home, "workspace/didChangeConfiguration")[0]["settings"]["telemetry"]["telemetryLevel"] == "off"
        assert [p["event"]["added"][0]["name"] for p in sent(home, "workspace/didChangeWorkspaceFolders")] == ["work"]
        # Closed in the pause after a letter, which nothing may outlive.
        type_text(v, "0")
        app.save()
        v.key(CTRL, "q")
        assert app.process.wait(timeout=10) == 0
    print("typing: suggestions are typed over, taken whole and by words, refused, and undone")


def asked(v, home):
    program = prepare(v, home)
    configure(home, ON.replace("enabled=true\n", f"enabled=true\nautomatic=false\ncommand={program}\n"))
    path = home / "a.py"
    path.write_bytes("total = su\r\n\ttext = 'ñandú 🙂' + \r\n\tname = \r\n".encode())
    path.write_bytes(path.read_bytes().replace(b"\ttext", b"text"))
    with start(v, home, [path], "a.py", fresh=True) as app:
        app.wait("copilot status Copilot\n")
        type_text(v, "z")
        sleep(0.6)
        assert "copilot asks" not in app.text() and "lsp Copilot started" not in app.text()
        v.key("BackSpace")
        v.key("End")
        v.key(ALT, "Return")
        app.wait("copilot shows «m(values)» +0", 10)
        app.wait("message Suggestion 1 of 2")
        v.key(ALT, "Return")
        app.wait("copilot shows «m(values) / 2» +0")
        v.key(ALT, "Return")
        app.wait("copilot shows «m(values)» +0", count=2)
        v.key("Tab")
        # Positions after letters of two and four bytes, and the file's own line ends.
        go(v, 2)
        v.key("End")
        v.key(ALT, "Return")
        app.wait("copilot shows «other» +0")
        v.key("Tab")
        go(v, 3)
        v.key("End")
        v.key(ALT, "Return")
        app.wait("copilot shows «'ñandú 🙂'» +0")
        v.key("Tab")
        go(v, 4)
        type_text(v, "call(")
        v.key(ALT, "Return")
        app.wait("copilot shows «» +3")
        v.key("Tab")
        app.save()
        assert path.read_bytes().decode() == "total = sum(values)\r\ntext = 'ñandú 🙂' + other\r\n\tname = 'ñandú 🙂'\r\ncall(\r\n    first,\r\n    second,\r\n)", path.read_bytes()
        # Nothing to say, not here, and a server that dies.
        type_text(v, "\nnothing")
        v.key(ALT, "Return")
        app.wait("message Copilot has no suggestion here.")
        assert sent(home, "workspace/didChangeWorkspaceFolders") == [], "the home folder is no project"
        os.kill(int(re.findall(r"lsp Copilot started pid=(\d+)", app.text())[-1]), 9)
        app.wait("copilot account OK", 10, count=2)
        v.key(ALT, "Return")
        app.wait("message Copilot has no suggestion here.", count=2)
        # What comes too late is not shown.
        v.key(CTRL, "n")
        v.key(ALT, "Return")
        app.wait("message Save the file first: Copilot is for files that have a name.")
        v.key(CTRL, "q")
        assert app.process.wait(timeout=10) == 0
    print("asked: Alt+Enter asks, goes through the answers, and says when there is none")


def every_kind(v, home):
    """LaTeX, Markdown and other files, with rows where lines wrap, dots while it thinks, and files that are kept from it."""
    program = prepare(v, home, FAKE_COPILOT_DELAY_MS="700")
    configure(home, ON.replace("enabled=true\n", f"enabled=true\ncommand={program}\n"))
    work = home / "work"
    (work / ".git").mkdir(parents=True)
    loose = home / "loose"
    loose.mkdir()
    kinds = {work / "paper.tex": "latex", work / "notes.md": "markdown", work / "table.csv": "csv", work / "Makefile": "makefile",
             work / "data.f90": "fortran", loose / "plain.txt": "plaintext"}
    for path in kinds:
        path.write_text("first\n")
    (work / ".env").write_text("TOKEN=first\n")
    with start(v, home, list(kinds), "plain.txt", fresh=True) as app:
        for i, path in enumerate(kinds):
            v.key(ALT, str(i + 1))
            wait_for(lambda: path.name in " ".join(titles(v)), f"no {path.name}")
            v.key(CTRL, "End")
            type_text(v, "We found ")
            app.wait("copilot asks", 10, count=i + 1)
            app.wait("copilot status Copilot…\n", count=i + 1)
            if not i:
                sleep(0.1)
                v.shot(str(home / "thinking.png"))
            wait_for(lambda: len(re.findall(r"copilot shows «that the stars[^»]*» \+[2-9]\n", app.text())) > i, app.text()[-600:])
            if not i:
                sleep(0.2)
                v.shot(str(home / "wrapped.png"))
            assert app.text().rfind("copilot status Copilot\n") > app.text().rfind("copilot status Copilot…\n")
            v.key("Tab")
            app.wait("copilot took all", count=i + 1)
            sleep(0.2)
            app.save()
            assert path.read_text() == "first\nWe found " + LONG, path.read_text()
        opened = {p["textDocument"]["uri"].rsplit("/", 1)[1]: p["textDocument"]["languageId"] for p in sent(home, "textDocument/didOpen")}
        assert opened == {p.name: kind for p, kind in kinds.items()}, opened
        folders = [p["event"]["added"][0]["name"] for p in sent(home, "workspace/didChangeWorkspaceFolders")]
        assert folders == ["work"], folders  # Not the folder that a loose file is in.
        v.key(CTRL, "q")
        assert app.process.wait(timeout=10) == 0
    with start(v, home, [work / ".env"], ".env", name="secret", fresh=True) as app:
        type_text(v, "We found ")
        sleep(0.6)
        v.key(ALT, "Return")
        app.wait("message Copilot is not given .env")
        assert "copilot asks" not in app.text() and "copilot status" not in app.text() and "lsp Copilot started" not in app.text()
    print("every_kind: suggestions in LaTeX, Markdown and other files, but not in those with secrets")


def beside_names(v, home):
    program = prepare(v, home, FAKE_COPILOT_DELAY_MS="350")
    fake = home / "ty"
    fake.write_text(f"#!/bin/sh\nexec {sys.executable} {HERE / 'fake_lsp.py'} \"$@\"\n")
    fake.chmod(0o755)
    configure(home, f"[Copilot]\nenabled=true\ncommand={program}\n[Python]\nty_command={fake}\nruff=false\n")
    path = home / "n.py"
    path.write_text("x = 1\n")
    with start(v, home, [path], "n.py", fresh=True) as app:
        app.wait("lsp ty ready", 10)
        v.key(CTRL, "End")
        # Tab is for what is grey, and leaves the list for Enter.
        type_text(v, "total = su")
        app.wait("copilot shows «m(values)» +0", 10)
        sleep(0.3)
        v.shot(str(home / "names.png"))
        v.key("Tab")
        app.wait("copilot took all")
        # Once the arrows chose a name, Tab is for the list.
        type_text(v, "\nslow = ")
        app.wait("copilot shows «1» +0")
        v.key(CTRL, "space")
        app.wait("completion items=", 6)
        sleep(0.3)
        v.key("Down")
        v.key("Tab")
        sleep(0.3)
        app.save()
        assert path.read_text() == "x = 1\ntotal = sum(values)\nslow = fake_beta", path.read_text()
        # Two edits while the first question is still open.
        type_text(v, "\nslow = ")
        app.wait("copilot asks", count=app.text().count("copilot asks") + 1)
        type_text(v, "7")
        sleep(1)
        assert app.text().rstrip().count("copilot shows «1»") == 1, app.text()[-1500:]
        v.key(CTRL, "s")
        v.key(CTRL, "q")
        assert app.process.wait(timeout=10) == 0
    print("beside_names: Tab takes the suggestion, Enter and the arrows are for the list of names")


def beside_changes(v, home):
    """Two panes with one file, and the old text of a change under the same line."""
    program = prepare(v, home)
    configure(home, ON.replace("enabled=true\n", f"enabled=true\ncommand={program}\n"))
    path = home / "p.py"
    path.write_text("y = 0\nx = 1\nz = 2\n")
    with start(v, home, [path], "p.py", fresh=True) as app:
        app.wait("copilot status Copilot\n")
        v.key(CTRL, "k")
        v.key(CTRL, "Right")
        sleep(0.3)
        v.key(CTRL, "k")
        v.key(CTRL, "Left")
        sleep(0.3)
        command(v, "clone file to pane right")
        sleep(0.5)
        go(v, 1)
        v.key("End")
        type_text(v, "\ncall(")
        app.wait("copilot shows «» +3", 10)
        sleep(0.3)
        v.shot(str(home / "panes.png"))
        v.key("Escape")
        app.wait("copilot hides")
        v.key(CTRL, "a")
        type_text(v, "y = 0\ncall(")
        app.wait("copilot shows «» +3", count=2)
        v.key("Escape")
        v.key(CTRL, "a")
        type_text(v, "y = 5\nx = 1\nz = 2")
        go(v, 1)
        v.key(CTRL, "k")
        v.key(CTRL, "slash")
        app.wait("inline diff 1")
        sleep(0.3)
        v.shot(str(home / "changes.png"))
        v.key(CTRL, "s")
        v.key(CTRL, "q")
        assert app.process.wait(timeout=10) == 0
    print("beside_changes: other panes and the old text of changes keep their room")


class Releases(http.server.BaseHTTPRequestHandler):
    files = {}

    def do_GET(self):
        body = self.files.get(self.path)
        self.send_response(200 if body is not None else 404)
        self.send_header("Content-Length", str(len(body or b"")))
        self.end_headers()
        self.wfile.write(body or b"")

    def log_message(self, *args):
        pass


def signing_in(v, home):
    prepare(v, home, signed=False)
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Releases)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    address = f"http://127.0.0.1:{server.server_port}"

    def release(version, honest=True):
        archive = home / "server.tgz"
        with tarfile.open(archive, "w:gz") as t:
            t.add(home / "fake-copilot", "package/copilot-language-server")
        body = archive.read_bytes()
        digest = base64.b64encode(hashlib.sha512(body if honest else b"").digest()).decode()
        Releases.files = {"/server.tgz": body} | {
            f"/@github/copilot-language-server-linux-{kind}/latest": json.dumps(
                {"version": version, "dist": {"tarball": address + "/server.tgz", "integrity": "sha512-" + digest}}).encode() for kind in ("x64", "arm64")}

    v.env["STC_COPILOT_SERVER"] = address
    # The browser of the tests writes the address down.
    apps = home / ".local/share/applications"
    apps.mkdir(parents=True, exist_ok=True)
    (home / "browser").write_text(f'#!/bin/sh\necho "$1" >> {home}/opened\n')
    (home / "browser").chmod(0o755)
    (apps / "browser.desktop").write_text(f"[Desktop Entry]\nType=Application\nName=B\nExec={home}/browser %u\nMimeType=x-scheme-handler/https;\n")
    (home / ".config").mkdir(exist_ok=True)
    (home / ".config/mimeapps.list").write_text("[Default Applications]\nx-scheme-handler/https=browser.desktop\n")
    configure(home, "[Python]\ntype_checker=none\nruff=false\n")
    ini = home / ".config/stc/settings-user.ini"
    path = home / "s.py"
    path.write_text("")
    own = home / ".local/share/stc/copilot"
    with start(v, home, [path], "s.py", fresh=True) as app:
        type_text(v, "slow = ")
        v.key(ALT, "Return")
        app.wait("message Copilot is off.")
        # No is no.
        command(v, "copilot")
        app.wait("dialog Turn on GitHub Copilot?")
        sleep(0.3)
        v.key("Escape")
        sleep(0.3)
        assert "enabled" not in ini.read_text() and not own.exists()
        # A download that is not what GitHub says is thrown away.
        release("1.9.0", honest=False)
        command(v, "copilot")
        app.wait("dialog Turn on GitHub Copilot?", count=2)
        sleep(0.3)
        v.key(ALT, "d")
        app.wait("message Copilot's server could not be downloaded: its checksum is not the right one.", 10)
        app.wait("copilot status Copilot missing")
        assert "enabled=true" in ini.read_text() and os.listdir(own) == [], os.listdir(own)
        # The right one starts at once and signs in.
        release("1.9.0")
        command(v, "copilot")
        sleep(0.3)
        v.key("Return")
        app.wait("copilot download ok 1.9.0", 10)
        app.wait("dialog Sign in to GitHub Copilot", 10)
        app.wait("copilot status Copilot: sign in")
        sleep(0.3)
        v.shot(str(home / "sign.png"))
        v.key(ALT, "o")
        app.wait("open address https://github.com/login/device", 10)
        app.wait("message Copilot is on, signed in as octocat.", 10)
        wait_for(lambda: (home / "opened").exists(), "no browser")
        assert (home / "opened").read_text() == "https://github.com/login/device\n"
        assert os.access(own / "1.9.0/copilot-language-server", os.X_OK) and os.listdir(own) == ["1.9.0"]
        v.key("End")
        type_text(v, "\nslow = ")
        app.wait("copilot shows «1» +0")
        v.key("Tab")
        app.save()
        assert path.read_text() == "slow = \nslow = 1", path.read_text()
        # A newer one, by its number and not its letters.
        release("1.10.0")
        command(v, "copilot")
        sleep(0.3)
        type_text(v, "update")
        sleep(0.2)
        v.key("Return")
        app.wait("copilot download ok 1.10.0", 10)
        app.wait("copilot account OK", 10, count=2)
        command(v, "copilot")
        sleep(0.3)
        type_text(v, "sign out")
        sleep(0.2)
        v.key("Return")
        app.wait("dialog Sign out of GitHub Copilot?")
        sleep(0.3)
        v.key(ALT, "s")
        app.wait("message Signed out of GitHub Copilot.")
        app.wait("copilot status Copilot: sign in", count=2)
        command(v, "copilot")
        sleep(0.3)
        type_text(v, "turn off copilot")
        sleep(0.2)
        v.key("Return")
        app.wait("dialog Remove Copilot's server too?")
        sleep(0.3)
        v.key(ALT, "r")
        app.wait("message Copilot is off and its server is removed.")
        assert "enabled=false" in ini.read_text() and not own.exists()
        v.key(CTRL, "s")
        v.key(CTRL, "q")
        assert app.process.wait(timeout=10) == 0
    server.shutdown()
    v.env.pop("STC_COPILOT_SERVER")
    print("signing_in: from the question to the first suggestion, and off again")


def projects(v, home):
    program = prepare(v, home, signed=False)
    configure(home, ON.replace("enabled=true\n", f"enabled=true\ncommand={program}\n"))
    for name in ("one", "two"):
        (home / name).mkdir()
        (home / name / "pyproject.toml").write_text("")
        (home / name / "m.py").write_text("")
    with start(v, home, [home / "one/m.py", home / "two/m.py"], "m.py", fresh=True) as app:
        # Not signed in: it says so at the bottom, and asks nothing on its own.
        type_text(v, "slow = ")
        app.wait("copilot status Copilot: sign in", 10)
        assert "dialog" not in app.text()
        (home / "account").write_text("")
        v.key(ALT, "Return")
        app.wait("copilot shows «1» +0")
        v.key(CTRL, "s")
        command(v, "copilot")
        sleep(0.3)
        type_text(v, "turn off in")
        sleep(0.2)
        v.key("Return")
        app.wait("message Copilot is off in")
        app.wait("copilot status Copilot off here")
        app.wait("lsp Copilot stopped")
        before = len(sent(home, "textDocument/didOpen"))
        type_text(v, "\nslow = ")
        sleep(0.6)
        v.key(ALT, "Return")
        app.wait("message Copilot is off in this project.")
        v.key(CTRL, "s")
        v.key(CTRL, "Prior")
        app.wait("copilot status Copilot\n")
        type_text(v, "slow = ")
        app.wait("copilot shows «1» +0", 10, count=2)
        opened = [p["textDocument"]["uri"] for p in sent(home, "textDocument/didOpen")][before:]
        assert opened == [f"file://{home}/one/m.py"], opened
        # Another tab leaves nothing behind.
        v.key(CTRL, "Next")
        app.wait("copilot hides", count=2)
        v.key(CTRL, "Prior")
        v.key(CTRL, "w")
        sleep(0.3)
        v.key("Escape")
        v.key(CTRL, "s")
        sleep(0.2)
        v.key(CTRL, "q")
        assert app.process.wait(timeout=10) == 0
    print("projects: Copilot stays out of the project it is off in")


def out_of_reach(v, home):
    program = prepare(v, home)
    (home / "account").write_text("offline")
    configure(home, ON.replace("enabled=true\n", f"enabled=true\ncommand={program}\n"))
    path = home / "r.py"
    path.write_text("")
    with start(v, home, [path], "r.py", fresh=True) as app:
        type_text(v, "slow = ")
        app.wait("copilot status Copilot !", 10)
        assert "dialog" not in app.text()
        type_text(v, "2")
        v.key("BackSpace")
        sleep(0.5)
        assert len(sent(home, "checkStatus")) == 1, "it asks again at every pause"
        v.key(ALT, "Return")
        app.wait("message GitHub could not be asked about your account: getaddrinfo ENOTFOUND api.github.com.")
        (home / "account").write_text("")
        v.key(ALT, "Return")
        app.wait("copilot shows «1» +0")
        assert app.text().rsplit("copilot status ", 1)[1].startswith("Copilot\n")
        # A program that is no server.
        program.write_text("#!/bin/sh\nexit 3\n")
        os.kill(int(re.findall(r"lsp Copilot started pid=(\d+)", app.text())[-1]), 9)
        app.wait("copilot status Copilot failed", 25)
        v.key(ALT, "Return")
        app.wait("times in three minutes", count=2)
        v.key(CTRL, "s")
        v.key(CTRL, "q")
        assert app.process.wait(timeout=10) == 0
    print("out_of_reach: without GitHub or its server it says so, and tries again")


def off_by_default(v, home):
    prepare(v, home)
    # Even with a server at hand.
    (home / "bin").mkdir(exist_ok=True)
    (home / "fake-copilot").rename(home / "bin/copilot-language-server")
    v.env["PATH"] = f"{home}/bin:" + v.env["PATH"]
    configure(home, "[Python]\ntype_checker=none\nruff=false\n")
    path = home / "o.py"
    path.write_text("")
    with start(v, home, [path], "o.py", fresh=True) as app:
        type_text(v, "slow = ")
        sleep(1)
        assert "opilot" not in app.text(), app.text()[-1500:]
        v.key("Tab")
        app.save()
        assert path.read_text() == "slow =  ", path.read_text()
    assert (home / "copilot.log").read_text() == ""
    print("off_by_default: nothing starts and nothing is sent")


def run():
    only = sys.argv[1:]
    for test in (typing, asked, every_kind, beside_names, beside_changes, signing_in, projects, out_of_reach, off_by_default):
        if only and test.__name__ not in only:
            continue
        with desktop() as (v, home):
            v.env.update(STC_TRACE="1")
            try:
                test(v, home)
            finally:
                if keep := os.environ.get("KEEP_SHOTS"):
                    for shot in home.glob("*.png"):
                        shot.rename(Path(keep) / f"copilot-{test.__name__}-{shot.name}")
    print("Copilot tests passed")


if __name__ == "__main__":
    run()
