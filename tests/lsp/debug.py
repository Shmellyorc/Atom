"""Check the debug adapter with source files and the installed SDK."""

import json
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory
from time import monotonic, sleep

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


def debug_fragmented_input(executable, directory):
    source = directory / "fragmented.atom"
    gate = directory / "continue"
    source.write_text("use fs\nuse os\n"
                      "while not fs.exists(os.args[0]):\n    pass\n"
                      "print('still running')\n"
                      "if os.args[1] == 'pause':\n    while true:\n        pass\n")
    for part in ("header", "body", "shutdown"):
        gate.unlink(missing_ok=True)
        with Debugger(executable) as d:
            d.request("initialize")
            d.request("launch", program=str(source), args=[str(gate), "exit" if part == "shutdown" else "pause"])
            d.event("initialized")
            d.request("configurationDone")
            d.serial += 1
            packet = request_frame(d.serial, "disconnect" if part == "shutdown" else "pause", {"threadId": 1})
            offset = 9 if part == "header" else packet.index(b"\r\n\r\n") + 6
            d.raw(packet[:offset])
            sleep(0.05)
            gate.touch()
            assert d.event("output")["output"] == "still running\n"
            if part == "shutdown":
                assert d.event("exited")["exitCode"] == 0
                d.event("terminated")
            d.raw(packet[offset:])
            assert d.wait(lambda item: item.get("request_seq") == d.serial)["success"]
            if part == "shutdown":
                assert d.process.wait(timeout=10) == 0
            else:
                assert d.event("stopped")["reason"] == "pause"
                d.request("disconnect")
                d.event("terminated")

    malformed = (b"Content-Length: 16777217\r\n\r\n", b"Content-Length: +2\r\n\r\n{}",
                 b"Content-Length: 2\r\nContent-Length: 2\r\n\r\n{}",
                 b"Header: " + b"x" * 4096 + b"\r\n", b"Content-Length: 1\r\n\r\n{")
    for packet in malformed:
        with Debugger(executable) as d:
            try:
                d.raw(packet)
            except BrokenPipeError:
                pass
            assert d.process.wait(timeout=3) == 0


def debug_buffered_input(executable, directory):
    source = directory / "buffered-input.atom"
    source.write_text("value = 1\nvalue += 1\nvalue += 1\nprint(value)\n")
    with Debugger(executable) as d:
        d.request("initialize")
        d.request("launch", program=str(source), stopOnEntry=True)
        d.event("initialized")
        d.request("configurationDone")
        assert d.event("stopped")["reason"] == "entry"

        # The extra query makes pause the second buffered request after resuming a short program.
        commands = ("continue", "threads", "pause")
        sequences = range(d.serial + 1, d.serial + len(commands) + 1)
        d.raw(b"".join(request_frame(seq, command, {"threadId": 1}) for seq, command in zip(sequences, commands)))
        d.serial += len(commands)
        for seq in sequences:
            assert d.wait(lambda message: message.get("request_seq") == seq)["success"]
        assert d.event("stopped")["reason"] == "pause"
        assert not any(message.get("event") == "output" for message in d.messages)
        d.request("continue", threadId=1)
        assert d.event("output")["output"] == "3\n"
        assert d.event("exited")["exitCode"] == 0
        d.disconnect_after_termination()


