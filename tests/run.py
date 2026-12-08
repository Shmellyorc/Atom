#!/usr/bin/env python3
"""Install Atom into a scratch prefix and test the installed CLI and SDK."""
import argparse
import os
from pathlib import Path
import re
import shlex
import shutil
import signal
import subprocess
import sys
import tempfile
import time

ROOT = Path(__file__).resolve().parents[1]
TESTS = ROOT / "tests"
WINDOWS = sys.platform == "win32"
LINUX = sys.platform.startswith("linux")
PLATFORM = "windows" if WINDOWS else "linux" if LINUX else "macos"
EXE = ".exe" if WINDOWS else ""
LIBRARY = ".dll" if WINDOWS else ".so" if LINUX else ".dylib"
SANITIZER_FLAGS = "-fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer"


def command(*args, env=None, cwd=ROOT, expected=0):
    args = [str(arg) for arg in args]
    result = subprocess.run(args, encoding="utf-8", errors="replace", capture_output=True,
                            env=env, cwd=cwd, timeout=180)
    if (expected == 0 and result.returncode != 0) or (expected != 0 and result.returncode == 0):
        raise AssertionError(f"{shlex.join(args)} returned {result.returncode}\n{result.stdout}{result.stderr}")
    return result.stdout.strip(), result.stderr.strip()


def conformance(atom, work, env, name, jit, arguments=()):
    src = TESTS / f"{name}.atom"
    expected = command(atom, "run", src, "--vm", "--", *arguments, env=env)[0]
    bytecode = work / f"{name}.atomb"
    native = work / f"{name}-native{EXE}"
    command(atom, "compile", src, "-o", bytecode, env=env)
    mode = "--jit" if jit else "--vm"
    assert command(atom, "run", bytecode, mode, "--", *arguments, env=env)[0] == expected
    command(atom, "build", src, "-o", native, env=env)
    assert command(native, *arguments, env=env)[0] == expected
    print(name, expected, flush=True)


def native_execution(atom, work, env, jit):
    src = TESTS / "native-execution.atom"
    instruction_counts = []
    for mode in (("vm", "jit") if jit else ("vm",)):
        output = command(atom, "run", src, f"--{mode}", "--", mode, env=env)[0]
        instruction_counts.append(int(output.split()[1]))
        print(output, flush=True)
    native = work / f"native-execution{EXE}"
    command(atom, "build", src, "-o", native, env=env)
    output = command(native, "aot", env=env)[0]
    instruction_counts.append(int(output.split()[1]))
    assert len(set(instruction_counts)) == 1, instruction_counts
    print(output, flush=True)
    objdump = shutil.which("objdump")
    if LINUX and objdump:
        listing = command(objdump, "-d", "--disassemble=function_1_1", native, env=env)[0]
        assert re.search(r"\b(v?addsd|fadd)\b", listing), listing
        assert "atom_native_tick" in listing
        (work / "aot-machine-code.txt").write_text(listing + "\n")


def native_bindings(atom, work, env, jit):
    conformance(atom, work, env, "native-bindings", jit)
    source = TESTS / "native-bindings.atom"
    native = work / f"native-bindings-native{EXE}"
    cases = (
        (("uncaught",), "40:16", "binding has no value yet", ("read_value", "uncaught_binding")),
        (("budget", "1"), "50:14", "instruction limit exceeded", ("budget_binding",)),
        (("budget", "3"), "50:5", "instruction limit exceeded", ("budget_binding",)),
        (("depth",), "90:26", "call depth limit exceeded", ("heap_recursive",)),
        (("guarded-depth",), "120:21", "call depth limit exceeded", ("guarded_self",)),
    )
    for args, position, message, frames in cases:
        for runtime in ((atom, "run", source, "--vm", "--"), (native,)):
            _, error = command(*runtime, *args, env=env, expected=1)
            assert f"native-bindings.atom:{position}: error: {message}" in error, error
            assert all(f"at {frame} (" in error for frame in frames), error


