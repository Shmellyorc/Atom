"""A small protocol client shared by integration tests and latency measurements."""

import json
from pathlib import Path
import queue
import subprocess
import threading
import time


class Client:
    def __init__(self, executable, settings=None, arguments=("--stdio",)):
        self.process = subprocess.Popen([str(Path(executable).resolve()), *arguments],
                                        stdin=subprocess.PIPE, stdout=subprocess.PIPE)
        self.inbox = queue.Queue()
        self.messages = []
        self.settings = settings or {}
        self.serial = 0
        self.thread = threading.Thread(target=self.read, daemon=True)
        self.thread.start()

    def __enter__(self):
        return self

    def __exit__(self, *_):
        if self.process.poll() is None:
            self.process.kill()
        self.process.wait(timeout=10)
        self.process.stdin.close()
        self.thread.join(timeout=10)
        self.process.stdout.close()

    def read(self):
        try:
            while line := self.process.stdout.readline():
                assert line.startswith(b"Content-Length: "), line
                size = int(line.split(b":", 1)[1])
                assert self.process.stdout.readline() == b"\r\n"
                self.inbox.put(json.loads(self.process.stdout.read(size)))
            self.inbox.put(EOFError("AtomLS closed stdout"))
        except Exception as error:
            self.inbox.put(error)

    @staticmethod
    def frame(message):
        body = json.dumps({"jsonrpc": "2.0", **message}, ensure_ascii=False).encode()
        return f"Content-Length: {len(body)}\r\n\r\n".encode() + body

    def raw(self, data):
        self.process.stdin.write(data)
        self.process.stdin.flush()

    def send(self, **message):
        self.raw(self.frame(message))

    def wait(self, predicate, timeout=8):
        deadline = time.monotonic() + timeout
        for i, message in enumerate(self.messages):
            if predicate(message):
                return self.messages.pop(i)
        while True:
            item = self.inbox.get(timeout=max(0, deadline - time.monotonic()))
            if isinstance(item, Exception):
                raise item
            if "method" in item and "id" in item:
                result = [self.settings] if item["method"] == "workspace/configuration" else None
                self.send(id=item["id"], result=result)
            elif predicate(item):
                return item
            else:
                self.messages.append(item)

    def request(self, method, params=None, error=None, identifier=None):
        self.serial += 1
        identifier = self.serial if identifier is None else identifier
        self.send(method=method, params=params or {}, id=identifier)
        reply = self.wait(lambda item: "id" in item and item["id"] == identifier)
        if error is not None:
            assert reply.get("error", {}).get("code") == error, reply
            return reply["error"]
        assert "result" in reply, reply
        return reply["result"]

    def notify(self, method, **params):
        self.send(method=method, params=params)

    def start(self, root=None, enc="utf-16", index=True):
        initialization = {
            "initializationOptions": {"atom": {"indexing": {"enabled": index}, **self.settings}},
            "capabilities": {
                "general": {"positionEncodings": [enc, "utf-16"]},
                "workspace": {"workspaceEdit": {"documentChanges": True}},
                "textDocument": {
                    "completion": {"completionItem": {"snippetSupport": True}},
                    "rename": {"prepareSupport": True},
                    "publishDiagnostics": {"versionSupport": True, "relatedInformation": True},
                    "documentSymbol": {"hierarchicalDocumentSymbolSupport": True},
                },
            },
        }
        if root:
            initialization["rootUri"] = root.as_uri()
        result = self.request("initialize", initialization)
        assert result["capabilities"]["positionEncoding"] == enc
        self.notify("initialized")
        return result

    def stop(self):
        self.request("shutdown")
        self.notify("exit")
        assert self.process.wait(timeout=10) == 0

    def open(self, uri, text, version=1):
        self.notify("textDocument/didOpen", textDocument={
            "uri": uri, "languageId": "atom", "text": text, "version": version,
        })

    def change(self, uri, version, *edits):
        self.notify("textDocument/didChange", textDocument={"uri": uri, "version": version},
                    contentChanges=list(edits))

    def document(self, method, uri, pos=None, **params):
        if pos is not None:
            params["position"] = pos
        return self.request("textDocument/" + method, {"textDocument": {"uri": uri}, **params})

    def diagnostics(self, uri, version):
        message = self.wait(lambda item: item.get("method") == "textDocument/publishDiagnostics" and
                            item["params"]["uri"] == uri and item["params"].get("version") == version)
        return message["params"]["diagnostics"]


def position(line, character):
    return {"line": line, "character": character}


def span(line, start, end):
    return {"start": position(line, start), "end": position(line, end)}


def find(source, needle, occurrence=0, offset=0, encoding="utf-16"):
    start = -len(needle)
    for _ in range(occurrence + 1):
        start = source.index(needle, start + len(needle))
    start += offset
    line = source.count("\n", 0, start)
    column = source[source.rfind("\n", 0, start) + 1:start]
    width = len(column.encode("utf-16-le")) // 2 if encoding == "utf-16" else len(column.encode())
    return position(line, width)
