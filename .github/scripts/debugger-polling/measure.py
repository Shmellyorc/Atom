#!/usr/bin/env python3
"""Compare Atom debugger polling intervals against the unmodified candidate."""

import argparse
from contextlib import contextmanager
import json
import mmap
import os
from pathlib import Path
import platform
import random
import statistics
import struct
import subprocess
import sys
import threading
from time import monotonic, perf_counter_ns, sleep
import traceback

VARIANTS = ("per-instruction", "interval-16", "interval-64", "interval-256")
TRACES = ("traced-instruction", "traced-64")
POLL_METRICS = struct.Struct("=6Q")
POLL_FIELDS = ("started", "completed", "elapsed_ns", "longest_ns", "slow_polls", "ready_polls")
RUN_BUDGET = 20
TRACE_KEY = "ATOM_DEBUG_POLL_METRICS_PATH"


def event(debugger, name, timeout=RUN_BUDGET):
    return debugger.wait(lambda message: message.get("event") == name, timeout=timeout).get("body", {})


def program(debugger, source, *, no_debug=False, arguments=()):
    debugger.request("initialize")
    debugger.request("launch", program=str(source), noDebug=no_debug, args=list(arguments))
    debugger.event("initialized")


def finite(executable, source, answer, *, no_debug=False):
    with Debugger(executable) as debugger:
        program(debugger, source, no_debug=no_debug)
        begin = perf_counter_ns()
        debugger.request("configurationDone")
        assert event(debugger, "output")["output"] == f"{answer}\n"
        elapsed_ms = (perf_counter_ns() - begin) / 1e6
        assert debugger.event("exited")["exitCode"] == 0
        debugger.disconnect_after_termination()
    return elapsed_ms


def responsiveness(executable, source, rng):
    with Debugger(executable) as debugger:
        debugger.launch(source)
        assert debugger.event("output")["output"] == "ready\n"
        pauses = []
        acknowledgements = []
        for _ in range(20):
            sleep(rng.randrange(500, 3001) / 1e6)
            begin = perf_counter_ns()
            debugger.request("pause", threadId=1)
            acknowledgements.append((perf_counter_ns() - begin) / 1e6)
            assert debugger.event("stopped")["reason"] == "pause"
            pauses.append((perf_counter_ns() - begin) / 1e6)
            debugger.request("continue", threadId=1)
        begin = perf_counter_ns()
        debugger.request("terminate")
        debugger.event("terminated")
        stop_ms = (perf_counter_ns() - begin) / 1e6
        debugger.request("disconnect")
        assert debugger.process.wait(timeout=10) == 0
    return {"pause_ms": pauses, "pause_ack_ms": acknowledgements, "stop_ms": stop_ms}


def run_vm(executable, source, answer):
    begin = perf_counter_ns()
    result = subprocess.run((executable, "run", source, "--vm"), text=True, capture_output=True,
                            check=True, timeout=RUN_BUDGET)
    elapsed_ms = (perf_counter_ns() - begin) / 1e6
    assert result.stdout == f"{answer}\n", result
    return elapsed_ms


def stack_head(debugger):
    return debugger.request("stackTrace", threadId=1, levels=1)["stackFrames"][0]


def check_stepping(executable, source):
    with Debugger(executable) as debugger:
        program(debugger, source)
        point = debugger.request("setBreakpoints", source={"path": str(source)},
                                 breakpoints=[{"line": 5}])["breakpoints"][0]
        assert point["verified"] and point["line"] == 5, point
        debugger.request("configurationDone")
        stopped = debugger.event("stopped")
        frame = stack_head(debugger)
        assert stopped["reason"] == "breakpoint" and (frame["name"], frame["line"]) == ("outer", 5), (stopped, frame)
        debugger.request("stepIn", threadId=1)
        stopped = debugger.event("stopped")
        frame = stack_head(debugger)
        assert stopped["reason"] == "step" and (frame["name"], frame["line"]) == ("inner", 2), (stopped, frame)
        debugger.request("next", threadId=1)
        stopped = debugger.event("stopped")
        frame = stack_head(debugger)
        assert stopped["reason"] == "step" and (frame["name"], frame["line"]) == ("inner", 3), (stopped, frame)
        debugger.request("stepOut", threadId=1)
        stopped = debugger.event("stopped")
        frame = stack_head(debugger)
        assert stopped["reason"] == "step" and frame["name"] == "outer" and frame["line"] in (5, 6), (stopped, frame)
        debugger.request("continue", threadId=1)
        assert debugger.event("output")["output"] == "15\n"
        assert debugger.event("exited")["exitCode"] == 0
        debugger.disconnect_after_termination()


