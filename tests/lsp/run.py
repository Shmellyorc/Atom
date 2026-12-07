#!/usr/bin/env python3
"""Verify AtomLS over standard streams without loading the execution runtime."""

import argparse
from pathlib import Path
import re
import subprocess
import tempfile
import time

from client import Client, find, position, span

ROOT = Path(__file__).resolve().parents[2]
FIXTURE = Path(__file__).with_name("fixture.atom").read_text(encoding="utf-8")


def labels(result):
    return {item["label"] for item in (result["items"] if isinstance(result, dict) else result)}


def protocol(executable):
    assert re.fullmatch(r"atomls \S+ \(tooling API 1\)", subprocess.check_output(
        [executable, "--version"], text=True).strip())
    with Client(executable) as c:
        c.request("textDocument/hover", error=-32002)
        c.raw(b"cOnTeNt-LeNgTh: 1\r\nContent-Type: application/vscode-jsonrpc; charset=utf-8\r\n\r\n{")
        assert c.wait(lambda item: item.get("id") is None)["error"]["code"] == -32700
        c.raw(c.frame({"method": "initialize", "id": "init", "params": {}})[:10])
        c.raw(c.frame({"method": "initialize", "id": "init", "params": {}})[10:])
        init = c.wait(lambda item: item.get("id") == "init")
        assert init["result"]["capabilities"]["positionEncoding"] == "utf-16"
        c.notify("initialized")
        c.request("initialize", error=-32600)
        c.request("atom/unknown", error=-32601, identifier="query")
        c.raw(c.frame({"method": "workspace/symbol", "params": {"query": ""}, "id": 99}) +
              c.frame({"method": "$/cancelRequest", "params": {"id": 99}}))
        result = c.wait(lambda item: item.get("id") == 99)
        # A result is valid if the request finished before the server saw the cancellation.
        assert "result" in result or result["error"]["code"] == -32800
        c.request("shutdown")
        c.request("workspace/symbol", error=-32600)
        c.notify("exit")
        assert c.process.wait(timeout=10) == 0
    for data in [b"", b"Content-Length: 10\r\n\r\n{", b"Content-Length: 99999999999\r\n\r\n"]:
        process = subprocess.run([executable], input=data, capture_output=True, timeout=10)
        assert process.returncode == 1 and not process.stdout, process


def cancellation(executable):
    with Client(executable) as c:
        c.start(index=False)
        uri = "untitled:large"
        c.open(uri, "total = 0\n" + "total += 1\n" * 6000)
        assert not c.diagnostics(uri, 1)
        identifier = "cancel-semantic"
        c.raw(c.frame({"method": "textDocument/semanticTokens/full", "id": identifier,
                       "params": {"textDocument": {"uri": uri}}}) +
              c.frame({"method": "$/cancelRequest", "params": {"id": identifier}}))
        reply = c.wait(lambda item: item.get("id") == identifier)
        assert reply.get("error", {}).get("code") == -32800, reply.keys()
        c.change(uri, 2, {"range": span(0, 8, 9), "text": "5"})
        assert not c.diagnostics(uri, 2)
        c.stop()