def finally_diagnostics(atom, work, env, jit):
    source = TESTS / "finally-diagnostics.atom"
    imported = TESTS / "fixtures" / "finally-module.atom"
    standalone = TESTS / "finally-origin.atom"
    cases = (
        (standalone, (), "cleanup", "assertion failed", (("<module>", standalone, "2:11"),)),
        (source, ("nested",), "handled during cleanup\nouter cleanup", "division by zero",
         (("fail", source, "4:7"), ("nested", source, "9:17"), ("<module>", source, "20:11"))),
        (source, ("import",), "import cleanup", "thrown: throw site",
         (("fail", imported, "3:5"), ("<module>", imported, "5:5"), ("<module>", source, "23:9"))),
        (source, ("rethrow",), "rethrow cleanup", "thrown: first", (("<module>", source, "31:13"),)),
        (source, ("replacement",), "replacement cleanup", "thrown: cleanup failed",
         (("<module>", source, "39:13"),)),
        (source, ("normal",), "normal body\nnormal cleanup\nvalue cleanup\nerror cleanup\nrecovered", "", ()),
        (source, ("coroutine",), "paused", "thrown: before suspension",
         (("suspend_cleanup", source, "80:13"),)),
        (source, ("coroutine-caught",), "paused\ncaught outside", "", ()),
        (source, ("pending",), "inner cleanup", "thrown: original", (("<module>", source, "95:9"),)),
        (source, ("cleanup-runtime",), "", "assertion failed", (("<module>", source, "108:15"),)),
    )
    for program in (standalone, source):
        native = work / f"{program.stem}-native{EXE}"
        bytecode = work / f"{program.stem}.atomb"
        command(atom, "build", program, "-o", native, env=env)
        command(atom, "compile", program, "-o", bytecode, env=env)
        runtimes = [(atom, "run", program, "--vm", "--"), (atom, "run", bytecode, "--vm", "--"), (native,)]
        if jit:
            runtimes.append((atom, "run", program, "--jit", "--"))
        for case_program, args, output, message, frames in cases:
            if case_program != program:
                continue
            for runtime in runtimes:
                actual, error = command(*runtime, *args, env=env, expected=bool(message))
                assert actual == output, (runtime, args, actual, error)
                if frames:
                    _, path, position = frames[0]
                    lines = error.replace("\\", "/").splitlines()
                    assert lines[0] == f"{path.as_posix()}:{position}: error: {message}", (runtime, args, error)
                    trace = [line.strip() for line in lines[1:] if line.startswith("  at ")]
                    assert trace == [f"at {name} ({path.as_posix()}:{pos})" for name, path, pos in frames], error
                else:
                    assert not error, (runtime, args, error)
    print("Finally exception diagnostics, cleanup, and recovery passed.", flush=True)


