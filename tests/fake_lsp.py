#!/usr/bin/env python3
"""A deterministic language server for STC's tests.

It speaks the protocol over stdio with UTF-16 positions unless FAKE_LSP_ENCODING
says utf-8 and STC offers it. It applies STC's incremental changes to its own
copy of each document, writes that copy to FAKE_LSP_DUMP after every change, and
publishes one warning for each "TODO" with the document version. Organize imports
renames the first TODO to DONE with a versioned edit. The uses of a name are
those of the same word, without lines that say "elsewhere". FAKE_LSP_DELAY_MS
delays every reply and notification, as a slow server would.

With the argument "general" it is a server of files that are not Python: it asks
for its settings, completes keys such as fig:one, finds definitions (the first
use of a word) and references, and has more names once "fig:t" is typed. With
"checker" it only finds problems, those that say FIXME, when a file is opened or saved.
"""

import json
import os
import queue
import re
import sys
import threading
import time

ENCODING = os.environ.get("FAKE_LSP_ENCODING", "utf-16")
DELAY = int(os.environ.get("FAKE_LSP_DELAY_MS", "0")) / 1000
DUMP = os.environ.get("FAKE_LSP_DUMP")
LOG = os.environ.get("FAKE_LSP_LOG")
GENERAL, CHECKER = "general" in sys.argv, "checker" in sys.argv
docs = {}  # uri -> [text, version]
encoding = "utf-16"


def log(*parts):
    if LOG:
        with open(LOG, "a") as f:
            print(*parts, file=f)


def read():
    length = None
    while True:
        line = sys.stdin.buffer.readline()
        if not line:
            return None
        line = line.strip()
        if not line:
            break
        name, _, value = line.decode().partition(":")
        if name.lower() == "content-length":
            length = int(value)
    return json.loads(sys.stdin.buffer.read(length))


outbox = queue.Queue()


def write(message):
    body = json.dumps(message, ensure_ascii=False).encode()
    sys.stdout.buffer.write(b"Content-Length: %d\r\n\r\n" % len(body) + body)
    sys.stdout.buffer.flush()


def sender():
    # Each message leaves DELAY after it was produced, in order, so a burst of
    # edits is late by DELAY rather than by DELAY per message.
    while True:
        due, message = outbox.get()
        time.sleep(max(0.0, due - time.monotonic()))
        write(message)


def send(message):
    if DELAY:
        outbox.put((time.monotonic() + DELAY, message))
    else:
        write(message)


if DELAY:
    threading.Thread(target=sender, daemon=True).start()


def units(ch):
    if encoding == "utf-8":
        return len(ch.encode())
    return 2 if ord(ch) > 0xFFFF else 1


def line_starts(text):
    starts = [0]
    i = 0
    while i < len(text):
        c = text[i]
        if c == "\r" and i + 1 < len(text) and text[i + 1] == "\n":
            i += 2
            starts.append(i)
            continue
        i += 1
        if c in "\r\n":
            starts.append(i)
    return starts


def offset(text, position):
    """Protocol position to a string index."""
    starts = line_starts(text)
    line = position["line"]
    if line >= len(starts):
        return len(text)
    i = starts[line]
    left = position["character"]
    while left > 0 and i < len(text) and text[i] not in "\r\n":
        left -= units(text[i])
        i += 1
    if left < 0:
        raise ValueError(f"position {position} splits a character")
    return i


def position(text, index):
    starts = line_starts(text)
    line = max(i for i, s in enumerate(starts) if s <= index)
    return {"line": line, "character": sum(units(c) for c in text[starts[line]:index])}


def publish(uri):
    text, version = docs[uri]
    diagnostics = []
    if CHECKER:
        diagnostics = [{"range": {"start": position(text, m.start()), "end": position(text, m.end())}, "severity": 1, "code": 7,
                        "message": "FIXME left in the text"} for m in re.finditer("FIXME", text)]
    at = -1 if CHECKER else text.find("TODO")
    while at >= 0:
        diagnostics.append({
            "range": {"start": position(text, at), "end": position(text, at + 4)},
            "severity": 2, "code": "todo", "source": "fake", "message": "TODO left in the code",
        })
        at = text.find("TODO", at + 4)
    send({"jsonrpc": "2.0", "method": "textDocument/publishDiagnostics",
          "params": {"uri": uri, "version": version, "diagnostics": diagnostics}})


