#!/usr/bin/env python3
"""Benchmark Atom VM, JIT and AOT against equivalent Linux workloads."""
import argparse
from dataclasses import asdict, dataclass
import hashlib
import json
import math
import os
from pathlib import Path
import platform
import shlex
import shutil
import statistics
import subprocess

from catalog import GROUPS, SAMPLE, SEED, SIZES, WORKLOADS

SOURCE = Path(__file__).resolve().parent
MIR_WARMUPS = 12


@dataclass(frozen=True)
class Process:
    wall_ms: float
    rss_kib: int
    stdout: str


@dataclass(frozen=True)
class Runtime:
    command: tuple
    executable: Path
    artifact: Path
    allocation: str | None
    peer: str = ""
    mode: str = ""


def invoke(command, env, timeout=180):
    result = subprocess.run(command, text=True, capture_output=True, env=env, timeout=timeout)
    if result.returncode:
        raise RuntimeError(f"{shlex.join(map(str, command))} returned {result.returncode}\n"
                           f"{result.stdout}{result.stderr}")
    return result


def measure(helper, command, env):
    child = invoke((helper, *command), env)
    marker, elapsed, rss = child.stderr.splitlines()[-1].split()
    if marker != "measurement":
        raise ValueError(f"Missing process measurements for {command}")
    return Process(int(elapsed) / 1e6, int(rss), child.stdout.strip())


def version(command, env):
    result = invoke(command, env)
    return (result.stdout + result.stderr).strip().splitlines()[0]


def sha256(path):
    with path.open("rb") as file:
        return hashlib.file_digest(file, "sha256").hexdigest()


def release_manifest(atom, compiler, env, required):
    manifest = atom.parent.parent / "release-build.json"
    if not manifest.is_file():
        if required:
            raise ValueError(f"Missing release manifest {manifest}")
        return None
    recipe = json.loads(manifest.read_text(encoding="utf-8"))
    toolchain = recipe["toolchain"]
    if recipe["platform"] != "linux" or recipe["features"]["JIT"] != "ON":
        raise ValueError(f"Expected a Linux release SDK with MIR at {atom}")
    if sha256(atom) != recipe["atom_sha256"]:
        raise ValueError(f"{atom} does not match the release manifest")
    linker = version((compiler, "-print-prog-name=ld"), env)
    if (version((compiler, "--version"), env) != toolchain["compiler"]
            or version((linker, "-v"), env) != toolchain["linker"]
            or version(("getconf", "GNU_LIBC_VERSION"), env) != toolchain["libc"]):
        raise ValueError(f"Run the SDK benchmark in {toolchain['image']}")
    return recipe


def rotated(mapping, index):
    keys = list(mapping)
    offset = index % len(keys)
    return keys[offset:] + keys[:offset]


