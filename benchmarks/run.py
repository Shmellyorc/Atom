#!/usr/bin/env python3
"""Measure equivalent Atom, Lua, LuaJIT, Go and Python workloads on Linux."""
import argparse
from decimal import Decimal
import hashlib
import json
import math
import os
from pathlib import Path
import shutil
import statistics
import subprocess
import sys

SOURCE = Path(__file__).resolve().parent
WORKLOADS = {
    "start": "Startup", "numeric": "Numeric", "structures": "Mixed structures", "packed": "Packed array",
    "dictionary": "Dictionary", "arrays": "Dynamic arrays", "calls": "Indirect calls",
    "closures": "Closures", "strings": "String processing", "particles": "Game particles",
    "game_grid": "Game tile collisions", "garbage": "Cyclic allocations", "streaming": "Streaming",
}


def measure(helper, command, env):
    child = subprocess.run([helper, *command], capture_output=True, text=True, env=env, timeout=180)
    if child.returncode:
        raise RuntimeError(f"{command} exited with {child.returncode}\n{child.stdout}{child.stderr}")
    marker, nanoseconds, rss = child.stderr.splitlines()[-1].split()
    assert marker == "measurement"
    return int(nanoseconds) / 1e6, int(rss), child.stdout.strip()


def samples(helper, commands, repetitions, env):
    results = {name: [] for name in commands}
    for trial in range(repetitions):
        order = list(commands)
        offset = trial % len(order)
        for name in order[offset:] + order[:offset]:
            results[name].append(measure(helper, commands[name], env))
    return results


def median(values, index):
    return statistics.median(sample[index] for sample in values)


def bare_size(path):
    return path.stat().st_size


def version(command, env):
    result = subprocess.run(command, text=True, capture_output=True, env=env, check=True, timeout=15)
    return (result.stdout + result.stderr).strip().splitlines()[0]


