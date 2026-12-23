"""Closing brackets and quotes while typing, and underlining the pair at the caret.

Runs every test, or those named on the command line.
"""

import re
import sys

from latex import KEYS as TEX_KEYS
from latex import latex_settings
from workflow import ALT, CTRL, SHIFT, configure, desktop, sleep, start, wait_for

KEYS = TEX_KEYS | {
    "[": ("bracketleft",),
    "]": ("bracketright",),
    "(": (SHIFT, "parenleft"),
    ")": (SHIFT, "parenright"),
    '"': (SHIFT, "quotedbl"),
    "'": ("apostrophe",),
    "`": ("grave",),
    "$": (SHIFT, "dollar"),
    "#": (SHIFT, "numbersign"),
    "=": ("equal",),
    "<": ("Left",),
    ">": ("Right",),
    "^": ("BackSpace",),
}


def keys(v, text):
    for ch in text:
        v.key(*KEYS.get(ch, (ch,)))
    sleep(0.12)


def typed(app, path, cases):
    """Types each case into the emptied file and compares what was saved."""
    v = app.v
    for case, expected in cases:
        v.key(CTRL, "a")
        v.key("Delete")
        keys(v, case)
        app.save()
        actual = path.read_text()
        assert actual == expected, (case, actual, expected)


def python(v, home):
    """In Python: pairs, skipping over, strings, prefixes, docstrings and comments."""
    configure(home)
    (home / ".config/stc/settings-user.ini").write_text("[editor]\n[Python]\ntype_checker=none\nruff=false\n")
    f = home / "a.py"
    f.write_text("")
    with start(v, home, [f], "a.py", fresh=True) as app:
        typed(app, f, [
            ("f(x", "f(x)"),
            ("f(x)y", "f(x)y"),
            ("a[(1", "a[(1)]"),
            ("a[(1)]=2", "a[(1)]=2"),
            ("{^x", "x"),
            ("f(^", "f"),
            ("x<(", "(x"),  # No room before a word.
            (")", ")"),
            ('"a', '"a"'),
            ('"a"', '"a"'),
            ("'a',", "'a',"),
            ('f"a', 'f"a"'),
            ("x'", "x'"),  # Not a prefix.
            ('"it\'s', '"it\'s"'),
            ("# don't (a", "# don't (a)"),
            ('"""a', '"""a"""'),
            ('"""a"""', '"""a"""'),
            ('"a\\"b', '"a\\"b"'),
            ("''", "''"),
            ('"^', ""),
        ])
        # One undo step, and the caret between the brackets.
        v.key(CTRL, "a")
        v.key("Delete")
        keys(v, "f(")
        v.key(CTRL, "z")
        app.save()
        assert f.read_text() == "f", f.read_text()
        # Enter opens the pair up.
        typed(app, f, [("f(\nx", "f(\n    x\n)"), ("    d=[{\n1", "    d=[{\n        1\n    }]")])
        # Over a selection, and for two carets.
        v.key(CTRL, "a")
        v.key("Delete")
        keys(v, "one\ntwo\n")
        v.key(CTRL, "Home")
        v.key(SHIFT, "End")
        keys(v, "(")
        app.save()
        assert f.read_text() == "(one)\ntwo\n", f.read_text()
        keys(v, "[")
        app.save()
        assert f.read_text() == "([one])\ntwo\n", f.read_text()
        keys(v, "'")
        v.key(CTRL, "Home")
        v.key(ALT, SHIFT, "Down")
        keys(v, "")
        v.key("End")
        keys(v, "{'k")
        app.save()
        assert f.read_text() == "(['one']){'k'}\ntwo{'k'}\n", f.read_text()
        keys(v, "'}^^^^^")
        app.save()
        assert f.read_text() == "(['one'])\ntwo\n", f.read_text()
        # Pasted text stays as it is.
        v.key(CTRL, "a")
        keys(v, "(")
        v.key(CTRL, "x")
        v.key(CTRL, "a")
        v.key(CTRL, "v")
        app.save()
        assert f.read_text().count("(") == 1, f.read_text()
    print("python: pairs, skips, strings, Enter, selections, carets, undo and paste")


