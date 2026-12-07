"""Check the debug adapter with source files and the installed SDK."""

import json
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory
from time import monotonic

from client import Client


class Debugger(Client):
    def __init__(self, executable):
        super().__init__(executable, arguments=("debug", "--stdio"))

    def request(self, command, *, error=None, **arguments):
        self.serial += 1
        self.raw(request_frame(self.serial, command, arguments))
        reply = self.wait(lambda message: message.get("request_seq") == self.serial)
        if error:
            assert not reply["success"] and error in reply["message"], reply
        else:
            assert reply["success"], reply
        return reply.get("body", {})

    def event(self, name):
        return self.wait(lambda message: message.get("event") == name, timeout=20).get("body", {})

    def launch(self, source, **initialize):
        self.request("initialize", **initialize)
        self.request("launch", program=str(source))
        self.event("initialized")
        self.request("configurationDone")

    def disconnect_after_termination(self):
        self.event("terminated")
        try:
            self.request("disconnect")
        except (BrokenPipeError, EOFError) as error:
            raise AssertionError("Adapter closed before acknowledging disconnect after terminated") from error
        assert self.process.wait(timeout=10) == 0


def request_frame(seq, command, arguments):
    body = json.dumps(dict(seq=seq, type="request", command=command, arguments=arguments)).encode()
    return f"Content-Length: {len(body)}\r\n\r\n".encode() + body


def debug_shutdown(executable, directory):
    source = directory / "loop.atom"
    source.write_text("while true:\n    pass\n")
    with Debugger(executable) as d:
        d.launch(source)
        assert d.request("threads")["threads"]
        d.request("terminate", restart=True)
        d.disconnect_after_termination()

    with Debugger(executable) as d:
        d.launch(source)
        d.request("disconnect", terminateDebuggee=True)
        d.event("terminated")
        assert d.process.wait(timeout=2) == 0
        assert not any(message.get("event") == "exited" for message in d.messages)

    with Debugger(executable) as d:
        d.launch(source)
        d.process.stdin.close()
        assert d.process.wait(timeout=2) == 0

    source.write_text("pass\n")
    with Debugger(executable) as d:
        d.launch(source)
        assert d.event("exited")["exitCode"] == 0
        d.disconnect_after_termination()

    with Debugger(executable) as d:
        d.launch(source)
        d.event("terminated")
        d.process.stdin.close()
        assert d.process.wait(timeout=0.75) == 0

    for incomplete in (b"", b"Content-Len", b"Content-Length: 50\r\n\r\n{"):
        with Debugger(executable) as d:
            start = monotonic()
            d.launch(source)
            d.event("terminated")
            d.request("threads", error="program has terminated")
            if incomplete:
                d.raw(incomplete)
            assert d.process.wait(timeout=3) == 0
            assert monotonic() - start >= 0.8, "Adapter did not wait for disconnect"

    with subprocess.Popen([str(executable), "debug", "--stdio"],
                          stdin=subprocess.PIPE, stdout=subprocess.PIPE) as process:
        process.stdout.close()
        process.stdin.write(request_frame(1, "initialize", {}))
        process.stdin.flush()
        try:
            assert process.wait(timeout=2) == 0
        finally:
            if process.poll() is None:
                process.kill()


