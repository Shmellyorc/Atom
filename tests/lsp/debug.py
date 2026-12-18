"""Check the debug adapter with source files and the installed SDK."""

import json
from pathlib import Path
import sys
from tempfile import TemporaryDirectory

from client import Client


class Debugger(Client):
    def __init__(self, executable):
        super().__init__(executable, arguments=("debug", "--stdio"))

    def request(self, command, *, error=None, **arguments):
        self.serial += 1
        body = json.dumps(dict(seq=self.serial, type="request", command=command, arguments=arguments)).encode()
        self.raw(f"Content-Length: {len(body)}\r\n\r\n".encode() + body)
        reply = self.wait(lambda message: message.get("request_seq") == self.serial)
        if error:
            assert not reply["success"] and error in reply["message"], reply
        else:
            assert reply["success"], reply
        return reply.get("body", {})

    def event(self, name):
        return self.wait(lambda message: message.get("event") == name, timeout=20).get("body", {})


def debug_wide(executable, fixture, directory):
    source = directory / "main.atom"
    imported = directory / "imported.atom"
    locals_ = "    " + "\n    ".join(f"v{i} = {i}" for i in range(5000))
    names = ", ".join(f"v{i}" for i in range(300))
    imported.write_text("export func generate(native):\n" + locals_
                        + "\n    func inner(n):\n"
                          "        if n > 0:\n"
                          "            return inner(n - 1)\n"
                          "        values = { payload = [v299, native()] }\n"
                          "        yield values.payload[0]\n"
                          f"        return [{names}, v4999]\n"
                          "    return inner(2)\n")
    source.write_text("use './imported.atom' as imported\n"
                      "use ffi\nuse os\nuse task\n"
                      "lib = ffi.load(os.args[0])\n"
                      "native = ffi.bind(lib, 'zero_args', [], i64)\n"
                      "c = create(coroutine, imported.generate, native)\n"
                      "assert(task.resume(c) == 299)\n"
                      "assert(task.resume(c)[300] == 4999)\n"
                      "try:\n    throw 'caught'\ncatch error:\n    assert(error == 'caught')\n"
                      "throw 'uncaught'\n")
    line = imported.read_text().splitlines().index("        yield values.payload[0]") + 1
    with Debugger(executable) as d:
        d.request("initialize")
        d.request("launch", program=str(source), args=[str(fixture)])
        d.event("initialized")
        b = d.request("setBreakpoints", source={"path": str(imported)}, breakpoints=[{"line": line}])
        assert not b["breakpoints"][0]["verified"]
        d.request("setExceptionBreakpoints", filters=["uncaught"])
        d.request("configurationDone")
        assert d.event("breakpoint")["breakpoint"]["verified"]
        stopped = d.event("stopped")
        assert stopped["reason"] == "breakpoint", stopped
        frames = d.request("stackTrace")["stackFrames"]
        assert sum(frame["name"] == "inner" for frame in frames) == 3, frames
        assert frames[0]["line"] == line and frames[0]["column"] > 1, frames[0]
        scopes = d.request("scopes", frameId=1)["scopes"]
        bindings = d.request("variables", variablesReference=scopes[0]["variablesReference"])["variables"]
        values = next(item["variablesReference"] for item in bindings if item["name"] == "values")
        children = d.request("variables", variablesReference=values)["variables"]
        assert children[0]["name"] == "payload" and children[0]["variablesReference"] > 0
        captures = d.request("variables", variablesReference=scopes[1]["variablesReference"])["variables"]
        assert any(item["name"] == "v299" and item["value"] == "299" for item in captures)
        assert d.request("evaluate", expression="values.payload[0] + v299", frameId=1)["result"] == "598"
        d.request("evaluate", expression="native()", frameId=1, error="read-only expression")
        d.request("evaluate", expression="v299 = 0", frameId=1, error="read-only expression")
        d.request("evaluate", expression="x" * 4097, frameId=1, error="4096 bytes")
        d.request("continue")
        assert d.event("stopped")["reason"] == "exception"
        assert d.request("exceptionInfo")["description"] == "thrown: uncaught"
        d.request("continue")
        assert d.event("exited")["exitCode"] == 1
        d.event("terminated")
        assert d.process.wait(timeout=10) == 0


def debug_finally(executable):
    tests = Path(__file__).resolve().parents[1]
    source = tests / "finally-diagnostics.atom"
    imported = tests / "fixtures" / "finally-module.atom"
    cases = (
        ("nested", "division by zero", (
            ("fail", source, 4, 7), ("nested", source, 9, 17), ("<module>", source, 20, 11))),
        ("import", "thrown: throw site", (
            ("fail", imported, 3, 5), ("<module>", imported, 5, 5), ("<module>", source, 23, 9))),
        ("replacement", "thrown: cleanup failed", (("<module>", source, 39, 13),)),
        ("normal", "", ()),
        ("coroutine", "thrown: before suspension", (("suspend_cleanup", source, 80, 13),)),
        ("coroutine-caught", "", ()),
    )
    for case, message, frames in cases:
        with Debugger(executable) as d:
            d.request("initialize")
            d.request("launch", program=str(source), args=[case])
            d.event("initialized")
            d.request("setExceptionBreakpoints", filters=["uncaught"])
            if case == "nested":
                d.request("setBreakpoints", source={"path": str(source)}, breakpoints=[{"line": 14}])
            d.request("configurationDone")
            if case == "nested":
                assert d.event("stopped")["reason"] == "breakpoint"
                d.request("continue")
            if message:
                stopped = d.event("stopped")
                assert stopped["reason"] == "exception" and stopped["text"] == message, stopped
                info = d.request("exceptionInfo")
                trace = info["details"]["stackTrace"].replace("\\", "/").splitlines()
                assert info["description"] == message
                assert trace == [f"  at {name} ({path.as_posix()}:{line}:{column})"
                                 for name, path, line, column in frames], info
                stack = d.request("stackTrace")["stackFrames"]
                assert [(f["name"], Path(f["source"]["path"]), f["line"], f["column"]) for f in stack] == list(frames)
                if case == "import":
                    scopes = d.request("scopes", frameId=1)["scopes"]
                    bindings = d.request("variables",
                                         variablesReference=scopes[0]["variablesReference"])["variables"]
                    assert any(item["name"] == "marker" and "throw site" in item["value"] for item in bindings)
                    assert "throw site" in d.request("evaluate", expression="marker", frameId=1)["result"]
                d.request("continue")
            assert d.event("exited")["exitCode"] == bool(message)
            d.event("terminated")
            assert d.process.wait(timeout=10) == 0


