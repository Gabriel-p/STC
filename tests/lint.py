#!/usr/bin/env python3
"""JSON, YAML, JavaScript, CSS and HTML: what is wrong in the first two, folding and comments.

problems types errors into both and corrects them. unchecked has the settings off, a
template and files with comments. taken_over checks that a language server for JSON files
does the checking instead. blocks folds a file of each kind and comments a line of it."""

import re
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from editor import CTRL, desktop, sleep, wait_for  # noqa: E402
from brackets import KEYS, SHIFT  # noqa: E402
from servers import MORE, command, go, last, section, typed  # noqa: E402
from workflow import configure, start  # noqa: E402

MORE |= KEYS | {"*": (SHIFT, "asterisk")}  # typed() knows the brackets and quotes too.

PAGE = """<!DOCTYPE html>
<html>
<head>
  <style>
    p {
      color: red;
    }
  </style>
</head>
<body>
  <p class="big">One &amp; two</p>
  <script>
    function f(a) {
      return a;
    }
  </script>
</body>
</html>
"""


def problems(v, home):
    configure(home)
    data, conf = home / "data.json", home / "conf.yaml"
    data.write_text('{\n  "a": 1\n  "b": [1, 2],\n  "a": 3\n}\n')
    conf.write_text("a: 1\nb:\n  - x\n  - y\n")
    with start(v, home, [data], "data.json", fresh=True) as app:
        app.wait("lint data.json count=2 at= 13-16 28-31")
        app.wait("problems at the bottom ✕ 1  ⚠ 1")
        # The list has them, and a comma takes the first one away.
        v.key("F8")
        app.wait("palette 3 items=2")
        v.key("Escape")
        sleep(0.2)
        go(v, 2)
        v.key("End")
        typed(v, ",")
        app.wait("lint data.json count=1 at= 29-32")
        app.wait("problems at the bottom ✕ 0  ⚠ 1")
        # A new line after a bracket goes further in.
        go(v, 4)
        v.key("End")
        typed(v, ",")
        v.key("Return")
        typed(v, '"c": [')
        v.key("Return")
        typed(v, "1")
        app.wait("count=1 at= 29-32", count=2)
        app.save()
        assert data.read_text().endswith('  "a": 3,\n  "c": [\n    1\n  ]\n}\n'), data.read_text()
        v.key(CTRL, "q")
        assert app.process.wait(timeout=10) == 0
    with start(v, home, [conf], "conf.yaml", fresh=True) as app:
        app.wait("lint conf.yaml count=0")
        go(v, 2)
        typed(v, " ")
        app.wait("lint conf.yaml count=1")
        v.key("BackSpace")
        app.wait("lint conf.yaml count=0", count=2)
        # What is typed under a key goes further in.
        v.key(CTRL, "End")
        typed(v, "c:")
        v.key("Return")
        typed(v, "d: *no")
        app.wait("lint conf.yaml count=1", count=2)
        app.save()
        assert conf.read_text().endswith("c:\n  d: *no"), conf.read_text()
        # As another kind of file nothing is wrong with it.
        command(v, "syntax: plain text")
        wait_for(lambda: last(app, r"^mode (.*)$") == "Plain text", lambda: app.text()[-800:])
    print("problems: errors in JSON and YAML are told while typing, and go once corrected")


def unchecked(v, home):
    configure(home, "\n[JSON]\ncheck_errors=false\n")
    for name, text in {"bad.json": "{,}", "chart.yaml": "{{- if .Values.on }}\na: {{ .Values.a }}\n  b: 1\n{{- end }}\n", "tsconfig.json": "// a\n{}\n"}.items():
        (home / name).write_text(text)
    with start(v, home, [home / "bad.json", home / "chart.yaml"], "chart.yaml", fresh=True) as app:
        app.wait("lint bad.json count=0")
        app.wait("lint chart.yaml count=0")
        settings = home / ".config/stc/settings-user.ini"
        settings.write_text(settings.read_text().replace("check_errors=false", "check_errors=true"))
        app.wait("lint bad.json count=1 at= 1-2", 10)
    with start(v, home, [home / "tsconfig.json"], "tsconfig.json", name="second", fresh=True) as app:
        app.wait("lint tsconfig.json count=0")
    print("unchecked: nothing is told with the setting off, in templates and about comments where they belong")


def taken_over(v, home):
    configure(home, section("fake", ".json"))
    path = home / "one.json"
    path.write_text('{"TODO": 1,}\n')
    with start(v, home, [path], "one.json", fresh=True) as app:
        app.wait("diagnostics one.json server=0 count=1", 10)
        app.wait("python status fake   ✕ 0  ⚠ 1")
        go(v, 1)
        typed(v, " ")
        sleep(0.8)
        app.wait("lint one.json count=0")
        assert last(app, r"^python status (.*)$") == "fake   ✕ 0  ⚠ 1", app.text()[-1500:]
    print("taken_over: with a language server only its problems are shown")


def blocks(v, home):
    configure(home)
    files = {
        "a.json": ('{\n  "a": [\n    1\n  ],\n  "b": 2\n}\n', 2, "2", '  // "a": ['),
        "a.yaml": ("a:\n  - b: 1\n    c: 2\nd:\n- 1\n- 2\n", 4, "4", "# d:"),
        "a.js": ("function f() {\n  if (1) {\n    g();\n  } else {\n    h();\n  }\n}\n", 4, "4", "  // } else {"),
        "a.css": ("p {\n  top: 0;\n}\n", 1, "1", "/* p { */"),
        "a.html": (PAGE, 13, "13", "    // function f(a) {"),
    }
    for name, (text, line, folded, comment) in files.items():
        path = home / name
        path.write_text(text)
        with start(v, home, [path], name, fresh=True, name=name.replace(".", "")) as app:
            app.wait("menus filled")
            go(v, line)
            command(v, "view: fold")
            wait_for(lambda: last(app, r"^folds (.*)$") == folded, lambda: f"{name}: {app.text()[-900:]}")
            command(v, "view: unfold all")
            wait_for(lambda: last(app, r"^folds (.*)$") == "none", lambda: f"{name}: {app.text()[-900:]}")
            go(v, line)
            v.key(CTRL, "slash")
            app.save()
            assert path.read_text().splitlines()[line - 1] == comment, (name, path.read_text())
            v.key(CTRL, "slash")
            app.save()
            assert path.read_text() == text, (name, path.read_text())
            assert not re.search(r"CRITICAL|WARNING \*\*", app.text()), app.text()[-1500:]
    print("blocks: JSON, YAML, JavaScript, CSS and HTML fold, and a line of each can be commented")


TESTS = [problems, unchecked, taken_over, blocks]


def run():
    only = sys.argv[1:]
    for test in TESTS:
        if only and test.__name__ not in only:
            continue
        with desktop() as (v, home):
            v.env.update(STC_TRACE="1")
            test(v, home)
    print("Tests of JSON, YAML and web files passed")


if __name__ == "__main__":
    run()
