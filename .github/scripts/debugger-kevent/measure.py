#!/usr/bin/env python3
"""Compare the Atom transport and the Darwin kevent call it makes."""

import argparse
import importlib.util
import mmap
import os
from pathlib import Path
import random
import struct
import sys
import threading

KERNEL_METRICS = struct.Struct("=9Q")
KERNEL_FIELDS = ("started", "completed", "elapsed_ns", "longest_ns", "slow_calls",
                 "ready_calls", "zero_timeout", "finite_timeout", "infinite_timeout")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("build", type=Path)
    parser.add_argument("results", type=Path)
    args = parser.parse_args()

    existing = Path(__file__).resolve().parent.parent / "debugger-polling/measure.py"
    spec = importlib.util.spec_from_file_location("polling", existing)
    polling = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(polling)
    sys.path.insert(0, str(args.source.resolve() / "tests/lsp"))
    import debug
    polling.Debugger = debug.Debugger

    results = args.results.resolve()
    results.mkdir()
    inputs = results / "atom-inputs"
    inputs.mkdir()
    binaries = args.build.resolve() / "atom-variants"
    sample = inputs / "sum-5000.atom"
    sample.write_text("total = 0\nfor i in 0..5000:\n    total += 1\nprint(total)\n")
    heavy = inputs / "allocation-pause.atom"
    heavy.write_text("use text\nprint('ready')\nwhile true:\n"
                     "    value = text.repeat('atom', 30000)\n    assert(count(value) == 120000)\n")

    rows = []
    for label in ("kevent-1", "kevent-16"):
        executable = binaries / label
        directory = inputs / label
        directory.mkdir()
        tasks = {"sum-5000": lambda: polling.finite(executable, sample, 5000),
                 "deep snapshot": lambda: debug.debug_snapshot_limit(executable, directory)}
        for name, task in tasks.items():
            path = directory / f"{name}-kevent.bin"
            with path.open("w+b") as stream:
                stream.truncate(KERNEL_METRICS.size)
                with mmap.mmap(stream.fileno(), KERNEL_METRICS.size) as view:
                    observer = polling.PollObserver(view)
                    worker = threading.Thread(target=observer.observe)
                    worker.start()
                    os.environ["ATOM_DEBUG_KEVENT_METRICS_PATH"] = str(path)
                    try:
                        poll = polling.observe_poll(directory / f"{name}-poll.bin", task)
                    finally:
                        os.environ.pop("ATOM_DEBUG_KEVENT_METRICS_PATH", None)
                        observer.stop.set()
                        worker.join()
                    kernel = dict(zip(KERNEL_FIELDS, KERNEL_METRICS.unpack_from(view)))
                    kernel["checkpoints"] = observer.checkpoints
                    kernel["observed_in_flight_ms"] = round(observer.longest_observed_ms, 3)
            assert kernel["started"] > 0 and poll["started"] > 0
            rows.append({"variant": label, "workload": name, "poll": poll, "kevent": kernel})
            polling.output_json(results / "kevent.json", rows)
            print(f"{label} {name}: completed {kernel['completed']} kevent calls in "
                  f"{kernel['elapsed_ns'] / 1e6:.1f} ms, longest {kernel['longest_ns'] / 1e6:.3f} ms, "
                  f"zero-timeout {kernel['zero_timeout']}, finite {kernel['finite_timeout']}, "
                  f"infinite {kernel['infinite_timeout']}, result {poll['failure'] or 'passed'}", flush=True)

    rng = random.Random(763)
    heavy_rows = []
    for block in range(5):
        order = ["per-instruction", "interval-16"]
        rng.shuffle(order)
        for name in order:
            latency = polling.responsiveness(binaries / name, heavy, rng)
            heavy_rows.append({"block": block + 1, "variant": name, **latency})
        polling.output_json(results / "allocation-pause.json", heavy_rows)


if __name__ == "__main__":
    main()
