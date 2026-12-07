"""Exercise compiler, bytecode, and execution boundaries with generated source."""

from os import environ
from pathlib import Path
from struct import pack_into, unpack_from
from subprocess import run
import sys
from sys import argv
from tempfile import TemporaryDirectory


def verify(executable: Path, directory: Path) -> None:
    def command(*args: str | Path, error: str | None = None) -> str:
        result = run(list(map(str, args)), cwd=directory, text=True, capture_output=True, timeout=150)
        if error:
            assert result.returncode != 0 and error in result.stderr, (args, result.stderr)
        else:
            assert result.returncode == 0, (args, result.stderr)
        return result.stdout

    def atom(*args: str | Path, error: str | None = None) -> str:
        return command(executable, *args, error=error)

    help_text = atom("--help")
    modes = ["--vm"]
    if "--jit" in help_text:
        modes.append("--jit")

    for count in (254, 255, 5000, 10000):
        module = directory / "module.atom"
        module.write_text("".join(f"export const v{i} = {i}\n" for i in range(count)))
        entry = directory / "entry.atom"
        entry.write_text(f"use './module.atom' as m\nassert(m.v{count - 1} == {count - 1})\n"
                         f"assert(count(m) == {count})\n")
        compiled = directory / "module.atomb"
        atom("compile", module, "-o", compiled)
        assert compiled.read_bytes()[:8] == b"ATOMB" + bytes([4 if count == 254 else 5, 0, 0])
        atom("run", compiled, "--vm")
        for mode in modes:
            atom("run", entry, mode)

    locals_file = directory / "locals.atom"
    locals_file.write_text(
        "func outer(p = 10):\n"
        + "".join(f"    v{i} = p + {i}\n" for i in range(5000))
        + "    func inner():\n"
          "        v4999 += 1\n"
          "        return v4999\n"
          "    assert(v4998 == 5008)\n"
          "    return inner\n"
          "f = outer()\n"
          "assert(f() == 5010)\n"
          "assert(f() == 5011)\n"
          "g = outer()\n"
          "assert(g() == 5010)\n"
    )
    compiled = directory / "locals.atomb"
    atom("compile", locals_file, "-o", compiled)
    for mode in modes:
        atom("run", locals_file, mode)
        atom("run", compiled, mode)

    spread_file = directory / "spread.atom"
    arguments = ", ".join(map(str, range(1000)))
    spread_file.write_text("func f(...v):\n    return count(v)\n"
                           f"assert(f(...[], {arguments}) == 1000)\n"
                           f"assert(f({arguments}) == 1000)\n"
                           "func last(self, ...v):\n    return self.offset + v[999]\n"
                           "receiver = { offset = 9, call = last }\n"
                           f"assert(receiver.call({arguments}) == 1008)\n")
    atom("run", spread_file, "--vm")

    unpack_file = directory / "unpack.atom"
    unpack_file.write_text(", ".join(f"v{i}" for i in range(1000)) + f" = [{arguments}]\n"
                           "assert(v0 == 0 and v999 == 999)\n")
    atom("run", unpack_file, "--vm")

    imports = directory / "imports.atom"
    for i in range(1000):
        (directory / f"dep{i}.atom").write_text(f"export const value = {i}\n")
    imports.write_text("".join(f"use './dep{i}.atom' as dep{i}\n" for i in range(1000))
                       + "assert(dep999.value == 999)\n")
    atom("run", imports, "--vm")
    suffix = ".exe" if executable.suffix == ".exe" else ""
    if "atom publish" in help_text:
        graph = directory / f"graph{suffix}"
        atom("publish", imports, "-o", graph)
        command(graph)

    chain = directory / "chain.atom"
    terms = " + ".join(["1"] * 65_537)
    coalesce = " ?? ".join(["null"] * 1024 + ["10", "fail()"])
    powers = " ** ".join(["1"] * 300 + ["2", "3", "2"])
    chain.write_text(f"func fail():\n    throw 'evaluated unnecessarily'\n"
                     f"assert({terms} == 65537)\n"
                     f"assert(({coalesce}) == 10)\n"
                     f"assert(({powers}) == 1.0)\n"
                     "assert(2 ** 3 ** 2 == 512 and 3 - 2 - 1 == 0)\n"
                     "assert(2 * 3 + 4 * 5 - 1 == 25)\n")
    atom("run", chain, "--vm")

    prototypes = directory / "prototypes.atom"
    prototypes.write_text("".join(f"func f{i}():\n    return {i}\n" for i in range(65_536))
                          + "assert(f0() == 0 and f65535() == 65535)\n")
    compiled = directory / "prototypes.atomb"
    atom("compile", prototypes, "-o", compiled)
    assert compiled.read_bytes()[:8] == b"ATOMB\x06\0\0"
    atom("run", compiled, "--vm")

    wide = directory / "wide.atom"
    # The conditional and loop cross a wide instruction target. Catch/finally
    # are also beyond the compact range, including after a coroutine suspends.
    padding = "".join(f"                value = {i}\n" for i in range(65_537))
    wide.write_text("use task\n"
                    "export func generate(log, fail):\n"
                    "    value = 0\n"
                    "    try:\n"
                    "        while value < 2:\n"
                    "            if fail:\n"
                    + padding +
                    "            value += 1\n"
                    "            yield value\n"
                    "        if fail:\n"
                    "            throw 'wide'\n"
                    "    catch error:\n"
                    "        assert(error == 'wide')\n"
                    "        return 9\n"
                    "    finally:\n"
                    "        add(log, value)\n"
                    "    return value\n")
    captures = directory / "captures.atom"
    names = ", ".join(f"v{i}" for i in range(300))
    values = ", ".join(str(i) for i in range(300))
    captures.write_text(f"export func create_reader({names}, default = 42):\n"
                        "    func middle():\n"
                        "        func inner():\n"
                        "            v299 += 1\n"
                        f"            return [{names}, default]\n"
                        "        return inner\n"
                        "    return middle()\n")
    entry.write_text("use './wide.atom' as wide\n"
                     "use './captures.atom' as captures\n"
                     "use task\n"
                     "func compact(callable):\n"
                     "    return callable()\n"
                     f"reader = captures.create_reader({values})\n"
                     "values = compact(reader)\n"
                     "assert(count(values) == 301 and values[299] == 300 and values[300] == 42)\n"
                     "assert(compact(reader)[299] == 301)\n"
                     f"{names}, ...rest = [{values}, 42]\n"
                     "assert(count(rest) == 1 and rest[0] == 42)\n"
                     "log = []\n"
                     "c = create(coroutine, wide.generate, log, false)\n"
                     "assert(task.resume(c) == 1 and task.resume(c) == 2)\n"
                     "assert(task.cancel(c) and log[0] == 2)\n"
                     "c = create(coroutine, wide.generate, log, true)\n"
                     "assert(task.resume(c) == 65537 and task.resume(c) == 9 and log[1] == 65537)\n"
                     "print('wide execution passed')\n")
    compiled = directory / "wide.atomb"
    atom("compile", wide, "-o", compiled)
    artifact = compiled.read_bytes()
    assert artifact[:8] == b"ATOMB\x06\0\0"
    listing = atom("disassemble", compiled)
    assert "wide bytecode" in listing and "65536" in listing
    for mode in modes:
        assert atom("run", entry, mode).strip() == "wide execution passed"
    if "atom publish" in help_text:
        published = directory / f"published{suffix}"
        atom("publish", entry, "-o", published)
        assert command(published).strip() == "wide execution passed"
    if environ.get("ATOM_CC"):
        # Keep the module prototypes mixed; this exercises native to wide
        # calls, wide to native calls, and wide packaged imports.
        native = directory / f"native{suffix}"
        atom("build", entry, "-o", native)
        assert command(native).strip() == "wide execution passed"

    invalid = directory / "invalid.atomb"
    invalid.write_bytes(artifact[:-1])
    atom("run", invalid, "--vm", error="invalid or incomplete bytecode")
    oversized = bytearray(artifact)
    file_length = unpack_from("<I", oversized, 8)[0]
    count = 12 + file_length
    pack_into("<I", oversized, count, 0xffffffff)
    invalid.write_bytes(oversized)
    atom("run", invalid, "--vm", error="invalid or incomplete bytecode")
    print("Compiler scalability and wide execution passed.", flush=True)