def editor_features(executable, directory):
    uri = (directory / "game 🎮.atom").as_uri()
    settings = {"inlayHints": {"parameterNames": True, "inferredValues": True,
                             "functionReturns": True, "packedFields": True}}
    with Client(executable, settings) as c:
        c.start(directory)
        c.open(uri, FIXTURE)
        assert c.diagnostics(uri, 1) == []
        clamp = find(FIXTURE, "clamp", offset=1)
        hover = c.document("hover", uri, clamp)
        assert "math.clamp(value, lower, upper)" in hover["contents"]["value"], hover
        signature = c.document("signatureHelp", uri, find(FIXTURE, "0, 100", offset=3))
        assert signature["activeParameter"] == 2, signature
        signature = c.document("signatureHelp", uri, find(FIXTURE, "10, 0", offset=2))
        assert signature["activeParameter"] == 0, signature
        method = c.document("signatureHelp", uri, find(FIXTURE, "heal(math", offset=5))
        assert method["signatures"][0]["label"] == "heal(amount)", method
        counter = find(FIXTURE, "counter", 1, offset=2)
        decl = c.document("definition", uri, counter)
        assert decl["range"]["start"] == find(FIXTURE, "counter"), decl
        assert len(c.document("references", uri, counter, context={"includeDeclaration": True})) == 3
        assert len(c.document("documentHighlight", uri, counter)) == 3
        prepare = c.document("prepareRename", uri, counter)
        assert prepare["placeholder"] == "counter"
        change = c.document("rename", uri, counter, newName="score")["documentChanges"][0]
        assert change["textDocument"]["version"] == 1 and len(change["edits"]) == 3
        c.request("textDocument/rename", {"textDocument": {"uri": uri}, "position": counter,
                                        "newName": "step"}, error=-32803)
        symbols = c.document("documentSymbol", uri)
        game = next(sym for sym in symbols if sym["name"] == "game")
        assert "advance" in {sym["name"] for sym in game["children"]}, game
        tokens = c.document("semanticTokens/full", uri)["data"]
        assert len(tokens) >= 150 and len(tokens) % 5 == 0
        assert c.document("foldingRange", uri)
        assert c.document("selectionRange", uri, positions=[clamp])[0]["parent"]
        hints = c.document("inlayHint", uri, range={"start": position(0, 0), "end": position(27, 0)})
        assert {"amount:", "lower:", ": f32"} <= {x["label"] for x in hints}, hints

        for version, (fragment, expected) in enumerate([
            ("player.", {"name", "health", "position", "heal"}),
            ("player.position.", {"x", "y"}),
            ("players[0].", {"health", "position"}),
            ("point.", {"x", "y"}),
            ("positions[0].", {"x", "y"}),
            ("math.", {"sqrt", "clamp", "pi"}),
        ], 2):
            edited = FIXTURE + fragment + "\nvalue_after = 42\n"
            c.change(uri, version, {"text": edited})
            completion = c.document("completion", uri, find(edited, fragment + "\n", offset=len(fragment)))
            assert expected <= labels(completion), (fragment, completion)
            assert "value_after" in {sym["name"] for sym in c.document("documentSymbol", uri)}

        source = "use ffi\nray = ffi.load('unavailable-for-editor-analysis')\n"
        source += "ffi.bind(ray, 'DrawText', [cstring, i32, i32], void)\nray.\n"
        c.change(uri, 10, {"text": source})
        ffi = c.document("completion", uri, position(3, 4))
        assert "DrawText" in labels(ffi), ffi
        assert "DrawText(cstring, i32, i32)" in ffi[0]["detail"], ffi
        broken = "bad = 'unterminated\ninvalid = [1,\ngood = 2\n"
        c.change(uri, 11, {"text": broken})
        assert len(c.diagnostics(uri, 11)) >= 2
        assert "good" in {sym["name"] for sym in c.document("documentSymbol", uri)}
        interpolation = "player = { health = 10 }\nprint('HP {player.}')\n"
        c.change(uri, 12, {"text": interpolation})
        assert "health" in labels(c.document("completion", uri, position(1, 18)))
        branches = ("if true:\n    info = { shared = 1, left = 2 }\n"
                    "else:\n    info = { shared = 3, right = 4 }\ninfo.\n")
        c.change(uri, 13, {"text": branches})
        assert labels(c.document("completion", uri, position(4, 5))) == {"shared"}
        callback = ("use ffi\ncb = ffi.callback(func(first):\n    print(first)\n, [i32], void)\n")
        c.change(uri, 14, {"text": callback})
        callback_hover = c.document("hover", uri, find(callback, "first", 1, offset=1))
        assert "i32" in callback_hover["contents"]["value"], callback_hover
        c.change(uri, 15, {"text": "first = second\nsecond = first\nfirst.\n"})
        assert c.document("completion", uri, position(2, 6)) == []
        c.stop()


