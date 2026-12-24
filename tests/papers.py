"""Add Citation, and the previews of formulas and figures.

Run with `python3 tests/papers.py [test ...]`. A server in this process stands
for doi.org, arXiv and ADS: nothing here leaves the computer.
"""

import json
import re
import shutil
import struct
import sys
import threading
import zlib
from http.server import BaseHTTPRequestHandler, HTTPServer
from pathlib import Path
from urllib.parse import unquote

from blocks import goto, put_clipboard
from editor import CTRL, clock, desktop, sleep, wait_for
from project import command
from workflow import configure, start, type_text

ENTRY = "@article{Perren_2015, title={{Automated} cluster analysis}, volume={576}, DOI={10.1051/0004-6361/201424946}, author={Perren, G. I.}, year={2015} }"
TEX = """\\documentclass{article}
\\newcommand{\\msun}{M_\\odot}
\\begin{document}
As in \\citep{old} and

The mass is $m = 3\\,\\msun$ here.
\\begin{equation}
  \\label{eq:a}
  a = \\frac{b}{c}
\\end{equation}
\\includegraphics[width=3cm]{figures/plot}
\\includegraphics{lost}
$\\nosuch$
\\bibliography{refs}
\\end{document}
"""


class Papers(BaseHTTPRequestHandler):
    asked = []

    def answer(self, code, text):
        self.send_response(code)
        self.end_headers()
        self.wfile.write(text.encode())

    def do_GET(self):
        path = unquote(self.path)
        Papers.asked.append((path, dict(self.headers)))
        if path == "/10.1051/0004-6361/201424946":
            return self.answer(200, ENTRY)
        if path == "/bibtex/1408.4803":
            return self.answer(200, "@misc{perren2014,\n title={Automated cluster analysis},\n eprint={1408.4803},\n year={2014}\n}")
        self.answer(404, "nothing")

    def do_POST(self):
        body = self.rfile.read(int(self.headers["Content-Length"])).decode()
        Papers.asked.append((self.path, dict(self.headers)))
        code = json.loads(body)["bibcode"][0]
        self.answer(200, json.dumps({"export": "@ARTICLE{%s,\n author = {{Perren}, G.~I.},\n year = 2015,\n adsurl = {https://ui.adsabs.harvard.edu/abs/%s}\n}\n" % (code, code)}))

    def log_message(self, *args):
        pass


def server(v):
    Papers.asked = []
    s = HTTPServer(("127.0.0.1", 0), Papers)
    threading.Thread(target=s.serve_forever, daemon=True).start()
    v.env["STC_CITATION_SERVER"] = f"http://127.0.0.1:{s.server_port}"
    return s


def ask(v, app, text=None):
    count = app.text().count("prompt Add Citation")
    v.key(CTRL, "k")
    v.key(CTRL, "c")
    app.wait("prompt Add Citation", count=count + 1)
    sleep(0.3)
    if text is not None:
        type_text(v, text)
    v.key("Return")