def build_artifacts(args, directory, helper, fixture, env):
    source = SOURCE / "expanded.atom"
    runners, build, source_start, provenance = {}, {}, {}, {}
    for label, atom in [*args.baseline, ("Final", args.atom)]:
        atom = atom.resolve()
        provenance[label] = {
            "version": version((atom, "version"), env), "sha256": sha256(atom), "path": str(atom),
            "release_manifest": release_manifest(atom, args.aot_cc, env, args.require_release_build and label == "Final"),
        }
        # Numeric folders avoid collisions between labels and peer artifacts.
        destination = directory / f"atom-{len(provenance)}"
        destination.mkdir(exist_ok=True)
        bytecode = destination / "expanded.atomb"
        native = destination / "expanded"
        build[f"{label} bytecode"] = ((atom, "compile", source, "-o", bytecode), bytecode)
        build[f"{label} AOT"] = (
            (atom, "build", source, "-o", native, "--resource", f"sample={fixture}"), native,
        )
        source_start[f"{label} source"] = (atom, "run", source, "--vm", "--", "start")
        for mode in ("VM", "JIT"):
            command = (atom, "run", bytecode, f"--{mode.lower()}", "--")
            runners[f"{label} {mode}"] = Runtime(command, atom, bytecode, "total_allocated", mode=mode)
        runners[f"{label} AOT"] = Runtime((native,), native, native, "total_allocated", mode="AOT")

    for key, label, peer in (("lua", "Lua", "l"), ("luajit", "LuaJIT", "j")):
        executable = getattr(args, key)
        if not executable:
            continue
        executable = executable.resolve()
        headers = getattr(args, f"{key}_include") or executable.parent
        if not (headers / "lua.h").is_file():
            raise ValueError(f"Pass --{key}-include with headers matching {executable}")
        clock = directory / f"{key}-clock.so"
        invoke((args.cc, "-O2", "-std=c17", "-shared", "-fPIC", f"-I{headers}", SOURCE / "clock.c", "-o", clock), env)
        lua_source = SOURCE / "expanded.lua"
        bytecode = directory / f"expanded.{key}bc"
        command = ((executable.with_name("luac"), "-o", bytecode, lua_source) if key == "lua"
                   else (executable, "-b", lua_source, bytecode))
        build[f"{label} bytecode"] = (command, bytecode)
        source_start[f"{label} source"] = (executable, lua_source, "start")
        runners[label] = Runtime((executable, bytecode), executable, bytecode, "net_heap_change", peer=peer)
        provenance[label] = {"version": version((executable, "-v"), env), "sha256": sha256(executable)}
        env["LUA_PATH"] = str(executable.parent / "?.lua") + ";;" if key == "luajit" else env.get("LUA_PATH", ";;")

    if args.go:
        executable = directory / "expanded-go"
        sources = sorted((SOURCE / "go").glob("*.go"))
        build["Go executable"] = ((args.go.resolve(), "build", "-trimpath", "-o", executable, *sources), executable)
        runners["Go"] = Runtime((executable,), executable, executable, "total_allocated", "g")
        provenance["Go"] = {"version": version((args.go.resolve(), "version"), env)}

    if args.library_headers:
        sdk = args.atom.resolve().parent.parent / "lib" / "atom"
        yyjson, openssl = args.library_headers
        executable = directory / "dependency-controls"
        build["C dependencies"] = (
            (args.cc, "-O2", "-std=c17", f"-I{yyjson}", f"-I{openssl}", SOURCE / "dependencies.c",
             sdk / "libatom_json.a", sdk / "libcrypto.a", "-lm", "-ldl", "-pthread", "-o", executable),
            executable,
        )
        runners["C dependencies"] = Runtime((executable,), executable, executable, None, "c")

    # Prime on-disk caches. Go's compilation samples use this same warmed cache.
    for command, _ in build.values():
        invoke(command, env)
    compilation = {
        label: {"bytes": artifact.stat().st_size, "samples": []} for label, (_, artifact) in build.items()
    }
    for index in range(args.compile_samples):
        for label in rotated(build, index):
            compilation[label]["samples"].append(asdict(measure(helper, build[label][0], env)))
    artifacts = {
        name: {
            "executable_bytes": runner.executable.stat().st_size,
            "artifact_bytes": runner.artifact.stat().st_size,
            "allocation_metric": runner.allocation,
        }
        for name, runner in runners.items()
    }
    return runners, compilation, artifacts, source_start, provenance


def execution_command(runtime, case, size, seed, warmups, runs, native, fixture, group, directory, check_jit=False):
    tail = (case, str(size), str(seed), str(warmups), str(runs), native, fixture)
    if runtime.peer in ("l", "j"):
        key = "lua" if runtime.peer == "l" else "luajit"
        return (*runtime.command, *tail, directory / f"{key}-clock.so", SOURCE / "expanded-jit.lua")
    command = (*runtime.command, *tail, group)
    return (*command, "check-jit") if check_jit else command


def result(process, repeats, runtime):
    checksum, elapsed, allocated, collections, *jit = process.stdout.split()
    checksum = int(checksum)
    seconds = float(elapsed)
    if not math.isfinite(seconds) or seconds < 0:
        raise ValueError(f"Invalid in-process duration {elapsed}")
    sample = {
        "checksum": checksum, "runs": repeats,
        "in_process_ms": seconds * 1000 / repeats,
        "wall_ms": process.wall_ms, "rss_kib": process.rss_kib,
        "allocated_bytes": int(allocated) / repeats if runtime.allocation else None,
        "collections": int(collections) if runtime.allocation == "total_allocated" else None,
    }
    if jit:
        before, after = map(int, jit)
        sample.update(jit_before=before, jit_compilations=after - before)
    return sample