def imported_factory(executable, directory):
    module = directory / "factory.atom"
    exports = "".join(f"export const Value{i:04} = {i}\n" for i in range(1050))
    writes = "".join(f"    result.field{i:03} = {i}\n" for i in range(250))
    module.write_text("""use binary
use ffi
export const Pixel = binary.layout({ red = u8, blue = u8 })
func direct(lib, name, parameters, result, eager):
    if eager:
        return ffi.bind(lib, name, parameters, result)
    native = null
    return func(...arguments):
        if native == null:
            native = ffi.bind(lib, name, parameters, result)
        return native(...arguments)
func output(lib, parameters, layout):
    native = ffi.bind(lib, 'Output', parameters, void)
    return func(...arguments):
        if layout != null:
            record = create(layout)
            native(record, ...arguments)
            return record
        return native(...arguments)
export func load(path, eager):
    lib = ffi.load(path)
    result = { initial = 1 }
    if eager:
        print('initializing')
""" + writes + """    result.Start = direct(lib, 'Start', [i32, cstring], bool, eager)
    result.Output = output(lib, [ptr], Pixel)
    result.field249 = result.field249
    return result
""" + exports, encoding="utf-8")
    uri = (directory / "use_factory.atom").as_uri()
    source = ("use './factory.atom' as factory\nobj = factory.load('unused', false)\n"
              "obj.Start(1, 'sample')\nimage = obj.Output()\nprint(obj.field249)\n")
    with Client(executable, {"serverLogging": True}) as c:
        capabilities = c.start(directory)["capabilities"]
        assert "." in capabilities["completionProvider"]["triggerCharacters"]
        c.open(uri, source)
        assert not c.diagnostics(uri, 1)
        start = find(source, "Start", offset=1)
        hover = c.document("hover", uri, start)
        assert "Start(i32, cstring) -> bool" in hover["contents"]["value"], hover
        assert c.document("definition", uri, start)["uri"] == module.as_uri()
        field = c.document("hover", uri, find(source, "field249", offset=1))
        assert "`i64`" in field["contents"]["value"], field
        assert c.document("signatureHelp", uri, find(source, "Start(", offset=6))["signatures"][0]["label"] == (
            "Start(i32, cstring) -> bool")
        for version, (tail, names) in enumerate([
            ("obj.", {"initial", "Start", "Output", "field249"}),
            ("image.", {"red", "blue"}),
            ("factory.", set()),
            ("factory.Pix", {"Pixel"}),
            ("factory.Value1049", {"Value1049"}),
        ], 2):
            edited = source + tail + "\n"
            c.change(uri, version, {"text": edited})
            result = c.document("completion", uri, find(edited, tail + "\n", offset=len(tail)),
                                context={"triggerKind": 2, "triggerCharacter": "."})
            assert names <= labels(result), tail
            if tail == "factory.":
                assert result["isIncomplete"] and len(result["items"]) == 1024, result.keys()
            c.wait(lambda m: m.get("method") == "window/logMessage" and m["params"]["type"] == 3)
        c.stop()


def edits_and_diagnostics(executable, directory, encoding):
    uri = (directory / "edits.atom").as_uri()
    source = "print('🎮', name)\n"
    with Client(executable) as c:
        c.start(enc=encoding, index=False)
        c.open(uri, source)
        diagnostics = c.diagnostics(uri, 1)
        expected = find(source, "name", encoding=encoding)
        assert diagnostics[0]["range"]["start"] == expected
        start = expected["character"]
        c.change(uri, 2, {"range": span(0, start, start + 4), "text": "true"})
        assert c.diagnostics(uri, 2) == []
        c.change(uri, 1, {"text": "broken"})  # Stale version.
        assert c.document("hover", uri, expected)["contents"]["value"].startswith("`true`")
        c.change(uri, 3, {"text": "use text\nconst n=1\nfunc work():\n  return math.clamp(1,0,2)\n"})
        diagnostics = c.diagnostics(uri, 3)
        assert {item["code"] for item in diagnostics} == {"unusedImport", "undefinedName"}, diagnostics
        actions = c.document("codeAction", uri, range={"start": position(0, 0), "end": position(3, 28)},
                             context={"diagnostics": diagnostics})
        assert {item["kind"] for item in actions} == {"quickfix", "source.fixAll"}, actions
        edits = c.document("formatting", uri, options={"tabSize": 4, "insertSpaces": True})
        assert edits[0]["newText"] == "use text\nconst n = 1\nfunc work():\n    return math.clamp(1, 0, 2)\n"
        edits = c.document("rangeFormatting", uri, range=span(3, 0, 23),
                           options={"tabSize": 4, "insertSpaces": True})
        assert edits[0]["newText"].startswith("  return ")
        c.change(uri, 4, {"text": "const x = 1\nx = 2\nbreak\nyield 4\nfunc f(n):\n  return n\nf()\n"})
        assert {"binding", "controlFlow", "argumentCount"} <= {d["code"] for d in c.diagnostics(uri, 4)}
        for version, bad, title in [
            (5, "func indent():\n\tpass\n", "Replace indentation tabs with spaces"),
            (6, "use './helper.atom'\n", "Add module alias"),
            (7, "player = 1\nprint(playre)\n", "Change to 'player'"),
        ]:
            c.change(uri, version, {"text": bad})
            problems = c.diagnostics(uri, version)
            fixes = c.document("codeAction", uri, range={"start": position(0, 0), "end": position(1, 0)},
                               context={"diagnostics": problems, "only": ["quickfix"]})
            assert title in {fix["title"] for fix in fixes}, fixes
        c.notify("textDocument/didClose", textDocument={"uri": uri})
        assert c.diagnostics(uri, None) == []
        c.stop()