def release_toolchain(atom, required):
    manifest = atom.parent.parent / "release-build.json"
    if not manifest.is_file():
        if required:
            raise SystemExit(f"The release SDK must include {manifest}")
        return "cc", None
    recipe = json.loads(manifest.read_text(encoding="utf-8"))
    if recipe["platform"] != "linux" or recipe["features"]["JIT"] != "ON":
        raise SystemExit("The cross-language suite requires a Linux release SDK with MIR enabled")
    with atom.open("rb") as runtime:
        if hashlib.file_digest(runtime, "sha256").hexdigest() != recipe["atom_sha256"]:
            raise SystemExit("The Atom executable does not match its SDK manifest")
    toolchain = recipe["toolchain"]
    compiler = shutil.which(os.environ.get("ATOM_CC") or toolchain["compiler_executable"])
    image = toolchain["image"]
    if not compiler or version([compiler, "--version"], os.environ) != toolchain["compiler"]:
        raise SystemExit(f"Select the SDK's compiler with ATOM_CC or run in {image}")
    linker_name = version([compiler, "-print-prog-name=ld"], os.environ)
    linker = shutil.which(linker_name)
    if not linker or version([linker, "-v"], os.environ) != toolchain["linker"]:
        raise SystemExit(f"Select the SDK's linker through the compiler or run in {image}")
    if version(["getconf", "GNU_LIBC_VERSION"], os.environ) != toolchain["libc"]:
        raise SystemExit(f"The SDK's benchmark environment requires {toolchain['libc']}. Run in {image}")
    return compiler, recipe


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--atom", required=True, type=Path)
    parser.add_argument("--lua", required=True, type=Path)
    parser.add_argument("--luajit", required=True, type=Path)
    parser.add_argument("--go", required=True, type=Path)
    parser.add_argument("--output", required=True, type=Path)
    parser.add_argument("--require-release-build", action="store_true",
                        help="require a release manifest and its native toolchain")
    parser.add_argument("--samples", type=int, default=7)
    parser.add_argument("--steady-runs", type=int, default=5,
                        help="minimum additional runs for estimating warmed execution (0 disables)")
    parser.add_argument("--warmup-runs", type=int, default=8,
                        help="initial runs per process for the steady execution estimate")
    args = parser.parse_args()
    if args.samples < 2:
        parser.error("at least two samples are required")
    if args.steady_runs < 0:
        parser.error("steady-run count must be nonnegative")
    if args.warmup_runs < 1:
        parser.error("at least one warm-up run is required")
    paths = {name: getattr(args, name).resolve() for name in ("atom", "lua", "luajit", "go")}
    compiler, recipe = release_toolchain(paths["atom"], args.require_release_build)
    work = args.output.resolve()
    work.mkdir(parents=True, exist_ok=True)
    helper = work / "measure"
    subprocess.run([compiler, "-O2", "-std=c17", SOURCE / "measure.c", "-o", helper], check=True)
    affinity = os.sched_getaffinity(0)
    cpu = min(affinity)
    os.sched_setaffinity(0, {cpu})
    env = dict(os.environ, GOMAXPROCS="1", CGO_ENABLED="0", GOTOOLCHAIN="local",
               GOCACHE=str(work / "go-cache"),
               LUA_PATH=str(paths["luajit"].parent / "?.lua") + ";;")
    if recipe:
        env.update(ATOM_CC=compiler, GC_MARKERS="1")
    atom_source = SOURCE / "workload.atom"
    lua_source = SOURCE / "workload.lua"
    python_source = SOURCE / "workload.py"
    atom_bytecode, lua_bytecode = work / "workload.atomb", work / "workload.luac"
    luajit_bytecode = work / "workload.ljbc"
    aot, go = work / "workload-atom", work / "workload-go"
    python_bytecode = work / "workload.pyc"
    py_compile = "import py_compile,sys; py_compile.compile(sys.argv[1],sys.argv[2],doraise=True)"
    compile_commands = {
        "Atom bytecode": [paths["atom"], "compile", atom_source, "-o", atom_bytecode],
        "Atom AOT": [paths["atom"], "build", atom_source, "-o", aot],
        "Lua bytecode": [paths["lua"].with_name("luac"), "-o", lua_bytecode, lua_source],
        "LuaJIT bytecode": [paths["luajit"], "-b", lua_source, luajit_bytecode],
        "Go binary": [paths["go"], "build", "-trimpath", "-o", go, SOURCE / "workload.go"],
        "Python bytecode": [sys.executable, "-c", py_compile, python_source, python_bytecode],
    }
    for command in compile_commands.values():
        measure(helper, command, env)
    compilation = samples(helper, compile_commands, args.samples, env)
    executable = {
        "Atom VM": paths["atom"], "Atom JIT": paths["atom"], "Atom AOT": aot,
        "Lua": paths["lua"], "LuaJIT": paths["luajit"], "Go": go, "Python": Path(sys.executable),
    }
    commands = {
        "Atom VM": [paths["atom"], "run", atom_bytecode, "--vm", "--"],
        "Atom JIT": [paths["atom"], "run", atom_bytecode, "--jit", "--"],
        "Atom AOT": [aot], "Lua": [paths["lua"], lua_bytecode],
        "LuaJIT": [paths["luajit"], luajit_bytecode], "Go": [go],
        "Python": [sys.executable, python_bytecode],
    }
    runtime, warmups, repeated, repeat_counts = {}, {}, {}, {}
    for workload in WORKLOADS:
        workload_commands = {name: path + [workload] for name, path in commands.items()}
        result = samples(helper, workload_commands, args.samples if workload != "start" else args.samples * 3, env)
        checksums = {Decimal(entry[2]) for values in result.values() for entry in values}
        if len(checksums) != 1:
            raise ValueError(f"Different {workload} checksums: {result}")
        runtime[workload] = result
        if args.steady_runs and workload != "start":
            counts = {}
            for name, values in result.items():
                estimate = max(1.0, median(values, 0) - median(runtime["start"][name], 0))
                counts[name] = max(args.steady_runs, min(100, math.ceil(150 / estimate)))
            warm_commands = {name: path + [str(args.warmup_runs)] for name, path in workload_commands.items()}
            repeat_commands = {name: path + [str(args.warmup_runs + counts[name])]
                               for name, path in workload_commands.items()}
            warm = samples(helper, warm_commands, args.samples, env)
            repeats = samples(helper, repeat_commands, args.samples, env)
            checksum = next(iter(checksums))
            if any(Decimal(entry[2]) != checksum * args.warmup_runs
                   for values in warm.values() for entry in values):
                raise ValueError(f"Different warm-up {workload} checksums: {warm}")
            if any(Decimal(entry[2]) != checksum * (args.warmup_runs + counts[name])
                   for name, values in repeats.items() for entry in values):
                raise ValueError(f"Different repeated {workload} checksums: {repeats}")
            warmups[workload] = warm
            repeated[workload] = repeats
            repeat_counts[workload] = counts
        print(workload, next(iter(checksums)), flush=True)
    source_start = samples(helper, {
        "Atom source": [paths["atom"], "run", atom_source, "--", "start"],
        "Lua source": [paths["lua"], lua_source, "start"],
        "LuaJIT source": [paths["luajit"], lua_source, "start"],
        "Python source": [sys.executable, python_source, "start"],
    }, args.samples * 3, env)

    artifacts = dict(zip(compile_commands, (atom_bytecode, aot, lua_bytecode, luajit_bytecode, go, python_bytecode)))
    versions = {
        "Atom": version([paths["atom"], "version"], env),
        "Lua": version([paths["lua"], "-v"], env),
        "LuaJIT": version([paths["luajit"], "-v"], env),
        "Go": version([paths["go"], "version"], env),
        "Python": version([sys.executable, "--version"], env),
    }
    summary = [
        "# Local performance measurements", "",
        f"Linux x86-64, logical CPU {cpu}. Median of {args.samples} runs per row and "
        f"{args.samples * 3} runs for startup. Each workload starts in a new process. "
        "Run order rotates among runtimes. Compilation follows one warm-up and uses a warm Go build cache.",
        "", "Wall time includes process startup. RSS is the median peak resident set from the Linux child process. "
        "Executable bytes refer to the binaries on disk and omit external shared libraries. "
        "The Atom VM and JIT share a full-featured executable. Go's streaming workload uses an unbuffered "
        "goroutine channel. For packed arrays and particles, Lua uses immutable packed strings, LuaJIT uses FFI arrays, "
        "and Atom, Go, and Python use mutable contiguous storage.", "",
    ]
    summary.extend(f"- {label} — {value}" for label, value in versions.items())
    if recipe:
        summary.extend((f"- Release C compiler — {recipe['toolchain']['compiler']}",
                        f"- Release linker — {recipe['toolchain']['linker']}",
                        f"- Release flags — {recipe['c_flags_release']}, AOT {' '.join(recipe['aot_flags'])}"))
    summary += ["", "| Runtime | Executable KiB | Startup ms | Startup RSS KiB |", "| --- | ---: | ---: | ---: |"]
    for name, path in executable.items():
        values = runtime["start"][name]
        summary.append(f"| {name} | {bare_size(path)/1024:.1f} | {median(values, 0):.3f} | {median(values, 1):.0f} |")
    summary += ["", "| Source startup | Wall ms | Peak RSS KiB |", "| --- | ---: | ---: |"]
    for name, values in source_start.items():
        summary.append(f"| {name} | {median(values, 0):.3f} | {median(values, 1):.0f} |")
    summary += ["", "| Compiler output | Artifact KiB | Build ms | Peak RSS KiB |", "| --- | ---: | ---: | ---: |"]
    for name, values in compilation.items():
        summary.append(f"| {name} | {bare_size(artifacts[name])/1024:.1f} | "
                       f"{median(values, 0):.3f} | {median(values, 1):.0f} |")
    header = "| Workload | " + " | ".join(commands) + " |"
    separator = "| --- |" + " ---: |" * len(commands)
    workloads = [(name, label) for name, label in WORKLOADS.items() if name != "start"]
    for index, label in enumerate(("Execution wall time (ms)", "Peak RSS (KiB)")):
        summary += ["", f"## {label}", "", header, separator]
        for workload, title in workloads:
            values = [median(runtime[workload][name], index) for name in commands]
            summary.append("| " + title + " | " + " | ".join(f"{value:.3f}" for value in values) + " |")
    if repeated:
        summary += ["", "## Steady execution estimate (ms)", "",
                    f"The estimate compares {args.warmup_runs} initial iterations against a second sample with at "
                    f"least {args.steady_runs} additional iterations. Short workloads use more repetitions. "
                    "It subtracts the medians and divides by the additional iteration count, accounting for "
                    "startup and compilation during the initial iterations.",
                    "", header, separator]
        for workload, title in workloads:
            times = []
            for name in commands:
                additional = median(repeated[workload][name], 0) - median(warmups[workload][name], 0)
                times.append(additional / repeat_counts[workload][name])
            summary.append("| " + title + " | " + " | ".join(f"{value:.3f}" for value in times) + " |")
    (work / "results.md").write_text("\n".join(summary) + "\n")
    (work / "samples.json").write_text(json.dumps({
        "cpu": cpu, "compilation": compilation, "execution": runtime, "source_startup": source_start,
        "steady_runs": args.steady_runs, "repeat_counts": repeat_counts, "repeated_execution": repeated,
        "warmup_runs": args.warmup_runs, "warmup_execution": warmups,
        "versions": versions, "release_build": recipe,
        "executable_bytes": {name: bare_size(path) for name, path in executable.items()},
    }, indent=2) + "\n")


if __name__ == "__main__":
    main()