def build_control(atom, work, env, package, resource):
    driver = work / f"build-control{EXE}"
    command(env["ATOM_CC"], "-std=c17", str(TESTS / "build-control.c"), "-o", driver, env=env)
    serial = work / "serial.atom"
    serial.write_text("print('serial')\n", encoding="ascii")

    def running(pid):
        if WINDOWS:
            import ctypes
            kernel = ctypes.WinDLL("kernel32", use_last_error=True)
            kernel.OpenProcess.restype = ctypes.c_void_p
            handle = kernel.OpenProcess(0x00100000, False, pid)
            if not handle:
                return ctypes.get_last_error() != 87
            handle = ctypes.c_void_p(handle)
            try:
                return kernel.WaitForSingleObject(handle, 0) != 0
            finally:
                kernel.CloseHandle(handle)
        result = subprocess.run(("ps", "-o", "stat=", "-p", str(pid)), capture_output=True, text=True)
        status = result.stdout.strip()
        return status and not status.startswith("Z")

    for stage in ("compiler-error", "link-error", "serial", "compile", "linger", "link"):
        directory = work / f"build-{stage}"
        directory.mkdir()
        output = directory / f"output{EXE}"
        output.write_bytes(b"previous executable")
        unrelated = directory / "unrelated"
        unrelated.write_bytes(b"keep")
        options = dict(env, ATOM_CC=str(driver), ATOM_BUILD_TEST=stage)
        source, resources = (serial, ()) if stage == "serial" else (package, ("--resource", f"title={resource}"))
        args = (atom, "build", source, "-o", output, *resources)
        if stage.endswith("-error"):
            command(*args, cwd=directory, env=options, expected=1)
        else:
            launch = ({"creationflags": subprocess.CREATE_NEW_CONSOLE} if WINDOWS else
                      {"start_new_session": True})
            affinity = os.sched_getaffinity(0) if LINUX else None
            if affinity:
                os.sched_setaffinity(0, sorted(affinity)[:2])
            try:
                process = subprocess.Popen(args, cwd=directory, env=options, text=True,
                                           stdout=subprocess.PIPE, stderr=subprocess.PIPE, **launch)
            finally:
                if affinity:
                    os.sched_setaffinity(0, affinity)
            markers = (("link.pid", "child-link.pid") if stage in ("serial", "link") else
                       ("child-0.pid", "1.pid", "child-1.pid") if stage == "linger" else
                       ("0.pid", "child-0.pid"))
            if stage == "compile" and affinity and len(affinity) > 1:
                markers += ("1.pid", "child-1.pid")
            deadline = time.monotonic() + 10
            while process.poll() is None and time.monotonic() < deadline:
                if all((directory / name).is_file() and (directory / name).stat().st_size for name in markers):
                    break
                time.sleep(0.01)
            else:
                process.kill()
                _, errors = process.communicate(timeout=35)
                raise AssertionError(f"{stage} did not reach the compiler checkpoint\n{errors}")
            if WINDOWS:
                sender = subprocess.run((driver, "--interrupt", str(process.pid)), timeout=10,
                                        creationflags=subprocess.DETACHED_PROCESS)
                assert sender.returncode == 0, stage
            else:
                for _ in range(2):
                    os.killpg(process.pid, signal.SIGINT)
            _, errors = process.communicate(timeout=10)
            assert process.returncode == 130 and "native build interrupted" in errors, (stage, errors)
            pids = [int(marker.read_text()) for marker in directory.glob("*.pid")]
            deadline = time.monotonic() + 3
            while any(running(pid) for pid in pids) and time.monotonic() < deadline:
                time.sleep(0.01)
            assert not any(running(pid) for pid in pids), (stage, pids)
            if stage == "compile" and affinity:
                assert not (directory / "2.pid").exists()
        assert output.read_bytes() == b"previous executable"
        assert unrelated.read_bytes() == b"keep"
        assert not list(directory.glob(output.name + ".tmp.*"))
    print("native build failures and interruption cleanup passed", flush=True)