def workspace(executable, root):
    modules = root / "lib"
    modules.mkdir()
    second = root / "second"
    second.mkdir()
    excluded = root / "build-test"
    excluded.mkdir()
    (excluded / "excluded.atom").write_text("hidden = true\n", encoding="utf-8")
    (root / "atom.project").write_text("module_path = lib\n", encoding="utf-8")
    helper = modules / "helper.atom"
    helper.write_text("export const score = 42\n", encoding="utf-8")
    entry = root / "main.atom"
    source = "use 'helper.atom' as helper\nprint(helper.score)\n"
    entry.write_text(source, encoding="utf-8")
    (second / "branch.atom").write_text("secondary = true\n", encoding="utf-8")
    uri = entry.as_uri()
    with Client(executable) as c:
        c.start(root)
        c.notify("workspace/didChangeWorkspaceFolders", event={"added": [
            {"uri": second.as_uri(), "name": "Second"}], "removed": []})
        c.open(uri, source)
        assert c.diagnostics(uri, 1) == []
        paths = c.document("completion", uri, position(0, 10))
        assert "helper.atom" in labels(paths), paths
        usage = find(source, "helper.score", offset=8)
        loc = c.document("definition", uri, usage)
        assert loc["uri"] == helper.as_uri() and loc["range"]["start"]["line"] == 0, loc
        for _ in range(30):
            if c.request("workspace/symbol", {"query": "secondary"}):
                break
            time.sleep(.015)
        else:
            raise AssertionError("Second workspace folder was not indexed")
        assert c.request("workspace/symbol", {"query": "hidden"}) == []
        result = c.document("rename", uri, usage, newName="total")
        assert {edit["textDocument"]["uri"] for edit in result["documentChanges"]} == {uri, helper.as_uri()}
        dynamic = source + "print(helper['score'])\n"
        c.change(uri, 2, {"text": dynamic})
        c.request("textDocument/rename", {"textDocument": {"uri": uri}, "position": usage, "newName": "total"},
                  error=-32803)
        c.change(uri, 3, {"text": source + "print(helper.\n"})
        c.request("textDocument/rename", {"textDocument": {"uri": uri}, "position": usage, "newName": "total"},
                  error=-32803)
        c.change(uri, 4, {"text": source})
        c.open(helper.as_uri(), "export func score():\n    return 7\n", 5)
        assert "score()" in c.document("hover", uri, usage)["contents"]["value"]
        c.notify("textDocument/didClose", textDocument={"uri": helper.as_uri()})
        assert "i64" in c.document("hover", uri, usage)["contents"]["value"]
        helper.unlink()
        c.notify("workspace/didChangeWatchedFiles", changes=[{"uri": helper.as_uri(), "type": 3}])
        assert c.document("definition", uri, usage) is None
        helper.write_text("export const score = 'restored'\n", encoding="utf-8")
        c.notify("workspace/didChangeWatchedFiles", changes=[{"uri": helper.as_uri(), "type": 1}])
        assert "string" in c.document("hover", uri, usage)["contents"]["value"]
        c.stop()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("atomls", type=lambda value: str(Path(value).resolve()))
    options = parser.parse_args()
    protocol(options.atomls)
    cancellation(options.atomls)
    with tempfile.TemporaryDirectory(prefix="atom lsp ") as tmp:
        directory = Path(tmp).resolve()
        editor_features(options.atomls, directory)
        imported_factory(options.atomls, directory)
        for encoding in ("utf-16", "utf-8"):
            edits_and_diagnostics(options.atomls, directory, encoding)
        workspace(options.atomls, directory)
    print("AtomLS protocol and editor features passed.")