def debug_diagnostics(executable, directory):
    entry = directory / "entry file.atom"
    entry.write_text("pass\nbad = !\n")

    def cli_error():
        result = subprocess.run([str(executable), "run", str(entry), "--vm"], capture_output=True,
                                encoding="utf-8", timeout=10)
        assert result.returncode == 1, result
        return result.stderr

    entry_summary = cli_error().splitlines()[0]
    assert entry_summary.endswith(":2:7: error: unexpected character"), entry_summary
    with Debugger(executable) as d:
        d.request("initialize")
        d.request("launch", program=str(entry), error=entry_summary)
        d.disconnect_after_termination()

    middle = directory / "middle.atom"
    leaf = directory / "leaf module.atom"
    entry.write_text("use './middle.atom' as middle\n")
    middle.write_text("use './leaf module.atom' as leaf\n")
    leaf.write_text("pass\n    bad = !\n")
    expected = cli_error()
    assert expected.splitlines()[0].endswith(":2:11: error: unexpected character"), expected
    with Debugger(executable) as d:
        d.launch(entry)
        diagnostic = d.event("output")
        assert diagnostic["category"] == "stderr"
        assert Path(diagnostic["source"]["path"]).resolve() == leaf.resolve(), diagnostic
        assert (diagnostic["line"], diagnostic["column"]) == (2, 11), diagnostic
        assert diagnostic["output"] == expected.splitlines(keepends=True)[0]
        trace = expected.split("\n", 1)[1]
        if trace:
            assert d.event("output")["output"] == trace
        assert d.event("exited")["exitCode"] == 1
        d.disconnect_after_termination()

    leaf.write_text("pass\nbad = '\U0001f600' + !\n", encoding="utf-8")
    unicode_summary = cli_error().splitlines(keepends=True)[0]
    assert unicode_summary.endswith(":2:13: error: unexpected character\n"), unicode_summary
    for one_based in (True, False):
        with Debugger(executable) as d:
            d.launch(entry, linesStartAt1=one_based, columnsStartAt1=one_based)
            diagnostic = d.event("output")
            assert (diagnostic["line"], diagnostic["column"]) == (
                (2, 14) if one_based else (1, 13)), diagnostic
            assert diagnostic["output"] == unicode_summary
            assert d.event("exited")["exitCode"] == 1
            d.disconnect_after_termination()

    with Debugger(executable) as d:
        d.request("initialize")
        d.request("launch", program=str(directory / "missing.atom"), error="Cannot open the Atom source file.")
        d.disconnect_after_termination()


def debug_native_output(executable, fixture, directory):
    source = directory / "native-output.atom"
    for burst, no_debug in ((0, True), (128, False)):
        source.write_text(
            "use ffi\nuse os\n"
            "lib = ffi.load(os.args[0])\n"
            "log = ffi.bind(lib, 'debugger_native_output', [i64], i64)\n"
            f"assert(log({burst}) == 1)\n"
            "print('Atom stdout')\n")
        with Debugger(executable) as d:
            d.request("initialize")
            d.request("launch", program=str(source), args=[str(fixture)], noDebug=no_debug)
            d.event("initialized")
            d.request("configurationDone")
            assert d.event("exited")["exitCode"] == 0, d.messages
            d.disconnect_after_termination()
            output = {}
            stdout_batches = []
            for item in d.messages:
                if item.get("event") == "output":
                    body = item["body"]
                    output[body["category"]] = output.get(body["category"], "") + body["output"]
                    if body["category"] == "stdout":
                        stdout_batches.append(body["output"])
            assert "Atom stdout\n" in output["stdout"]
            assert "native stdout: Content-Length: 2\r\n\r\n{}\n" in output["stdout"]
            assert "native handle stdout\n" in output["stdout"]
            assert "native Unicode: \U0001f600\n" in output["stdout"]
            assert "native stderr \ufffd\n" in output["stderr"]
            if burst:
                assert max(chunk.count("x") for chunk in stdout_batches) <= 16 * 1024
                assert "dropped" in output["console"]

    source.write_text(
        "use ffi\nuse os\n"
        "lib = ffi.load(os.args[0])\n"
        "log = ffi.bind(lib, 'debugger_native_output', [i64], i64)\n"
        "while true:\n"
        "    assert(log(-128) == 1)\n")
    with subprocess.Popen([str(executable), "debug", "--stdio"],
                          stdin=subprocess.PIPE, stdout=subprocess.PIPE) as process:
        # Keep stdout open but unread to exercise active native-output backpressure.
        process.stdin.write(request_frame(1, "initialize", {})
                            + request_frame(2, "launch", {"program": str(source), "args": [str(fixture)]})
                            + request_frame(3, "configurationDone", {}))
        process.stdin.flush()
        try:
            assert process.wait(timeout=6) == 0
        finally:
            if process.poll() is None:
                process.kill()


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
        d.disconnect_after_termination()


if __name__ == "__main__":
    with TemporaryDirectory(prefix="atom-debug-") as root:
        executable = Path(sys.argv[1]).resolve()
        debug_shutdown(executable, Path(root))
        debug_diagnostics(executable, Path(root))
        if len(sys.argv) > 2:
            fixture = Path(sys.argv[2]).resolve()
            debug_native_output(executable, fixture, Path(root))
            debug_wide(executable, fixture, Path(root))
    print("DAP checks passed.")