def citations(v, home):
    """From a DOI, arXiv and ADS, once each, at the caret or into the citation around it."""
    configure(home)
    settings = home / ".config/stc/settings-user.ini"
    tex, bib = home / "paper.tex", home / "refs.bib"
    tex.write_text(TEX)
    bib.write_text("@book{old,\n  year = 1999\n}")
    s = server(v)
    with start(v, home, [tex], "paper.tex", fresh=True) as app:
        sleep(0.4)
        put_clipboard(v, "https://doi.org/10.1051/0004-6361/201424946")
        goto(v, 5)
        ask(v, app)  # The clipboard has it.
        app.wait("citation added Perren_2015", timeout=15)
        app.save()
        assert "\\citep{old} and\n\\citep{Perren_2015}\nThe mass" in tex.read_text(), tex.read_text()
        text = bib.read_text()
        assert text.startswith("@book{old,\n  year = 1999\n}\n\n@article{Perren_2015,\n") and text.endswith("}\n"), text
        # Again: it is there, and nobody is asked.
        count = len(Papers.asked)
        goto(v, 4)
        for _ in range(13):
            v.key("Right")  # In \citep{old}.
        ask(v, app)
        app.wait("message Perren_2015 is in refs.bib already")
        app.save()
        assert "\\citep{old,Perren_2015} and" in tex.read_text(), tex.read_text()
        assert len(Papers.asked) == count and bib.read_text() == text
        put_clipboard(v, "")
        goto(v, 5)
        v.key("End")
        ask(v, app, "arXiv:1408.4803")
        app.wait("citation added perren2014", timeout=15)
        ask(v, app, "10.1234/none")
        app.wait("message Could not add 10.1234/none: there is no entry for it", timeout=15)
        ask(v, app, "words")
        app.wait("message That is no DOI")
        put_clipboard(v, "2015A&A...576A...6P")
        ask(v, app)
        app.wait("message ADS asks for a token")
        assert all("perren" not in str(h).lower() and h.get("User-Agent") == "bibtex-client/1.0" for _, h in Papers.asked), Papers.asked
        # The bibliography is open, with something not saved: it stays so.
        app.save()
        v.key(CTRL, "q")
        app.process.wait(timeout=10)
    settings.write_text("[LaTeX]\nads_token=secret123\n")
    with start(v, home, [tex, bib], "refs.bib", fresh=True) as app:
        sleep(0.4)
        type_text(v, "x")
        before = bib.read_text()
        v.key(CTRL, "Prior")
        sleep(0.3)
        goto(v, 1)
        v.key("End")
        put_clipboard(v, "https://ui.adsabs.harvard.edu/abs/2015A%26A...576A...6P/abstract")
        ask(v, app)
        app.wait("citation added", timeout=15)
        sleep(0.3)
        assert Papers.asked[-1][1].get("Authorization") == "Bearer secret123"
        assert bib.read_text() == before
        v.key(CTRL, "Next")
        sleep(0.3)
        app.save()
        assert "@article{2015A&A...576A...6P," in bib.read_text(), bib.read_text()
    s.shutdown()


def png(path, width, height):
    rows = b"".join(b"\0" + b"\x20\x60\xc0" * width for _ in range(height))
    part = lambda kind, data: struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))
    path.write_bytes(b"\x89PNG\r\n\x1a\n" + part(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)) +
                     part(b"IDAT", zlib.compress(rows)) + part(b"IEND", b""))


def previews(v, home):
    """Formulas and figures at the caret and under the pointer, each made once."""
    if not shutil.which("pdflatex") or not shutil.which("pdftocairo"):
        return print("previews: skipped, without pdflatex or pdftocairo")
    configure(home)
    f = home / "paper.tex"
    f.write_text(TEX)
    (home / "figures").mkdir()
    png(home / "figures/plot.png", 1200, 300)
    with start(v, home, [f], "paper.tex", fresh=True) as app:
        sleep(0.5)

        def shown(what, line, right):
            goto(v, line)
            for _ in range(right):
                v.key("Right")
            count = app.text().count("preview shown")
            command(v, "show type and documentation")
            app.wait("preview shown", timeout=15, count=count + 1)
            assert re.findall(r"preview shown (.*)", app.text())[-1] == what, app.text()[-600:]

        shown("picture", 6, 15)
        shown("picture", 9, 4)
        made = app.text().count("preview made")
        assert made == 2
        shown("picture", 6, 16)
        assert app.text().count("preview made") == 2  # It was kept.
        shown("picture", 11, 5)
        shown("lost was not found.", 12, 5)
        shown("Undefined command \\nosuch", 13, 3)
        goto(v, 1)
        command(v, "show type and documentation")
        app.wait("message There is no name, formula or figure")
        # Under the pointer: the figure's line, then away.
        count = app.text().count("preview shown")
        for i in range(6):
            v.move(420 + i, 48 + 22 * 10)
            sleep(0.03)
        app.wait("preview shown picture", timeout=5, count=count - 1)
        closed = app.text().count("hover closed")
        v.move(600, 540)
        app.wait("hover closed", count=closed + 1)
        leftover = list(Path("/tmp").glob("stc-preview-*"))
        assert not leftover, leftover


TESTS = [citations, previews]


def run():
    names = sys.argv[1:]
    for test in TESTS:
        if names and test.__name__ not in names:
            continue
        with desktop() as (v, home):
            begin = clock()
            v.env.update(STC_TRACE="1")
            test(v, home)
            print(f"{test.__name__}: passed in {clock() - begin:.1f} s", flush=True)


if __name__ == "__main__":
    run()
