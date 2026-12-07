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


if __name__ == "__main__":
    with TemporaryDirectory(prefix="atom-debug-") as root:
        debug_wide(Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve(), Path(root))
    print("DAP source mapping, wide variables, watches, imports, recursion, coroutines, FFI, and errors passed.")