def latex(v, home):
    """In LaTeX: braces and dollar signs, not escaped ones, with the citation list still working."""
    latex_settings(home)
    f = home / "a.tex"
    f.write_text("")
    (home / "refs.bib").write_text("@book{knuth84,\n  title = {TeX},\n  year = 1984,\n}\n")
    with start(v, home, [f], "a.tex", fresh=True) as app:
        typed(app, f, [
            ("\\emph{a", "\\emph{a}"),
            ("\\emph{a} b", "\\emph{a} b"),
            ("\\{a", "\\{a"),
            ("$x", "$x$"),
            ("$x$ y", "$x$ y"),
            ("\\$x", "\\$x"),
            ("$$x", "$$x"),
            ("don't \"x", "don't \"x"),
        ])
        v.key(CTRL, "a")
        v.key("Delete")
        keys(v, "\\begin{itemiz")
        app.wait("completion items=")
        sleep(0.4)
        v.key("Return")
        sleep(0.2)
        app.save()
        text = f.read_text()
        assert text.startswith("\\begin{itemize}") and text.count("}") == 2, text
    print("latex: braces, dollars, escapes and \\begin")


def markdown(v, home):
    configure(home)
    f = home / "a.md"
    f.write_text("")
    with start(v, home, [f], "a.md", fresh=True) as app:
        typed(app, f, [
            ("`a", "`a`"),
            ("`a` b", "`a` b"),
            ("```x", "```x"),
            ("don't", "don't"),
            ("[a](b", "[a](b)"),
            ('say "a', 'say "a"'),
        ])
    print("markdown: code, links and apostrophes")


def off(v, home):
    configure(home, "auto_match_enabled=false\nmatch_brackets=false\n")
    f = home / "a.txt"
    f.write_text("")
    with start(v, home, [f], "a.txt", fresh=True) as app:
        typed(app, f, [("f(x", "f(x"), ('"a', '"a'), ("(\n", "(\n"), ("()^", "(")])
        assert not re.search(r"^brackets \d", app.text(), re.M), "underlined although it is off"
    print("off: both settings turn it off")


def highlight(v, home):
    """The pair beside the caret, or else around it; brackets in strings and comments do not count."""
    configure(home)
    (home / ".config/stc/settings-user.ini").write_text("[editor]\n[Python]\ntype_checker=none\nruff=false\n")
    text = "f(a, [b, ')'], x)  # )\ny = 1\n" + "z = 2\n" * 3
    f = home / "a.py"
    f.write_text(text)
    with start(v, home, [f], "a.py", fresh=True) as app:
        def pair():
            found = re.findall(r"^brackets (-?\d+) (-?\d+)$", app.text(), re.M)
            return tuple(map(int, found[-1])) if found else (-1, -1)

        def expect(a, b):
            wait_for(lambda: pair() == (a, b), lambda: (pair(), (a, b)))

        v.key(CTRL, "Home")
        sleep(0.2)
        expect(-1, -1)
        outer, inner = (1, text.index(", x") + 3), (text.index("["), text.index("], "))
        v.key("Right")
        expect(*outer)
        for _ in range(2):
            v.key("Right")
        expect(*outer)
        for _ in range(4):
            v.key("Right")
        expect(*inner)
        before = v.pixels((420, 60, 400, 40))
        v.key("Down")
        expect(-1, -1)
        wait_for(lambda: v.pixels((420, 60, 400, 40)) != before, "nothing was drawn")
        v.key("Up")
        # Typing moves the pair along.
        v.key("Home")
        keys(v, "(")
        v.key("Right")
        v.key("Right")
        expect(outer[0] + 1, outer[1] + 1)
    print("highlight: beside, around, none, and after an edit")


TESTS = [python, latex, markdown, off, highlight]


def run():
    wanted = set(sys.argv[1:])
    for test in TESTS:
        if wanted and test.__name__ not in wanted:
            continue
        with desktop() as (v, home):
            v.env.update(STC_TRACE="1")
            print(test.__name__, flush=True)
            test(v, home)
    print("Bracket tests passed")


if __name__ == "__main__":
    run()
