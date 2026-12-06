#!/usr/bin/env python3
"""Compare two installed Atom CLIs on the same Linux workstation."""
import argparse
from collections import defaultdict
from dataclasses import dataclass
import json
import math
import os
from pathlib import Path
import platform
import random
import shutil
import statistics
from types import SimpleNamespace

from catalog import SAMPLE, WORKLOADS
import run as bench


CASES = (
    "direct", "indirect", "integer", "while_loop", "try_body", "packed_bulk", "packed_records",
    "ffi_scalar", "ffi_pointer", "tiles", "entities", "array_index", "dictionary_lookup", "coroutine_switch",
)
MODES = ("VM", "JIT", "AOT")
REVISIONS = ("Baseline", "Final")
CASE_LIMIT = 1.05
SUITE_LIMIT = 1.02


@dataclass(frozen=True)
class Check:
    mode: str
    workload: str
    cpu: int | None = None
    seed: int | None = None

    @property
    def name(self):
        return f"{self.mode}/{self.workload}"

    @property
    def context(self):
        parts = [self.name]
        if self.cpu is not None:
            parts.append(f"cpu-{self.cpu}")
        if self.seed is not None:
            parts.append(f"seed-{self.seed}")
        return "/".join(parts)


def options():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--baseline", required=True, type=Path, help="installed baseline Atom executable")
    parser.add_argument("--candidate", required=True, type=Path, help="installed candidate Atom executable")
    parser.add_argument("--cc", required=True, type=Path, help="pinned GCC 16.2.0 executable or wrapper")
    parser.add_argument("--output", required=True, type=Path)
    parser.add_argument("--cpu", required=True, nargs="+", type=int, help="physical-core representatives")
    parser.add_argument("--mode", nargs="+", choices=MODES, default=MODES)
    parser.add_argument("--case", nargs="+", choices=CASES, default=CASES)
    parser.add_argument("--samples", type=int, default=9)
    parser.add_argument("--retest-samples", type=int, default=15)
    parser.add_argument("--target-ms", type=int, default=45)
    args = parser.parse_args()
    if min(args.samples, args.retest_samples, args.target_ms) < 1:
        parser.error("sample counts and target duration must be positive")
    if not hasattr(os, "sched_getaffinity"):
        parser.error("the gate requires Linux CPU affinity and wait4 measurements")
    if len(set(args.cpu)) != len(args.cpu) or not set(args.cpu) <= os.sched_getaffinity(0):
        parser.error("choose distinct CPUs from the available affinity set")
    cores = []
    for cpu in args.cpu:
        topology = Path(f"/sys/devices/system/cpu/cpu{cpu}/topology")
        try:
            cores.append(tuple((topology / key).read_text().strip() for key in ("physical_package_id", "core_id")))
        except OSError:
            break
    else:
        if len(set(cores)) != len(cores):
            parser.error("choose one logical CPU per physical core")
    return args


def prepare(args, directory, env):
    helper, fixture, library = (directory / name for name in ("measure", "sample.txt", "native.so"))
    fixture.write_text(SAMPLE, encoding="utf-8")
    bench.invoke((args.cc, "-O2", "-std=c17", bench.SOURCE / "measure.c", "-o", helper), env)
    bench.invoke((args.cc, "-O2", "-std=c17", "-shared", "-fPIC", bench.SOURCE / "cases/native.c",
                  "-o", library), env)
    inputs = SimpleNamespace(atom=args.candidate, aot_cc=args.cc, cc=args.cc, require_release_build=False,
                             baseline=[("Baseline", args.baseline)], lua=None, luajit=None, go=None,
                             library_headers=None, compile_samples=0)
    runtimes, _, artifacts, _, provenance = bench.build_artifacts(inputs, directory, helper, fixture, env)
    hashes = {path: bench.sha256(path) for path in {runtime.artifact for runtime in runtimes.values()}}
    for name, runtime in runtimes.items():
        artifacts[name]["artifact_sha256"] = hashes[runtime.artifact]
    return helper, fixture, library, runtimes, artifacts, provenance