def packaging(atom, work, env):
    project = work / "project source"
    project.mkdir()
    (project / "app.atom").write_text(
        "use './middle.atom' as module\nuse binary\nuse resource\n"
        "assert(binary.text(resource.read('title')) == module.answer())\nprint(module.answer())\n"
    )
    # Give both imported modules enough code to exercise partitioned native builds.
    increment = "    value += 1\n" * 610
    (project / "middle.atom").write_text(
        "use './leaf.atom' as leaf\nexport func answer():\n"
        "    assert(leaf.steps(steps(0)) == 1220)\n    return leaf.name\n"
        f"func steps(value):\n{increment}    return value\n"
    )
    (project / "leaf.atom").write_text(
        "use math\nassert(math.floor(1.5) == 1)\nexport const name = 'relocatable'\n"
        f"export func steps(value):\n{increment}    return value\n"
    )
    asset = project / "title.txt"
    asset.write_text("relocatable")
    modes = ("build", "publish") if LINUX or WINDOWS else ("build",)
    for mode in modes:
        launch = (atom,)
        if mode == "build" and not WINDOWS:
            # A POSIX parent can pass an ignored SIGCHLD disposition through exec.
            launch = (sys.executable, "-c",
                      "import os, signal, sys\n"
                      "signal.signal(signal.SIGCHLD, signal.SIG_IGN)\n"
                      "os.execv(sys.argv[1], sys.argv[1:])", atom)
        command(*launch, mode, project / "app.atom", "-o", work / f"{mode}{EXE}",
                "--resource", f"title={asset}", env=env)
    build_control(atom, work, env, project / "app.atom", asset)
    project.rename(work / "moved-project")
    standalone = dict(env, PATH="", ATOM_CC=str(work / "unavailable-compiler"))
    for mode in modes:
        assert command(work / f"{mode}{EXE}", env=standalone, cwd=work)[0] == "relocatable"
    nm = shutil.which("nm")
    if LINUX and nm:
        symbols = command(nm, "--defined-only", work / "build", env=env)[0]
        assert re.search(r"\bmath_module$", symbols, re.MULTILINE)
        assert not re.search(r"\b(MIR_gen|SSL_new|sqlite3_open|curl_easy_init|pcre2_compile_8)$", symbols, re.MULTILINE)
    print(f"packaging and relocation passed ({', '.join(modes)})", flush=True)


def cli(atom, work, env):
    formatted = work / "formatted.atom"
    source, _ = command(atom, "fmt", TESTS / "language.atom", env=env)
    formatted.write_bytes((source + "\n").encode("utf-8"))
    assert command(atom, "fmt", formatted, env=env)[0] == source
    assert command(atom, "check", formatted, env=env)[0] == ""
    crlf = work / "crlf.atom"
    crlf.write_bytes(b"assert('''a\r\nb''' == 'a\\r\\nb')\r\n")
    command(atom, "run", crlf, "--vm", env=env)
    bytecode = work / "formatted.atomb"
    command(atom.with_name(f"atomc{EXE}"), formatted, "-o", bytecode, env=env)
    assert "RETURN" in command(atom, "disassemble", bytecode, env=env)[0]
    invalid = work / "invalid.atom"
    for text in ("x =\n", "x = 9223372036854775808\n", "func f():\n pass\n  pass\n"):
        invalid.write_text(text)
        assert "error:" in command(atom, "check", invalid, env=env, expected=1)[1]
    result = subprocess.run([atom, "repl"], input="n=21\nn*2\n", text=True, capture_output=True,
                            env=env, timeout=15, check=True)
    assert result.stdout.strip() == "42"
    print("CLI, formatter, and diagnostics passed", flush=True)


