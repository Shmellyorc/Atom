#!/usr/bin/env python3
"""Measure end-to-end AtomLS latency and Linux resident memory under editing."""

import argparse
import math
from pathlib import Path
import random
import statistics
import sys
import tempfile
import time

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tests/lsp"))
from client import Client, position, span  # noqa: E402


def milliseconds(operation):
    start = time.perf_counter_ns()
    operation()
    return (time.perf_counter_ns() - start) / 1_000_000


def summarize(name, durations):
    ordered = sorted(durations)
    def percentile(proportion):
        return ordered[math.ceil(len(ordered) * proportion) - 1]
    print(f"{name:<31} {statistics.median(ordered):7.3f} {percentile(.95):7.3f} "
          f"{percentile(.99):7.3f} {ordered[-1]:7.3f}")


def rss(process):
    try:
        status = Path(f"/proc/{process.pid}/status").read_text()
        return int(next(line.split()[1] for line in status.splitlines() if line.startswith("VmRSS:")))
    except (OSError, StopIteration):
        return None


def measure(executable, root, modules, samples):
    folder = root / f"modules-{modules}"
    folder.mkdir()
    for i in range(modules):
        uses = f"use './module-{i-1}.atom' as previous\n" if i else ""
        contents = uses + "export const layout = { x = f32, y = f32 }\n" + (
            "func helper(value, scale = 1):\n    return value * scale\n"
            "export func make(value):\n    return { x = helper(value), y = 0 }\n"
        ) + "".join(f"const sample_{j} = {j}\n" for j in range(30))
        (folder / f"module-{i}.atom").write_text(contents)
    source = (
        f"use './module-{modules-1}.atom' as level\n"
        "use math\n"
        "func tick(value, delta = 1):\n    return math.clamp(value + delta, 0, 100)\n"
        "player = level.make(5)\n"
        "layout = { x = f32, y = f32 }\n"
        "points = create(layout, 1000)\n"
        "score = tick(20, 2)\n"
        "print(points[0].x, player.x, score)\n"
    )
    uri = (folder / "main.atom").as_uri()
    samples_by_name = {name: [] for name in ("completion", "hover", "signatureHelp", "definition", "edit diagnostics")}
    points = {
        "completion": position(8, 16), "hover": position(3, 19),
        "signatureHelp": position(7, 15), "definition": position(7, 9),
    }
    initial = []
    for _ in range(12):
        start = time.perf_counter_ns()
        with Client(executable) as client:
            client.start(folder)
            initial.append((time.perf_counter_ns() - start) / 1_000_000)
            client.stop()
    with Client(executable) as client:
        client.start(folder)
        client.open(uri, source)
        assert not client.diagnostics(uri, 1)
        values = {}
        for method, point in points.items():
            values[method] = client.document(method, uri, point)
            assert values[method], (method, point)
        baseline = rss(client.process)
        jobs = list(points)
        rng = random.Random(2026)
        for i in range(samples):
            rng.shuffle(jobs)
            for method in jobs:
                elapsed = milliseconds(lambda: client.document(method, uri, points[method]))
                samples_by_name[method].append(elapsed)
            def change():
                client.change(uri, i + 2, {"text": str(i % 10), "range": span(7, 13, 14)})
                client.diagnostics(uri, i + 2)
            samples_by_name["edit diagnostics"].append(milliseconds(change))
        final = rss(client.process)
        client.stop()
    print(f"\n{modules} modules, {samples} request/edit cycles")
    print(f"{'Operation':<31} {'p50 ms':>7} {'p95 ms':>7} {'p99 ms':>7} {'max ms':>7}")
    summarize("startup and initialize", initial)
    for name, result in samples_by_name.items():
        summarize(name, result)
    if baseline is not None:
        print(f"Resident memory: {baseline / 1024:.1f} MiB warm, {final / 1024:.1f} MiB after edits")


if __name__ == "__main__":
    args = argparse.ArgumentParser(description=__doc__)
    args.add_argument("atomls", type=Path)
    args.add_argument("--samples", type=int, default=1000)
    options = args.parse_args()
    with tempfile.TemporaryDirectory(prefix="atomls-measure-") as directory:
        for modules in (4, 250):
            measure(options.atomls, Path(directory), modules, options.samples)