def paired(sample, count, rng):
    pairs = []
    for _ in range(count):
        order = list(REVISIONS)
        rng.shuffle(order)
        pairs.append({revision: sample(revision) for revision in order})
    return pairs


def warm_samples(check, runtimes, helper, fixture, library, env, expected, target, count, rng):
    mode, case, seed = check.mode, check.workload, check.seed
    size = 512 if case == "try_body" else 4096
    group = WORKLOADS[case][0]
    warmups = bench.MIR_WARMUPS if mode == "JIT" else 5

    def sample(revision, runs, check_jit=False):
        runtime = runtimes[f"{revision} {mode}"]
        command = bench.execution_command(runtime, case, size, seed, warmups, runs, library, fixture,
                                          group, fixture.parent, check_jit=check_jit)
        process = bench.measure(helper, command, env)
        result = bench.result(process, runs, runtime)
        if expected is not None and result["checksum"] != expected * runs:
            raise ValueError(f"{revision} {check.context} returned {result['checksum']}, expected {expected * runs}")
        if result["in_process_ms"] <= 0:
            raise ValueError(f"{revision} {check.context} returned a zero duration")
        return dict(result, ms=result["in_process_ms"])

    baseline = sample("Baseline", 1)
    if expected is None:
        expected = baseline["checksum"]
    estimate = max(baseline["ms"], sample("Final", 1)["ms"])
    runs = max(3, min(1024, math.ceil(target / max(estimate, 0.001))))
    if mode == "JIT":
        for revision in REVISIONS:
            probe = sample(revision, runs, check_jit=True)
            if probe["jit_compilations"]:
                raise ValueError(f"{revision} {check.context} compiled during the warmup check at {warmups} warmups")
    return paired(lambda revision: sample(revision, runs), count, rng)


def wall_samples(check, runtimes, helper, fixture, library, env, count, rng):
    def sample(revision):
        runtime = runtimes[f"{revision} VM"]
        if check.mode == "CLI":
            command = bench.execution_command(runtime, "start", 0, 37, 0, 1, library, fixture, "", fixture.parent)
        else:
            output = runtimes[f"{revision} AOT"].artifact.with_name("gate-build")
            command = (runtime.executable, "build", bench.SOURCE / "expanded.atom", "-o", output,
                       "--resource", f"sample={fixture}")
        result = bench.measure(helper, command, env)
        if check.mode == "CLI" and result.stdout != "0 0 0 0":
            raise ValueError(f"{revision} CLI startup returned {result.stdout!r}")
        return {"ms": result.wall_ms, "rss_kib": result.rss_kib}

    return paired(sample, count, rng)


def summarize(data):
    groups = defaultdict(list)
    contexts = {}
    for check, samples in data.items():
        ratio = statistics.median(pair["Final"]["ms"] / pair["Baseline"]["ms"] for pair in samples)
        groups[check.name].append(ratio)
        contexts[check] = ratio
    return contexts, {name: statistics.geometric_mean(values) for name, values in groups.items()}


def percent(ratio):
    return f"{100 * (ratio - 1):+.1f}%"