def sample_workload(args, case, size, runtimes, helper, native, fixture, directory, env, expected=None):
    group, peers = WORKLOADS.get(case, ("", "ljgc"))
    active = {
        name: runtime for name, runtime in runtimes.items()
        if (not runtime.peer or runtime.peer in peers) and (case != "read_resource" or runtime.mode == "AOT")
    }
    rows = {name: {"cold": [], "warm": []} for name in active}
    counts = {}
    warmup_counts = {name: args.warmup_runs for name in active}
    trials = args.samples * 3 if case == "start" else args.samples
    phases = ("cold", "warm") if case != "start" and args.steady_runs else ("cold",)
    for index in range(trials):
        for name in rotated(active, index):
            runtime = active[name]
            for phase in phases:
                warmed = phase == "warm"
                runs = counts.get(name, 1) if warmed else 1
                if index == 0 and warmed and runtime.mode == "JIT":
                    checks = rows[name]["jit_warmup_checks"] = []
                    for warmups in dict.fromkeys((args.warmup_runs, max(args.warmup_runs, 24),
                                                 max(args.warmup_runs, 48), max(args.warmup_runs, 96))):
                        probe = execution_command(runtime, case, size, args.seed, warmups, runs, native, fixture,
                                                  group, directory, check_jit=True)
                        check = result(measure(helper, probe, env), runs, runtime)
                        if check["checksum"] != expected * runs:
                            raise ValueError(f"{name} {case} size={size} seed={args.seed}: mismatched warmup check")
                        checks.append(dict(check, warmups=warmups))
                        warmup_counts[name] = warmups
                        if check["jit_compilations"] == 0:
                            break
                command = execution_command(runtime, case, size, args.seed, warmup_counts[name] if warmed else 0,
                                            runs, native, fixture, group, directory)
                sample = result(measure(helper, command, env), runs, runtime)
                if expected is None:
                    expected = sample["checksum"]
                if sample["checksum"] != expected * runs:
                    raise ValueError(f"{name} {case} size={size} seed={args.seed}: "
                                     f"expected {expected * runs}, got {sample['checksum']} ({phase})")
                if index == 0 and not warmed:
                    estimate = max(0.0001, sample["in_process_ms"])
                    counts[name] = max(args.steady_runs, min(256, math.ceil(args.target_ms / estimate)))
                rows[name][phase].append(sample)
                if index == 0 and phase == "cold" and runtime.mode == "JIT" and case != "start":
                    probe = execution_command(runtime, case, size, args.seed, 0, 1, native, fixture, group,
                                              directory, check_jit=True)
                    first_call = result(measure(helper, probe, env), 1, runtime)
                    if first_call["checksum"] != expected:
                        raise ValueError(f"{name} {case} size={size} seed={args.seed}: mismatched first call check")
                    rows[name]["jit_first_call_check"] = first_call
    return {"checksum": expected, "runtimes": rows}


def median(records, field):
    return statistics.median(record[field] for record in records)


def write_summary(path, results):
    lines = ["# Benchmark results", "",
             "Median milliseconds per workload. Cold wall time includes startup. Warm time uses the runtime's monotonic clock.",
             "Warm batches with a positive final MIR compilation probe are available in the raw data.",
             "", "| Workload | Size | Runtime | Cold ms | Warm ms | Cold RSS KiB | Warm RSS KiB | Warm heap B |",
             "| --- | ---: | --- | ---: | ---: | ---: | ---: | ---: |"]
    for key, case in results["workloads"].items():
        name, size = key.split("/")
        for runtime, phases in case["runtimes"].items():
            cold, warm = phases["cold"], phases["warm"]
            checks = phases.get("jit_warmup_checks")
            if checks and checks[-1]["jit_compilations"]:
                warm = []
            warm_ms = f"{median(warm, 'in_process_ms'):.3f}" if warm else ""
            warm_rss = f"{median(warm, 'rss_kib'):.0f}" if warm else ""
            allocated = ""
            if warm and warm[0]["allocated_bytes"] is not None:
                allocated = f"{median(warm, 'allocated_bytes'):.0f}"
            lines.append(f"| {name} | {size} | {runtime} | {median(cold, 'wall_ms'):.3f} | "
                         f"{warm_ms} | {median(cold, 'rss_kib'):.0f} | {warm_rss} | {allocated} |")
    lines += ["", "Lua allocation columns show net heap change. Atom and Go report cumulative managed allocation.",
              "", "| Runtime | Executable bytes | Artifact bytes |", "| --- | ---: | ---: |"]
    for name, item in results["artifacts"].items():
        lines.append(f"| {name} | {item['executable_bytes']} | {item['artifact_bytes']} |")
    lines += ["", "| Build target | Output bytes | Wall ms | Peak RSS KiB |", "| --- | ---: | ---: | ---: |"]
    for name, item in results["compilation"].items():
        lines.append(f"| {name} | {item['bytes']} | {median(item['samples'], 'wall_ms'):.3f} | "
                     f"{median(item['samples'], 'rss_kib'):.0f} |")
    lines += ["", "| Source startup | Wall ms | RSS KiB |", "| --- | ---: | ---: |"]
    for name, samples in results["source_start"].items():
        lines.append(f"| {name} | {median(samples, 'wall_ms'):.3f} | {median(samples, 'rss_kib'):.0f} |")
    path.write_text("\n".join(lines) + "\n", encoding="utf-8")