def installed_sdk(build, work, env, compiler, cache, sanitizers):
    sdk = work / "sdk"
    config = cache.get("CMAKE_BUILD_TYPE") or "Release"
    command("cmake", "--install", build, "--config", config, "--prefix", sdk, env=env)
    atom = sdk / "bin" / f"atom{EXE}"
    env["PATH"] = str(atom.parent) + os.pathsep + env["PATH"]
    atomls = atom.with_name(f"atomls{EXE}")
    if cache.get("ATOM_BUILD_LSP") != "OFF":
        print(command(sys.executable, TESTS / "lsp" / "run.py", atomls, env=env)[0], flush=True)
        print(command(sys.executable, TESTS / "lsp" / "metadata.py", env=env)[0], flush=True)
    generated = work / "config.c"
    command(atom, "emit-c", ROOT / "examples" / "config.atom", "-o", generated, env=env)
    dispatch = work / "dispatch-fixture.c"
    command(atom, "emit-c", TESTS / "dispatch-guarantees.atom", "-o", dispatch, env=env)
    wide_source = work / "dispatch-guarantees-wide.atom"
    extra_parameters = ", ".join(f"wide{i} = 0" for i in range(255))
    wide_source.write_text((TESTS / "dispatch-guarantees.atom").read_text().replace(
        "func calculate(stop):", f"func calculate(stop, {extra_parameters}):", 1), encoding="ascii")
    wide_dispatch = work / "dispatch-fixture-wide.c"
    command(atom, "emit-c", wide_source, "-o", wide_dispatch, env=env)
    stack = work / "stack-fixture.c"
    command(atom, "emit-c", TESTS / "stack-limit.atom", "-o", stack, env=env)
    consumer = work / "consumer"
    flags = [f"-DCMAKE_C_FLAGS={SANITIZER_FLAGS}"] if sanitizers else []
    command("cmake", "-S", TESTS / "consumer", "-B", consumer, "-G", cache["CMAKE_GENERATOR"],
            f"-DCMAKE_BUILD_TYPE={config}", f"-DCMAKE_C_COMPILER={compiler}",
            f"-DCMAKE_PREFIX_PATH={sdk}", f"-DATOM_TEST_PACKAGE_VERSION={cache['CMAKE_PROJECT_VERSION']}",
            f"-DATOM_GENERATED_APP={generated}", f"-DATOM_GENERATED_DISPATCH={dispatch}",
            f"-DATOM_GENERATED_STACK={stack}",
            f"-DATOM_TEST_THREADED={cache.get('ATOM_COMPUTED_GOTO', 'OFF')}", *flags, env=env)
    command("cmake", "--build", consumer, "--config", config, "--parallel", "2", env=env)
    products = consumer / "bin" / config
    print(command(products / f"embed-static{EXE}", env=env)[0], flush=True)
    for mode in ("host-first", "persistent-worker-first", "short-worker-first"):
        print(command(products / f"embed-static{EXE}", mode, env=env)[0], flush=True)
    assert command(products / f"embed-shared{EXE}", env=env)[0] == "12 squared is 144"
    assert command(products / f"generated-app{EXE}", env=env)[0] == command(
        atom, "run", ROOT / "examples" / "config.atom", "--vm", env=env)[0]
    assert (sdk / "share/atom/LICENSE").read_bytes() == (ROOT / "LICENSE").read_bytes()
    for notice in (ROOT / "licenses").iterdir():
        assert (sdk / "share/atom/licenses" / notice.name).read_bytes() == notice.read_bytes()
    print("installed SDK, generated C consumer, and license installation passed", flush=True)
    return atom, products


def tls_fixture(work, env):
    cert, private = work / "test-ca.pem", work / "test-key.pem"
    config = work / "test-ca.cnf"
    config.write_text("[req]\nprompt = no\ndistinguished_name = subject\nx509_extensions = extensions\n"
                      "[subject]\nCN = localhost\n[extensions]\nsubjectAltName = DNS:localhost\n",
                      encoding="ascii")
    command("openssl", "req", "-x509", "-newkey", "rsa:2048", "-sha256", "-nodes", "-days", "2",
            "-keyout", private, "-out", cert, "-config", config, env=env)
    return cert, private