def start_uncaught(d, source):
    d.request("initialize")
    d.request("launch", program=str(source))
    d.event("initialized")
    d.request("setExceptionBreakpoints", filters=["uncaught"])
    d.request("configurationDone")


def debug_snapshot_bindings(executable, directory):
    source = directory / "snapshot-bindings.atom"
    source.write_text("func enclosure():\n"
                      "    state = {value = 1}\n"
                      "    func fail():\n"
                      "        scalar = 10\n"
                      "        original = state\n"
                      "        try:\n"
                      "            throw 'pending'\n"
                      "        finally:\n"
                      "            original.value = 2\n"
                      "            state = {value = 3}\n"
                      "            scalar = 99\n"
                      "    fail()\n"
                      "enclosure()\n")
    with Debugger(executable) as d:
        start_uncaught(d, source)
        assert d.event("stopped")["reason"] == "exception"
        for frame_id, expression, expected in (
            (1, "scalar", "10"), (1, "state.value", "2"), (1, "original.value", "2"), (2, "state.value", "2"),
        ):
            assert d.request("evaluate", frameId=frame_id, expression=expression)["result"] == expected
        captures = d.request("scopes", frameId=1)["scopes"][1]
        values = d.request("variables", variablesReference=captures["variablesReference"])["variables"]
        state = next(item for item in values if item["name"] == "state")
        children = d.request("variables", variablesReference=state["variablesReference"])["variables"]
        assert [(item["name"], item["value"]) for item in children] == [("value", "2")]
        d.request("continue")
        assert d.event("exited")["exitCode"] == 1


def debug_snapshot_limit(executable, directory):
    source = directory / "deep-snapshot.atom"
    parameters = ", ".join(f"p{i} = {i}" for i in range(300))
    locals_ = "".join(f"        v{i} = {i}\n" for i in range(1500))
    source.write_text("func entry():\n"
                      "    token = 77\n"
                      f"    func dive(n, {parameters}):\n"
                      + locals_
                      + "        if n > 0:\n"
                        "            return dive(n - 1)\n"
                        "        assert(token == 77)\n"
                        "        throw 'deep'\n"
                        "    dive(72)\n"
                        "try:\n"
                        "    entry()\n"
                        "finally:\n"
                        "    print('cleanup')\n")
    with Debugger(executable) as d:
        start_uncaught(d, source)
        assert d.event("stopped")["reason"] == "exception"
        tail = d.request("stackTrace", startFrame=72, levels=3)
        assert tail["totalFrames"] == 75
        assert [frame["name"] for frame in tail["stackFrames"]] == ["dive", "entry", "<module>"]
        assert len(d.request("exceptionInfo")["details"]["stackTrace"].splitlines()) == 75
        for expression, expected in (("p299", "299"), ("v1499", "1499"), ("token", "77")):
            assert d.request("evaluate", frameId=1, expression=expression)["result"] == expected
        oldest_call = tail["stackFrames"][0]["id"]
        d.request("evaluate", frameId=oldest_call, expression="v1499", error="binding unavailable")
        scope = d.request("scopes", frameId=oldest_call)["scopes"][0]
        assert not d.request("variables", variablesReference=scope["variablesReference"])["variables"]
        d.request("continue")
        assert d.event("exited")["exitCode"] == 1


def debug_snapshot_retention(executable, directory):
    source = directory / "snapshot-retention.atom"
    locals_ = "".join(f"    v{i} = {i}\n" for i in range(255))
    source.write_text("use runtime\n"
                      "func fail():\n"
                      "    throw 'temporary'\n"
                      "func repeat():\n"
                      + locals_
                      + "    for i in 0..5000:\n"
                        "        try:\n"
                        "            fail()\n"
                        "        finally:\n"
                        "            if i == 50 or i == 4999:\n"
                        "                runtime.collect()\n"
                        "                stats = runtime.memory()\n"
                        "                print(stats.heap - stats.free)\n"
                        "            continue\n"
                        "repeat()\n")
    with Debugger(executable) as d:
        start_uncaught(d, source)
        assert d.event("exited")["exitCode"] == 0
        d.event("terminated")
        output = "".join(message["body"]["output"] for message in d.messages
                         if message.get("event") == "output" and message["body"]["category"] == "stdout")
        first, last = map(int, output.splitlines())
        assert last - first < 8 * 1024 * 1024, (first, last)


if __name__ == "__main__":
    executable = Path(sys.argv[1]).resolve()
    with TemporaryDirectory(prefix="atom-debug-") as root:
        directory = Path(root)
        debug_wide(executable, Path(sys.argv[2]).resolve(), directory)
        debug_snapshot_bindings(executable, directory)
        debug_snapshot_limit(executable, directory)
        debug_snapshot_retention(executable, directory)
    debug_finally(executable)
    print("DAP source mapping, wide variables, watches, imports, coroutines, FFI, and exception snapshots passed.")
