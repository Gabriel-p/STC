#!/usr/bin/env python3
"""Stands for GitHub's copilot-language-server in STC's tests.

The account is the file FAKE_COPILOT_ACCOUNT: signed in while it exists, and
out of reach while it says offline. Every
message goes to FAKE_COPILOT_LOG as a line of JSON. What it suggests depends on
the line of the caret, and on the one before when that line is blank.
FAKE_COPILOT_DELAY_MS makes it wait before it answers.
"""

import json
import os
import sys
import time

LOG, ACCOUNT = os.environ["FAKE_COPILOT_LOG"], os.environ["FAKE_COPILOT_ACCOUNT"]
DELAY = int(os.environ.get("FAKE_COPILOT_DELAY_MS", "0")) / 1000
BODY = '    """Of a circle."""\n    square = r * r\n\n    return 3 * square'
# The line before the caret: the whole lines suggested, with all of it replaced.
ANSWERS = {
    "total = su": ["total = sum(values)", "total = sum(values) / 2", "wrong"],
    "print(": ['print("hello", end="")'],
    "call(": ["call(\n    first,\n    second,\n)"],
    "\tname = ": ["\tname = 'ñandú 🙂'"],
    "text = 'ñandú 🙂' + ": ["text = 'ñandú 🙂' + other"],
    "slow = ": ["slow = 1"],
    "We found ": ["We found " + "that the stars of the cluster " * 6 + "are old."],
}
docs = {}


def read():
    length = 0
    while line := sys.stdin.buffer.readline().strip():
        name, _, value = line.decode().partition(":")
        if name.lower() == "content-length":
            length = int(value)
    return json.loads(sys.stdin.buffer.read(length)) if length else None


def send(**message):
    body = json.dumps({"jsonrpc": "2.0", **message}, ensure_ascii=False).encode()
    sys.stdout.buffer.write(b"Content-Length: %d\r\n\r\n" % len(body) + body)
    sys.stdout.buffer.flush()


def status():
    kind = "Normal" if os.path.exists(ACCOUNT) else "Error"
    send(method="didChangeStatus", params={"busy": False, "kind": kind, "message": "" if kind == "Normal" else "You are not signed into GitHub."})


def account():
    return {"status": "OK", "user": "octocat"} if os.path.exists(ACCOUNT) else {"status": "NotSignedIn"}


def units(text):
    return len(text.encode("utf-16-le")) // 2


def suggest(params):
    lines = docs[params["textDocument"]["uri"]][0].replace("\r\n", "\n").split("\n")
    row, column = params["position"]["line"], params["position"]["character"]
    line = lines[row]
    before = line.encode("utf-16-le")[:2 * column].decode("utf-16-le")
    if before == "    " and row and lines[row - 1] == "def area(r):":
        texts = [BODY]
    else:
        texts = ANSWERS.get(before, [])
    if params["context"]["triggerKind"] == 2:
        texts = texts[:1]
    span = {"start": {"line": row, "character": 0}, "end": {"line": row, "character": units(line)}}
    return [{"insertText": t, "range": span, "command": {"title": "Taken", "command": "github.copilot.didAcceptCompletionItem", "arguments": [f"id{i}"]}}
            for i, t in enumerate(texts)]


def main():
    while m := read():
        with open(LOG, "a") as f:
            f.write(json.dumps(m, ensure_ascii=False) + "\n")
        method, params, number = m.get("method"), m.get("params") or {}, m.get("id")
        if method == "initialize":
            send(id=number, result={"serverInfo": {"name": "fake", "version": "1"}, "capabilities": {
                "textDocumentSync": {"openClose": True, "change": 2}, "inlineCompletionProvider": {}}})
        elif method == "initialized":
            send(id=900, method="workspace/configuration", params={"items": [{"section": "github.copilot"}, {"section": "telemetry"}]})
            status()
        elif method == "textDocument/didOpen":
            docs[params["textDocument"]["uri"]] = [params["textDocument"]["text"], params["textDocument"]["version"]]
        elif method == "textDocument/didChange":
            docs[params["textDocument"]["uri"]] = [params["contentChanges"][0]["text"], params["textDocument"]["version"]]
        elif method == "textDocument/didClose":
            del docs[params["textDocument"]["uri"]]
        elif method == "textDocument/inlineCompletion":
            assert docs[params["textDocument"]["uri"]][1] == params["textDocument"]["version"]
            time.sleep(DELAY)
            if os.path.exists(ACCOUNT):
                send(id=number, result={"items": suggest(params)})
            else:
                send(id=number, error={"code": 1000, "message": "Not authenticated: NotSignedIn"})
        elif method == "checkStatus":
            if os.path.exists(ACCOUNT) and open(ACCOUNT).read() == "offline":
                send(id=number, error={"code": -32603, "message": "getaddrinfo ENOTFOUND api.github.com"})
            else:
                send(id=number, result=account())
        elif method == "signIn":
            send(id=number, result={"status": "PromptUserDeviceFlow", "userCode": "ABCD-1234", "verificationUri": "https://github.com/login/device",
                                    "command": {"command": "github.copilot.finishDeviceFlow", "title": "Sign in", "arguments": []}})
        elif method == "signOut":
            os.remove(ACCOUNT)
            send(id=number, result={"status": "NotSignedIn"})
            status()
        elif method == "workspace/executeCommand" and params["command"] == "github.copilot.finishDeviceFlow":
            send(id=901, method="window/showDocument", params={"uri": "https://github.com/login/device", "external": True})
            open(ACCOUNT, "w").close()
            send(id=number, result=account())
            status()
        elif method == "exit":
            return
        elif number is not None and method:
            send(id=number, result=None)


if __name__ == "__main__":
    main()