def check_live_breakpoint(executable, source, gate):
    gate.unlink(missing_ok=True)
    with Debugger(executable) as debugger:
        program(debugger, source, arguments=(str(gate),))
        debugger.request("configurationDone")
        assert debugger.event("output")["output"] == "ready\n"
        point = debugger.request("setBreakpoints", source={"path": str(source)},
                                 breakpoints=[{"line": 6}])["breakpoints"][0]
        assert point["verified"] and point["line"] == 6, point
        gate.touch()
        assert debugger.event("stopped")["reason"] == "breakpoint"
        assert stack_head(debugger)["line"] == 6
        debugger.request("continue", threadId=1)
        assert debugger.event("output")["output"] == "42\n"
        assert debugger.event("exited")["exitCode"] == 0
        debugger.disconnect_after_termination()


class PollObserver:
    def __init__(self, view):
        self.view = view
        self.stop = threading.Event()
        self.flight = None
        self.first_seen = 0.0
        self.longest_observed_ms = 0.0
        self.checkpoints = []

    def observe(self):
        start_time = monotonic()
        next_checkpoint = start_time
        while not self.stop.is_set():
            now = monotonic()
            started, completed, *_ = POLL_METRICS.unpack_from(self.view)
            active = (started, completed) if started == completed + 1 else None
            if active == self.flight and active is not None:
                self.longest_observed_ms = max(self.longest_observed_ms, (now - self.first_seen) * 1000)
            else:
                self.flight, self.first_seen = active, now
            if now >= next_checkpoint:
                self.checkpoints.append({"seconds": round(now - start_time, 3), "started": started, "completed": completed})
                next_checkpoint = now + 0.25
            self.stop.wait(0.005)


@contextmanager
def metrics_path(path):
    previous = os.environ.get(TRACE_KEY)
    os.environ[TRACE_KEY] = str(path)
    try:
        yield
    finally:
        if previous is None:
            os.environ.pop(TRACE_KEY, None)
        else:
            os.environ[TRACE_KEY] = previous


def observe_poll(path, task):
    with path.open("w+b") as stream:
        stream.truncate(POLL_METRICS.size)
        with mmap.mmap(stream.fileno(), POLL_METRICS.size) as view:
            observer = PollObserver(view)
            worker = threading.Thread(target=observer.observe)
            worker.start()
            begin = perf_counter_ns()
            error = None
            try:
                with metrics_path(path):
                    task()
            except Exception as failure:
                error = f"{type(failure).__name__}: {failure}"
            finally:
                observer.stop.set()
                worker.join()
            stats = dict(zip(POLL_FIELDS, POLL_METRICS.unpack_from(view)))
    return {"elapsed_ms": (perf_counter_ns() - begin) / 1e6, "failure": error, **stats,
            "observed_in_flight_ms": round(observer.longest_observed_ms, 3), "checkpoints": observer.checkpoints}


def output_json(path, data):
    pending = path.with_suffix(".tmp")
    pending.write_text(json.dumps(data, indent=2) + "\n")
    pending.replace(path)


