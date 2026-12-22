"""Time local LSP responses on ASteCA without writing any source file.

Run with python3 python_lsp.py /path/to/asteca. Requires Node on PATH,
ty and the PyPI pyright distribution in the project's .venv on Linux.
Outputs one JSON record per server run. Times include server-side delays.
"""

import json
import os
import signal
import subprocess
import sys
from pathlib import Path
from time import perf_counter

ROOT = Path(sys.argv[1]).resolve()
VENV = ROOT / ".venv"
FILE = ROOT / "asteca/synthetic.py"
URI = FILE.as_uri()
PYRIGHT = next(VENV.glob("lib/python*/site-packages/pyright/dist/langserver.index.js"))
COMMANDS = {
    "ty": [VENV / "bin/ty", "server"],
    "pyright": ["node", PYRIGHT, "--stdio"],
}
SOURCE = (
    FILE.read_text(encoding="utf-8")
    + "\n\n_stc_test_array = np.array([1, 2])\n_stc_test_array.me\n"
)
LINE = SOURCE.count("\n")
ERROR = '_stc_test_int: int = "incorrect"\n'
FOLDER = {"name": ROOT.name, "uri": ROOT.as_uri()}


def send(proc, method, params, **extra):
    message = {"method": method, "params": params, **extra}
    if not method:
        message = extra
    data = json.dumps({"jsonrpc": "2.0", **message}).encode()
    proc.stdin.write(f"Content-Length: {len(data)}\r\n\r\n".encode() + data)
    proc.stdin.flush()


def receive(proc, match):
    while True:
        headers = {}
        while (line := proc.stdout.readline()) != b"\r\n":
            if not line:
                raise RuntimeError("Server disconnected")
            key, val = line.decode().split(":", 1)
            headers[key.lower()] = val.strip()
        msg = json.loads(proc.stdout.read(int(headers["content-length"])))
        if "method" in msg and "id" in msg:
            result = None
            if msg["method"] == "workspace/workspaceFolders":
                result = [FOLDER]
            elif msg["method"] == "workspace/configuration":
                result = [None for _ in msg["params"]["items"]]
            send(proc, None, None, id=msg["id"], result=result)
        elif match(msg):
            return msg


def error_at(line):
    def matches(msg):
        if msg.get("method") != "textDocument/publishDiagnostics":
            return False
        params = msg["params"]
        return params["uri"] == URI and any(
            d["range"]["start"]["line"] == line
            and d.get("code") in {"invalid-assignment", "reportAssignmentType"}
            for d in params["diagnostics"]
        )

    return matches


def elapsed(start):
    return round((perf_counter() - start) * 1000, 3)


def run(name, edits):
    env = dict(
        os.environ, VIRTUAL_ENV=str(VENV), PATH=f"{VENV}/bin:" + os.environ["PATH"]
    )
    start = perf_counter()
    proc = subprocess.Popen(
        COMMANDS[name], cwd=ROOT, env=env, stdin=subprocess.PIPE, stdout=subprocess.PIPE
    )
    try:
        send(
            proc,
            "initialize",
            {
                "initializationOptions": {
                    "configuration": {
                        "environment": {"python": str(VENV), "python-version": "3.14"}
                    }
                }
                if name == "ty"
                else {},
                "processId": os.getpid(),
                "rootUri": ROOT.as_uri(),
                "workspaceFolders": [FOLDER],
                "capabilities": {
                    "workspace": {"workspaceFolders": True},
                    "textDocument": {
                        "completion": {
                            "completionItem": {
                                "snippetSupport": True,
                                "resolveSupport": {
                                    "properties": [
                                        "documentation",
                                        "detail",
                                        "additionalTextEdits",
                                    ]
                                },
                            }
                        },
                        "publishDiagnostics": {"versionSupport": True},
                    },
                },
            },
            id=1,
        )
        caps = receive(proc, lambda m: m.get("id") == 1)["result"]["capabilities"]
        sync = caps["textDocumentSync"]
        if isinstance(sync, dict):
            sync = sync["change"]
        send(proc, "initialized", {})
        if name == "pyright":
            send(
                proc,
                "workspace/didChangeConfiguration",
                {
                    "settings": {
                        "python": {
                            "pythonPath": str(VENV / "bin/python"),
                            "analysis": {
                                "typeCheckingMode": "standard",
                                "diagnosticMode": "openFilesOnly",
                            },
                        }
                    }
                },
            )
        send(
            proc,
            "textDocument/didOpen",
            {
                "textDocument": {
                    "uri": URI,
                    "version": 1,
                    "languageId": "python",
                    "text": SOURCE + ERROR,
                }
            },
        )
        first = receive(proc, error_at(LINE))
        result = {
            "server": name,
            "first_ms": elapsed(start),
            "edit_ms": [],
            "completion_ms": [],
            "sync": sync,
            "initial_codes": [d.get("code") for d in first["params"]["diagnostics"]],
        }
        for i in range(edits):
            offset = 1 - i % 2
            pos = {"line": LINE, "character": 0}
            change = {
                "range": {
                    "start": pos,
                    "end": {"line": LINE + 1 - offset, "character": 0},
                },
                "text": "\n" * offset,
            }
            if sync != 2:
                change = {"text": SOURCE + "\n" * offset + ERROR}
            start = perf_counter()
            send(
                proc,
                "textDocument/didChange",
                {
                    "textDocument": {"uri": URI, "version": i + 2},
                    "contentChanges": [change],
                },
            )
            receive(proc, error_at(LINE + offset))
            result["edit_ms"].append(elapsed(start))
            start = perf_counter()
            send(
                proc,
                "textDocument/completion",
                {
                    "textDocument": {"uri": URI},
                    "context": {"triggerKind": 1},
                    "position": {
                        "line": LINE - 1,
                        "character": len("_stc_test_array.me"),
                    },
                },
                id=i + 2,
            )
            items = receive(proc, lambda m, expected=i + 2: m.get("id") == expected)[
                "result"
            ]
            result["completion_ms"].append(elapsed(start))
            if isinstance(items, dict):
                items = items["items"]
            if not items or not any(item["label"] == "mean" for item in items):
                raise RuntimeError(f"{name} failed to complete ndarray.mean")
        send(proc, "shutdown", None, id=999)
        receive(proc, lambda m: m.get("id") == 999)
        send(proc, "exit", None)
        proc.wait(timeout=4)
        return result
    finally:
        if proc.poll() is None:
            proc.kill()
            proc.wait()


def timeout(*args):
    raise TimeoutError("No matching server result within the run budget")


signal.signal(signal.SIGALRM, timeout)
for iteration in range(int(sys.argv[2]) if len(sys.argv) > 2 else 4):
    for server in list(COMMANDS)[:: (-1 if iteration % 2 else 1)]:
        signal.alarm(90)
        print(json.dumps(run(server, 3)), flush=True)
        signal.alarm(0)