def main():
    args = argparse.ArgumentParser(description=__doc__)
    args.add_argument("build", type=Path, help="CMake build directory with all modules supported on this host")
    args.add_argument("--work", type=Path, help="fresh directory for logs and test products")
    args.add_argument("--cc", help="override the compiler executable recorded by CMake")
    args.add_argument("--arch", choices=("x86_64", "arm64"), help="require the installed binary's target architecture")
    args.add_argument("--no-jit", action="store_true", help="allow a Linux build configured without MIR")
    args.add_argument("--sanitizers", action="store_true", help="instrument the SDK consumers and AOT code")
    options = args.parse_args()
    build = options.build.resolve()
    work = options.work.resolve() if options.work else Path(tempfile.mkdtemp(prefix="atom-tests-", dir=build))
    if options.work:
        work.mkdir()
    env = dict(os.environ, NO_PROXY="localhost,127.0.0.1,::1", no_proxy="localhost,127.0.0.1,::1")
    cache_text = (build / "CMakeCache.txt").read_text(encoding="utf-8")
    cache = dict(re.findall(r"^(CMAKE_[A-Z_]+|ATOM_BUILD_LSP|ATOM_COMPUTED_GOTO):[^=]+=(.*)$", cache_text, re.MULTILINE))
    cc = options.cc or cache["CMAKE_C_COMPILER"]
    compiler = shutil.which(cc)
    if compiler is None:
        args.error(f"C compiler executable not found: {cc}")
    env["ATOM_CC"] = compiler
    if options.sanitizers:
        if not LINUX:
            args.error("this sanitizer configuration requires Linux")
        env.setdefault("ASAN_OPTIONS", "detect_stack_use_after_return=0:detect_leaks=1")
        env.setdefault("UBSAN_OPTIONS", "print_stacktrace=1")
        wrapper = work / "aot-cc"
        wrapper.write_text(f"#!/bin/sh\nexec {shlex.quote(compiler)} {SANITIZER_FLAGS} \"$@\"\n", encoding="ascii")
        wrapper.chmod(0o755)
        env["ATOM_CC"] = str(wrapper)

    atom, products = installed_sdk(build, work, env, compiler, cache, options.sanitizers)
    print(command(sys.executable, TESTS / "scalability.py", atom, env=env)[0], flush=True)
    if "atom debug --stdio" in command(atom, "--help", env=env)[0]:
        print(command(sys.executable, TESTS / "lsp/debug.py", atom, products / f"ffi-fixture{LIBRARY}",
                      env=env)[0], flush=True)
    if options.arch:
        target = work / "target.atom"
        target.write_text("use runtime\n"
                          f"assert(runtime.platform == '{PLATFORM}' and runtime.architecture == '{options.arch}')\n",
                          encoding="ascii")
        command(atom, "run", target, "--vm", env=env)
    jit = LINUX and not options.no_jit
    finally_diagnostics(atom, work, env, jit)
    dispatch_source = TESTS / "dispatch-guarantees.atom"
    wide_instruction_counts = set()
    for mode in (("vm", "jit", "aot") if jit else ("vm", "aot")):
        runner = "dispatch-aot" if mode == "aot" else "dispatch-vm"
        print(command(products / f"{runner}{EXE}", dispatch_source, mode, env=env)[0], flush=True)
        runner = "dispatch-wide-aot" if mode == "aot" else "dispatch-vm"
        wide_result = command(products / f"{runner}{EXE}", work / "dispatch-guarantees-wide.atom",
                              mode, "wide", env=env)[0]
        wide_instruction_counts.add(re.search(r"instructions=(\d+)", wide_result)[1])
        print(wide_result, flush=True)
    assert len(wide_instruction_counts) == 1, wide_instruction_counts
    for mode in (("vm", "jit", "aot") if jit else ("vm", "aot")):
        runner = "stack-aot" if mode == "aot" else "stack-vm"
        print(command(products / f"{runner}{EXE}", TESTS / "stack-limit.atom",
                      products / f"ffi-fixture{LIBRARY}", mode, env=env)[0], flush=True)
    print(command(products / f"fusion-vm{EXE}", TESTS / "packed-cursors.atom", TESTS / "native-bindings.atom",
                  env=env)[0], flush=True)
    for name in ("language", "storage", "stdlib", "library-extra", "services", "stress", "packed-optimization",
                 "packed-cursors", "native-range"):
        conformance(atom, work, env, name, jit)
    conformance(atom, work, env, "tls", jit, tls_fixture(work, env))
    conformance(atom, work, env, "interop", jit,
                (products / f"ffi-fixture{LIBRARY}", products / f"native-extension{LIBRARY}"))
    native_bindings(atom, work, env, jit)
    native_execution(atom, work, env, jit)
    packaging(atom, work, env)
    cli(atom, work, env)


if __name__ == "__main__":
    main()