def record(task):
    try:
        return {"value": task()}
    except Exception as error:
        return {"failure": f"{type(error).__name__}: {error}"}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("build", type=Path, help="directory produced by build.sh")
    parser.add_argument("results", type=Path)
    parser.add_argument("--samples", type=int, default=7)
    args = parser.parse_args()
    assert args.samples > 0
    sys.path.insert(0, str(args.source.resolve() / "tests/lsp"))
    import debug
    global Debugger
    Debugger = debug.Debugger
    os.environ.setdefault("GC_MARKERS", "1")
    artifacts = args.build.resolve() / "atom-variants"
    fixture = (args.build / "fixture-path.txt").read_text().strip()
    results = args.results.resolve()
    results.mkdir()
    inputs = results / "atom-inputs"
    inputs.mkdir()
    output_json(results / "system.json", {"platform": platform.platform(), "machine": platform.machine(),
                                          "python": platform.python_version(), "samples": args.samples})
    fixed = {}
    for size in (30_000, 180_000, 2_000_000):
        source = inputs / f"sum-{size}.atom"
        source.write_text(f"total = 0\nfor i in 0..{size}:\n    total += 1\nprint(total)\n")
        fixed[size] = source
    busy = inputs / "pause.atom"
    busy.write_text("print('ready')\nwhile true:\n    pass\n")
    stepping = inputs / "step.atom"
    stepping.write_text("func inner(value):\n    doubled = value + value\n    return doubled\n"
                        "func outer():\n    first = inner(7)\n    result = first + 1\n    return result\nprint(outer())\n")
    live = inputs / "live-breakpoint.atom"
    live.write_text("use fs\nuse os\nprint('ready')\nwhile not fs.exists(os.args[0]):\n    pass\n"
                    "result = 42\nprint(result)\n")
    rng = random.Random(20261208)

    measurements = []
    for block in range(args.samples):
        order = list(VARIANTS)
        rng.shuffle(order)
        for name in order:
            exe = artifacts / name
            row = {"block": block + 1, "variant": name,
                   "debug_ms": {size: record(lambda: finite(exe, fixed[size], size)) for size in (30_000, 180_000)},
                   "no_debug_ms": record(lambda: finite(exe, fixed[180_000], 180_000, no_debug=True)),
                   "cli_ms": record(lambda: run_vm(exe, fixed[2_000_000], 2_000_000)),
                   "responses": record(lambda: responsiveness(exe, busy, rng))}
            measurements.append(row)
        output_json(results / "measurements.json", measurements)
        print(f"Completed measurement block {block + 1} of {args.samples}", flush=True)

    traces = []
    for name in TRACES:
        exe = artifacts / name
        for size in (30_000, 180_000):
            values = observe_poll(inputs / f"{name}-{size}.bin", lambda: finite(exe, fixed[size], size))
            traces.append({"variant": name, "workload": str(size), **values})
        directory = inputs / name
        directory.mkdir()
        values = observe_poll(inputs / f"{name}-snapshot.bin", lambda: debug.debug_snapshot_limit(exe, directory))
        traces.append({"variant": name, "workload": "deep snapshot", **values})
        output_json(results / "poll-traces.json", traces)
        print(f"Collected transport measurements for {name}", flush=True)

    correctness = {}
    for name in VARIANTS:
        exe = artifacts / name
        native_suite = subprocess.run((sys.executable, args.source / "tests/lsp/debug.py", exe, fixture),
                                      text=True, capture_output=True, timeout=85)
        (results / f"{name}-dap.log").write_text(native_suite.stdout + native_suite.stderr)
        tests = {"dap_exit": native_suite.returncode}
        for tag, func in (("stepping", lambda: check_stepping(exe, stepping)),
                          ("live_breakpoint", lambda: check_live_breakpoint(exe, live, inputs / "breakpoint-gate"))):
            try:
                func()
                tests[tag] = "passed"
            except Exception:
                tests[tag] = traceback.format_exc()
        correctness[name] = tests
        output_json(results / "correctness.json", correctness)
        print(f"{name}: DAP exit {tests['dap_exit']}; stepping {tests['stepping'] == 'passed'}; "
              f"live breakpoint {tests['live_breakpoint'] == 'passed'}", flush=True)

    for name in VARIANTS:
        rows = [row for row in measurements if row["variant"] == name]
        pairs = [row["responses"]["value"] for row in rows if "value" in row["responses"]]
        if pairs:
            times = sorted(item for pair in pairs for item in pair["pause_ms"])
            print(f"{name}: pause median {statistics.median(times):.3f} ms, "
                  f"p95 {times[(95 * len(times) + 99) // 100 - 1]:.3f} ms, max {times[-1]:.3f} ms; "
                  f"stop median {statistics.median(pair['stop_ms'] for pair in pairs):.3f} ms", flush=True)


if __name__ == "__main__":
    main()