def dump(uri):
    if DUMP:
        with open(DUMP, "w", encoding="utf-8", newline="") as f:
            f.write(docs[uri][0])


def main():
    global encoding
    while True:
        m = read()
        if m is None:
            return
        method, params = m.get("method"), m.get("params") or {}
        log(method, json.dumps(params, ensure_ascii=False)[:300])
        if "id" in m and method is None:
            log("reply", json.dumps(m.get("result"), ensure_ascii=False))
            continue  # A reply to one of our requests.
        if method == "initialize":
            offered = params["capabilities"].get("general", {}).get("positionEncodings", ["utf-16"])
            encoding = "utf-8" if ENCODING == "utf-8" and "utf-8" in offered else "utf-16"
            send({"jsonrpc": "2.0", "id": m["id"], "result": {
                "serverInfo": {"name": "fake", "version": "1"},
                "capabilities": {
                    "positionEncoding": encoding,
                    "textDocumentSync": {"openClose": True, "change": 2, "save": {}},
                    "hoverProvider": True,
                    "completionProvider": {"triggerCharacters": ["."]},
                    "signatureHelpProvider": {"triggerCharacters": ["(", ","]},
                    "documentFormattingProvider": True,
                    "definitionProvider": True,
                    "documentHighlightProvider": True,
                    "codeActionProvider": True,
                } | ({"completionProvider": {"triggerCharacters": [":", "{"]}, "referencesProvider": True} if GENERAL else {})
                if not CHECKER else {"textDocumentSync": {"openClose": True, "change": 1, "save": {"includeText": True}}}}})
        elif method == "initialized" and GENERAL:
            send({"jsonrpc": "2.0", "id": 900, "method": "workspace/configuration",
                  "params": {"items": [{"section": "fake"}, {"section": "fake.deep.key"}, {"section": "other"}]}})
        elif method == "textDocument/didSave" and CHECKER:
            docs[params["textDocument"]["uri"]][0] = params["text"]
            publish(params["textDocument"]["uri"])
        elif method == "textDocument/didOpen":
            d = params["textDocument"]
            docs[d["uri"]] = [d["text"], d["version"]]
            dump(d["uri"])
            publish(d["uri"])
        elif method == "textDocument/didChange":
            uri = params["textDocument"]["uri"]
            text = docs[uri][0]
            for change in params["contentChanges"]:
                if "range" in change:
                    a = offset(text, change["range"]["start"])
                    b = offset(text, change["range"]["end"])
                    text = text[:a] + change["text"] + text[b:]
                else:
                    text = change["text"]
            docs[uri] = [text, params["textDocument"]["version"]]
            dump(uri)
            if not CHECKER:
                publish(uri)
        elif method == "textDocument/didClose":
            docs.pop(params["textDocument"]["uri"], None)
        elif method == "textDocument/hover":
            p = params["position"]
            send({"jsonrpc": "2.0", "id": m["id"], "result": {
                "contents": {"kind": "markdown", "value": f"**fake** hover at {p['line']}:{p['character']}"}}})
        elif method == "textDocument/completion" and GENERAL:
            text = docs[params["textDocument"]["uri"]][0]
            at = offset(text, params["position"])
            begin = at - len(re.search(r"[\w:]*$", text[:at])[0])
            typed = text[begin:at]
            names = ["fig:one", "fig:only", "forest"] + (["fig:two"] if "t" in typed else [])
            edit = {"start": position(text, begin), "end": position(text, at)}
            items = [{"label": " " + n, "filterText": n, "kind": 18, "textEdit": {"range": edit, "newText": n}} for n in names]
            items.append({"label": "form", "insertTextFormat": 2, "textEdit": {"range": edit, "newText": "form(${1:a}, $2)$0"}})
            send({"jsonrpc": "2.0", "id": m["id"], "result": {"isIncomplete": True, "items": items}})
        elif method in ("textDocument/definition", "textDocument/references") and GENERAL:
            uri = params["textDocument"]["uri"]
            text = docs[uri][0]
            at = offset(text, params["position"])
            word = next((w[0] for w in re.finditer(r"\w+", text) if w.start() <= at <= w.end()), None)
            uses = [{"uri": uri, "range": {"start": position(text, w.start()), "end": position(text, w.end())}}
                    for w in re.finditer(rf"\b{word}\b", text)] if word else []
            send({"jsonrpc": "2.0", "id": m["id"], "result": uses[0] if uses and method.endswith("definition") else uses})
        elif method == "textDocument/completion":
            send({"jsonrpc": "2.0", "id": m["id"], "result": [
                {"label": "fake_alpha", "sortText": "1", "kind": 3, "detail": "def fake_alpha(a: int) -> str",
                 "documentation": "Alpha's words."},
                {"label": "fake_beta", "sortText": "2"},
                {"label": "_private", "sortText": "0"}]})
        elif method == "textDocument/signatureHelp":
            # Every call has the arguments (first: int, second: str = 'x', *rest).
            text = docs[params["textDocument"]["uri"]][0]
            at = offset(text, params["position"])
            active = text[text.rfind("(", 0, at) + 1:at].count(",")
            names = ["first: int", "second: str = 'x'", "*rest"]
            send({"jsonrpc": "2.0", "id": m["id"], "result": {"activeSignature": 0, "signatures": [{
                "label": "(" + ", ".join(names) + ") -> None", "activeParameter": min(active, 2),
                "documentation": "What the call does.\n\nMore of it.", "parameters": [{"label": n} for n in names]}]}})
        elif method == "textDocument/formatting":
            # Removes trailing spaces, as a formatter would.
            uri = params["textDocument"]["uri"]
            text = docs[uri][0]
            edits = []
            starts = line_starts(text) + [len(text) + 1]
            for i in range(len(starts) - 1):
                line = text[starts[i]:starts[i + 1]].rstrip("\r\n")
                stripped = line.rstrip(" ")
                if stripped != line:
                    a, b = starts[i] + len(stripped), starts[i] + len(line)
                    edits.append({"range": {"start": position(text, a), "end": position(text, b)}, "newText": ""})
            send({"jsonrpc": "2.0", "id": m["id"], "result": edits})
        elif method == "textDocument/documentHighlight":
            # The uses of the word, without those in lines that say "elsewhere".
            text = docs[params["textDocument"]["uri"]][0]
            at = offset(text, params["position"])
            word = next(w[0] for w in re.finditer(r"\w+", text) if w.start() <= at <= w.end())
            lines = text.splitlines()
            uses = [(position(text, w.start()), position(text, w.end())) for w in re.finditer(rf"\b{word}\b", text)]
            send({"jsonrpc": "2.0", "id": m["id"], "result": [
                {"range": {"start": a, "end": b}} for a, b in uses if "elsewhere" not in lines[a["line"]]]})
        elif method == "textDocument/definition":
            send({"jsonrpc": "2.0", "id": m["id"], "result": None})
        elif method == "textDocument/codeAction":
            # "Organize imports" renames the first TODO to DONE, with a versioned edit.
            uri = params["textDocument"]["uri"]
            text, version = docs[uri]
            at = text.find("TODO")
            actions = []
            if "source.organizeImports" in params["context"].get("only", []) and at >= 0:
                edit = {"range": {"start": position(text, at), "end": position(text, at + 4)}, "newText": "DONE"}
                actions.append({"title": "Organize imports", "kind": "source.organizeImports", "edit": {
                    "documentChanges": [{"textDocument": {"uri": uri, "version": version}, "edits": [edit]}]}})
            # For its problems: to finish the TODO, and to leave it in peace.
            for d in params["context"]["diagnostics"] if "quickfix" in params["context"].get("only", ["quickfix"]) else []:
                end = {"line": d["range"]["end"]["line"], "character": 10**6}
                for title, span, new in (("Finish it", d["range"], "DONE"), ("Disable for this line", {"start": end, "end": end}, "  # noqa")):
                    actions.append({"title": f"Fake (todo): {title}", "kind": "quickfix", "diagnostics": [d], "edit": {
                        "documentChanges": [{"textDocument": {"uri": uri, "version": version}, "edits": [{"range": span, "newText": new}]}]}})
            send({"jsonrpc": "2.0", "id": m["id"], "result": actions})
        elif method == "shutdown":
            send({"jsonrpc": "2.0", "id": m["id"], "result": None})
        elif method == "exit":
            return
        elif "id" in m:
            send({"jsonrpc": "2.0", "id": m["id"], "error": {"code": -32601, "message": "unsupported"}})


if __name__ == "__main__":
    main()