def options():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--atom", type=Path)
    parser.add_argument("--baseline", action="append", default=[], metavar="NAME=ATOM")
    parser.add_argument("--lua", type=Path)
    parser.add_argument("--lua-include", type=Path)
    parser.add_argument("--luajit", type=Path)
    parser.add_argument("--luajit-include", type=Path)
    parser.add_argument("--go", type=Path)
    parser.add_argument("--library-headers", type=Path, nargs=2, metavar=("YYJSON", "OPENSSL"),
                        help="enable direct dependency controls with headers matching the final SDK")
    parser.add_argument("--cc", default="cc", help="C compiler for benchmark helpers")
    parser.add_argument("--aot-cc", default=os.environ.get("ATOM_CC"))
    parser.add_argument("--output", type=Path)
    parser.add_argument("--require-release-build", action="store_true", help="require a manifest for --atom")
    parser.add_argument("--samples", type=int, default=5)
    parser.add_argument("--compile-samples", type=int, help="compiler samples after priming (default: up to 3)")
    parser.add_argument("--steady-runs", type=int, default=3, help="minimum timed calls per warm sample (0 disables)")
    parser.add_argument("--warmup-runs", type=int, default=MIR_WARMUPS)
    parser.add_argument("--target-ms", type=float, default=16, help="target duration per warm sample, up to 256 calls")
    parser.add_argument("--cpu", type=int)
    parser.add_argument("--build-cpus", type=int, nargs="+", help="CPU set used for artifact compilation")
    parser.add_argument("--parallel-cpus", type=int, nargs="+", help="CPU set used only for the parallel workload")
    parser.add_argument("--size", type=int, action="append", help="workload size (repeatable)")
    parser.add_argument("--seed", type=int, default=SEED)
    parser.add_argument("--workload", action="append", metavar="GROUP_OR_CASE", choices=[*GROUPS, *WORKLOADS],
                        help="workload or group to execute (repeatable)")
    parser.add_argument("--list", action="store_true")
    args = parser.parse_args()
    if args.list:
        for group, cases in GROUPS.items():
            print(f"{group}: {', '.join(cases)}")
        parser.exit()
    if not args.atom or not args.output:
        parser.error("--atom and --output are required")
    if args.compile_samples is None:
        args.compile_samples = min(3, args.samples)
    if (args.samples < 1 or args.compile_samples < 1 or args.warmup_runs < 1 or args.steady_runs < 0
            or not 0 <= args.target_ms < 10000):
        parser.error("invalid sample counts or target duration")
    if not 1 <= args.seed <= 65535:
        parser.error("--seed must be in 1..65535")
    args.size = list(dict.fromkeys(args.size or SIZES))
    if any(not 32 <= size <= 65536 for size in args.size):
        parser.error("sizes must be in 32..65536")
    labels = {"Final", "Lua", "LuaJIT", "Go", "C dependencies"}
    baselines = []
    for value in args.baseline:
        name, separator, path = value.partition("=")
        if not separator or not name or not path or name in labels:
            parser.error("--baseline requires a distinct NAME=ATOM value")
        baselines.append((name, Path(path)))
        labels.add(name)
    args.baseline = baselines
    return args