def verify_ffi(executable: Path, directory: Path, compiler: str) -> None:
    args = [f"v{i}" for i in range(300)]
    c_args = ", ".join(f"int64_t {name}" for name in args)
    values = ", ".join(map(str, range(300)))
    source = directory / "arity.c"
    source.write_text(
        "#include <stdarg.h>\n#include <stdint.h>\n"
        "#ifdef _WIN32\n#define API __declspec(dllexport)\n#else\n#define API\n#endif\n"
        f"typedef int64_t (*Callback)({c_args});\n"
        f"API int64_t fixed({c_args}) {{ return v0 + v299; }}\n"
        f"API int64_t callback(Callback target) {{ return target({values}); }}\n"
        "API int64_t variable(int count, ...) {\n"
        "    va_list args; va_start(args, count);\n"
        "    int64_t sum = 0;\n"
        "    for (int i = 0; i < count; ++i) sum += va_arg(args, int);\n"
        "    va_end(args); return sum;\n"
        "}\n")
    library = directory / "arity-library"
    if executable.suffix == ".exe":
        library = library.with_suffix(".dll")
    elif sys.platform == "darwin":
        library = library.with_suffix(".dylib")
    else:
        library = library.with_suffix(".so")
    run([compiler, "-std=c17", "-shared", "-fPIC", str(source), "-o", str(library)],
        check=True, capture_output=True, timeout=45)
    script = directory / "ffi-arity.atom"
    script.write_text(
        "use ffi\nuse os\nlibrary = ffi.load(os.args[0])\n"
        "wide_i64 = [" + ", ".join(["i64"] * 300) + "]\n"
        "wide_i32 = [" + ", ".join(["i32"] * 301) + "]\n"
        "ffi.bind(library, 'fixed', wide_i64, i64)\n"
        "ffi.bind(library, 'callback', [ptr], i64)\n"
        "ffi.bind(library, 'variable', wide_i32, i64, 1)\n"
        f"func receive({', '.join(args)}):\n    return v0 + v299\n"
        "pointer = ffi.callback(receive, wide_i64, i64)\n"
        f"assert(library.fixed({values}) == 299)\n"
        "assert(library.callback(pointer) == 299)\n"
        f"assert(library.variable(300, {values}) == 44850)\n")
    result = run([executable, "run", script, "--vm", "--", library], capture_output=True, text=True, timeout=45)
    assert result.returncode == 0, result.stderr
    print("300-argument fixed and variadic native calls and callback passed.", flush=True)


if __name__ == "__main__":
    if len(argv) != 2:
        raise SystemExit("Usage: python3 tests/scalability.py /path/to/atom")
    with TemporaryDirectory(prefix="atom-scalability-") as scratch:
        executable = Path(argv[1]).resolve()
        directory = Path(scratch)
        verify(executable, directory)
        if compiler := environ.get("ATOM_CC"):
            verify_ffi(executable, directory, compiler)