def debug_stepping(executable, directory):
    source = directory / "stepping.atom"
    source.write_text("func inner(value):\n"
                      "    doubled = value + value\n"
                      "    return doubled\n"
                      "func outer():\n"
                      "    first = inner(7)\n"
                      "    result = first + 1\n"
                      "    return result\n"
                      "print(outer())\n")
    with Debugger(executable) as d:
        d.request("initialize")
        d.request("launch", program=str(source))
        d.event("initialized")
        breakpoint = d.request("setBreakpoints", source={"path": str(source)},
                               breakpoints=[{"line": 5}])["breakpoints"][0]
        assert breakpoint["verified"] and breakpoint["line"] == 5, breakpoint
        d.request("configurationDone")
        stopped = d.event("stopped")
        assert stopped["reason"] == "breakpoint" and stopped["hitBreakpointIds"] == [breakpoint["id"]]
        frame = d.request("stackTrace", threadId=1, levels=1)["stackFrames"][0]
        assert (frame["name"], frame["line"]) == ("outer", 5), frame

        for command, name, lines in (("stepIn", "inner", (2,)), ("next", "inner", (3,)),
                                     ("stepOut", "outer", (5, 6))):
            d.request(command, threadId=1)
            assert d.event("stopped")["reason"] == "step"
            frame = d.request("stackTrace", threadId=1, levels=1)["stackFrames"][0]
            assert frame["name"] == name and frame["line"] in lines, frame
        d.request("continue", threadId=1)
        assert d.event("output")["output"] == "15\n"
        assert d.event("exited")["exitCode"] == 0
        d.disconnect_after_termination()


def debug_native_input(executable, fixture, directory):
    source = directory / "native-input.atom"
    source.write_text("use ffi\nuse os\n"
                      "lib = ffi.load(os.args[0])\n"
                      "read_stdin = ffi.bind(lib, 'debugger_native_stdin', [], i64)\n"
                      "assert(read_stdin() == 1)\n")
    for no_debug in (False, True):
        with Debugger(executable) as d:
            d.request("initialize")
            d.request("launch", program=str(source), args=[str(fixture)], noDebug=no_debug)
            d.event("initialized")
            d.request("configurationDone")
            assert d.event("exited")["exitCode"] == 0, d.messages
            d.disconnect_after_termination()


def debug_stack_coordinates(executable, directory):
    source = directory / "unicode-stack.atom"
    imported = directory / "unicode-module.atom"
    caller = "text = '\U0001f642' + imported.fail()"
    failure = "    return ('é\U0001f600\U0001f642' == '') or (1 / 0)"
    for line_base, column_base in ((1, 1), (0, 0), (1, 0), (0, 1)):
        source.write_text("use './unicode-module.atom' as imported\n" + caller + "\n", encoding="utf-8")
        imported.write_text("export func fail():\n" + failure + "\n", encoding="utf-8")
        with Debugger(executable) as d:
            d.request("initialize", linesStartAt1=bool(line_base), columnsStartAt1=bool(column_base))
            d.request("launch", program=str(source))
            d.event("initialized")
            d.request("setExceptionBreakpoints", filters=["uncaught"])
            d.request("configurationDone")
            assert d.event("stopped")["reason"] == "exception"
            source.write_text("pass\n", encoding="utf-8")
            imported.unlink()
            for _ in range(2):
                frames = d.request("stackTrace", threadId=1)["stackFrames"]
                assert len(frames) == 2, frames
                for frame, path, line, token in zip(frames, (imported, source), (failure, caller), ("/", "(")):
                    utf16_column = len(line[:line.index(token)].encode("utf-16-le")) // 2
                    assert Path(frame["source"]["path"]).resolve() == path.resolve(), frame
                    assert (frame["line"], frame["column"]) == (1 + line_base, utf16_column + column_base), frame
            d.request("continue", threadId=1)
            assert d.event("exited")["exitCode"] == 1
            d.disconnect_after_termination()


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
        debug_shutdown(executable, directory)
        debug_fragmented_input(executable, directory)
        debug_buffered_input(executable, directory)
        debug_stepping(executable, directory)
        debug_stack_coordinates(executable, directory)
        debug_diagnostics(executable, directory)
        if len(sys.argv) > 2:
            fixture = Path(sys.argv[2]).resolve()
            debug_native_input(executable, fixture, directory)
            debug_native_output(executable, fixture, directory)
            debug_wide(executable, fixture, directory)
        debug_snapshot_bindings(executable, directory)
        debug_snapshot_limit(executable, directory)
        debug_snapshot_retention(executable, directory)
    debug_finally(executable)
    print("DAP checks passed.")