def main():
    args = options()
    directory = args.output.resolve()
    directory.mkdir(parents=True, exist_ok=True)
    compiler = shutil.which(args.cc)
    if compiler is None:
        raise SystemExit(f"Compiler unavailable: {args.cc}")
    args.cc = Path(compiler).absolute()
    env = dict(os.environ, ATOM_CC=str(args.cc), GC_MARKERS="1", LC_ALL="C")
    if bench.version((args.cc, "-dumpfullversion"), env) != "16.2.0":
        raise SystemExit("The performance gate requires GCC 16.2.0")
    affinity = os.sched_getaffinity(0)
    os.sched_setaffinity(0, args.cpu)
    helper, fixture, library, runtimes, artifacts, provenance = prepare(args, directory, env)
    oracle = json.loads((bench.SOURCE / "checksums.json").read_text(encoding="utf-8"))
    rng = random.Random(16_020)
    checks = [Check("AOT", "compile")]
    for cpu in args.cpu:
        checks.append(Check("CLI", "startup", cpu))
        checks.extend(Check(mode, name, cpu, seed) for seed in (37, 61)
                      for mode in dict.fromkeys(args.mode) for name in dict.fromkeys(args.case))

    def measure(check, longer=False):
        os.sched_setaffinity(0, {check.cpu} if check.cpu is not None else args.cpu)
        count = args.retest_samples if longer else args.samples
        if check.seed is not None:
            size = 512 if check.workload == "try_body" else 4096
            expected = oracle.get(str(check.seed), {}).get(f"{check.workload}/{size}")
            target = args.target_ms * (3 if longer else 1)
            return warm_samples(check, runtimes, helper, fixture, library, env, expected, target, count, rng)
        count = max(5 if longer else 3, count // 3) if check.cpu is None else 3 * count
        return wall_samples(check, runtimes, helper, fixture, library, env, count, rng)

    try:
        first = {check: measure(check) for check in checks}
        initial_contexts, initial = summarize(first)
        overall = statistics.geometric_mean(initial.values())
        investigate = {check.name for check, ratio in initial_contexts.items() if ratio > CASE_LIMIT}
        if overall > SUITE_LIMIT:
            investigate.update(initial)
        longest = {check: measure(check, longer=True) for check in checks if check.name in investigate}
    finally:
        os.sched_setaffinity(0, affinity)

    repeated_contexts, repeated = summarize(longest)
    suite_retest = statistics.geometric_mean(repeated.values()) if initial.keys() == repeated.keys() else None
    flags = [name for name, ratio in repeated.items() if initial[name] > CASE_LIMIT and ratio > CASE_LIMIT]
    flags.extend(check.context for check, ratio in repeated_contexts.items()
                 if check.name not in flags and initial_contexts[check] > CASE_LIMIT and ratio > CASE_LIMIT)
    if overall > SUITE_LIMIT and suite_retest is not None and suite_retest > SUITE_LIMIT:
        flags.append("suite geometric mean")
    result = {
        "environment": {"kernel": platform.release(), "machine": platform.machine(),
                        "cpus": args.cpu, "seeds": [37, 61],
                        "compiler": bench.version((args.cc, "--version"), env),
                        "target_ms": args.target_ms, "samples": args.samples,
                        "retest_samples": args.retest_samples,
                        "warmups": {"VM": 5, "JIT": bench.MIR_WARMUPS, "AOT": 5}},
        "provenance": provenance, "artifacts": artifacts, "initial_ratios": initial,
        "retest_ratios": repeated, "suite_ratio": overall, "suite_retest_ratio": suite_retest, "flags": flags,
        "samples": {check.context: {"initial": samples, "retest": longest.get(check)}
                    for check, samples in first.items()},
    }
    (directory / "results.json").write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
    lines = ["# Atom CLI performance gate", "",
             f"Suite geometric mean change {percent(overall)}", "",
             "| Workload | Initial | Longer retest |", "| --- | ---: | ---: |"]
    if suite_retest is not None:
        lines[2] += f", longer retest {percent(suite_retest)}"
    for name, ratio in initial.items():
        lines.append(f"| {name} | {percent(ratio)} | {percent(repeated[name]) if name in repeated else '—'} |")
    lines += ["", "Repeated investigation flags", "", *(f"- {flag}" for flag in flags)]
    if not flags:
        lines.append("None.")
    (directory / "results.md").write_text("\n".join(lines) + "\n", encoding="utf-8")
    print("\n".join(lines))


if __name__ == "__main__":
    main()