def main():
    args = options()
    directory = args.output.resolve()
    directory.mkdir(parents=True, exist_ok=True)
    if not hasattr(os, "sched_getaffinity"):
        raise SystemExit("The benchmark driver requires Linux CPU affinity and wait4 measurements")
    affinity = os.sched_getaffinity(0)
    cpu = min(affinity) if args.cpu is None else args.cpu
    build_cpus = set(args.build_cpus or [cpu])
    parallel_cpus = set(args.parallel_cpus or [cpu])
    if cpu not in affinity or not build_cpus <= affinity or not parallel_cpus <= affinity:
        raise SystemExit(f"Requested CPUs must be in the available affinity set {sorted(affinity)}")
    os.sched_setaffinity(0, {cpu})
    compiler_name = args.aot_cc
    if compiler_name is None:
        manifest = args.atom.resolve().parent.parent / "release-build.json"
        if manifest.is_file():
            recipe = json.loads(manifest.read_text(encoding="utf-8"))
            compiler_name = recipe["toolchain"]["compiler_executable"]
        else:
            compiler_name = "cc"
    compiler = shutil.which(compiler_name)
    if not compiler:
        raise SystemExit(f"AOT compiler unavailable: {compiler_name}")
    args.aot_cc = compiler
    env = dict(os.environ, ATOM_CC=compiler, GC_MARKERS="1", GOMAXPROCS="1", CGO_ENABLED="0",
               GOTOOLCHAIN="local", GOCACHE=str(directory / "go-cache"))
    helper = directory / "measure"
    native = directory / "native.so"
    fixture = directory / "sample.txt"
    fixture.write_text(SAMPLE, encoding="utf-8")

    invoke((args.cc, "-O2", "-std=c17", SOURCE / "measure.c", "-o", helper), env)
    invoke((args.cc, "-O2", "-std=c17", "-shared", "-fPIC", SOURCE / "cases/native.c", "-o", native), env)
    os.sched_setaffinity(0, build_cpus)
    runtimes, compilation, artifacts, source, provenance = build_artifacts(args, directory, helper, fixture, env)
    os.sched_setaffinity(0, {cpu})
    results = {
        "environment": {"kernel": platform.release(), "machine": platform.machine(), "cpu": cpu,
                        "build_cpus": sorted(build_cpus), "parallel_cpus": sorted(parallel_cpus),
                        "seed": args.seed, "samples": args.samples,
                        "compile_samples": args.compile_samples,
                        "warmups": args.warmup_runs, "steady_runs": args.steady_runs, "target_ms": args.target_ms,
                        "aot_compiler": version((compiler, "--version"), env),
                        "aot_sysroot": invoke((compiler, "-print-sysroot"), env).stdout.strip(),
                        "host_libc": version(("getconf", "GNU_LIBC_VERSION"), env),
                        "helper_compiler": version((args.cc, "--version"), env)},
        "provenance": provenance, "artifacts": artifacts, "compilation": compilation,
        "source_start": {label: [] for label in source}, "workloads": {},
    }
    for index in range(args.samples * 3):
        for label in rotated(source, index):
            startup = measure(helper, source[label], env)
            if startup.stdout != "0 0 0 0":
                raise ValueError(f"Unexpected source startup output from {label}: {startup.stdout}")
            results["source_start"][label].append(asdict(startup))
    results["workloads"]["start/0"] = sample_workload(args, "start", 0, runtimes, helper, native, fixture,
                                                      directory, env, 0)
    targets = args.workload or list(WORKLOADS)
    cases = dict.fromkeys(case for target in targets for case in GROUPS.get(target, (target,)))
    oracle_path = SOURCE / "checksums.json"
    oracles = json.loads(oracle_path.read_text(encoding="utf-8")) if oracle_path.is_file() else {}
    for case in cases:
        if case == "parallel":
            os.sched_setaffinity(0, parallel_cpus)
        case_env = dict(env, GOMAXPROCS=str(len(parallel_cpus))) if case == "parallel" else env
        for size in args.size:
            key = f"{case}/{size}"
            expected = oracles.get(str(args.seed), {}).get(key)
            measured = sample_workload(args, case, size, runtimes, helper, native, fixture, directory,
                                       case_env, expected)
            results["workloads"][key] = measured
            print(key, measured["checksum"], flush=True)
        if case == "parallel":
            os.sched_setaffinity(0, {cpu})
    (directory / "results.json").write_text(json.dumps(results, indent=2) + "\n", encoding="utf-8")
    write_summary(directory / "results.md", results)


if __name__ == "__main__":
    main()
