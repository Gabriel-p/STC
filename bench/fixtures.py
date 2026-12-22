"""Generate and verify deterministic, disposable benchmark inputs."""

import ast
import hashlib
import json
import random
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE / "fixtures"
MIB = 1024**2


def sized(kind, size, rng):
    tag = "small" if size < MIB else "medium"
    if kind == "py":
        start = f"# STC {tag} Python café αβγ\n# benchmark 42\n"
        end = b"# EOF Python\n"
        fmt = "def sample_{:06d}(x: float) -> float:\n    return x + {}  # café π\n\n"
    else:
        start = f"% STC {tag} LaTeX café αβγ\n% benchmark 42\n\\documentclass{{article}}\n\\begin{{document}}\n"
        end = b"\\end{document}\n% EOF LaTeX\n"
        fmt = "\\section*{{Test {:06d}}}\nSample {} with $x^2$ and text. % café π\n\n"
    data = bytearray(start.encode())
    index = 0
    while True:
        part = fmt.format(index, rng.randrange(100000)).encode()
        if len(data) + len(part) + len(end) > size:
            break
        data.extend(part)
        index += 1
    return data + b"\n" * (size - len(data) - len(end)) + end


def make(root):
    rng = random.Random(42)
    for name in (
        "source",
        "paper/source files",
        "project/.venv",
        "project/build",
        "stress",
        "restore",
    ):
        (root / name).mkdir(parents=True)
    for tag, size in (("small", 100 * 1024), ("medium", 10 * MIB)):
        for kind in ("py", "tex"):
            (root / f"source/{tag}.{kind}").write_bytes(sized(kind, size, rng))
    paper = root / "paper"
    main = [r"\documentclass{article}", r"\begin{document}"]
    for i in range(20):
        main.append(rf"\input{{source files/chapter{i:02}.tex}}")
        chapter = [
            rf"\section{{Chapter {i}}}\label{{sec:{i}}}",
            rf"See Section~\ref{{sec:{(i + 1) % 20}}} and \cite{{key{i * 100:04}}}.",
            r"\[ f(x) = \sum_{i=1}^{n} x_i^2 \]",
        ]
        chapter.extend(
            [
                "A long paragraph about the measurement of stellar brightness. " * 20
                + "\n"
            ]
            * 3
        )
        (paper / f"source files/chapter{i:02}.tex").write_text(
            "\n".join(chapter) + "\n"
        )
    main.extend(
        [r"\bibliographystyle{plain}", r"\bibliography{refs}", r"\end{document}"]
    )
    (paper / "main.tex").write_text("\n".join(main) + "\n")
    (paper / "refs.bib").write_text(
        "".join(
            f"@article{{key{i:04},author={{A. Author}},title={{Paper {i}}},journal={{Journal}},year={{2020}}}}\n"
            for i in range(2000)
        )
    )
    project = root / "project"
    for i in range(500):
        folder = project / f"unit{i:03}"
        folder.mkdir()
        for j in range(100):
            prefix = (
                ("probeq" if j < 20 else "probez") if i == 0 and j < 40 else "module"
            )
            (folder / f"{prefix}_{i:03}_{j:02}.py").write_text(
                f"VALUE = {rng.randrange(10**8)}\n"
            )
    (project / ".gitignore").write_text(".venv/\nbuild/\n")
    (project / ".venv/ignored.py").write_text("# ignored\n")
    (project / "build/ignored.aux").write_text("ignored\n")
    stress = root / "stress"
    with (stress / "large.txt").open("wb") as f:
        block = (b"0123456789abcdef" * 4)[:-1] + b"\n"
        for _ in range(100):
            f.write(block * (MIB // 64))
    (stress / "single.txt").write_bytes(b"x" * MIB)
    (stress / "edits.py").write_bytes(
        ("# café 😀 a\u0301\r\n" + "shared_name = 1\nshared_name = 2\r\n" * 50).encode()
    )
    tabs = []
    for i in range(30):
        name = f"tab{i:02}.py"
        if i != 29:
            (root / "restore" / name).write_text(f"number = {i}\n")
        tabs.append(
            {"path": name, "unsaved_append": "# unsaved\n" if i in (0, 1) else ""}
        )
    (root / "restore/session.json").write_text(
        json.dumps({"active": 0, "tabs": tabs}, indent=2) + "\n"
    )


def manifest(root):
    for file in sorted(root.rglob("*")):
        if not file.is_file() or file == root / "manifest.jsonl":
            continue
        data = file.read_bytes()
        lines = data.count(b"\n") + int(bool(data) and not data.endswith(b"\n"))
        yield (
            json.dumps(
                [
                    file.relative_to(root).as_posix(),
                    len(data),
                    lines,
                    hashlib.sha256(data).hexdigest(),
                ]
            )
            + "\n"
        )


def check(root):
    with (root / "manifest.jsonl").open() as f:
        for record in manifest(root):
            if record != f.readline():
                raise ValueError("Mismatch at " + record.split(",")[0])
        if f.readline():
            raise ValueError("Missing files")
    for name, size in [("small", 102400), ("medium", 10 * MIB)]:
        for ext in ("py", "tex"):
            file = root / f"source/{name}.{ext}"
            if file.stat().st_size != size:
                raise ValueError(file)
            if ext == "py":
                for function in file.read_bytes().split(b"\n\n"):
                    ast.parse(function)
    if len(list((root / "project").glob("unit*/*.py"))) != 50000:
        raise ValueError("Incorrect project size")
    print(
        "Verified", hashlib.sha256((root / "manifest.jsonl").read_bytes()).hexdigest()
    )


if __name__ == "__main__":
    if not ROOT.exists() and "--check" not in sys.argv:
        with tempfile.TemporaryDirectory(dir=HERE) as tmp:
            out = Path(tmp) / "generated"
            make(out)
            with (out / "manifest.jsonl").open("w") as f:
                f.writelines(manifest(out))
            out.rename(ROOT)
    check(ROOT)
