# Build and validation

## Platform builds

The bundled configurations can be cross-compiled with a CMake toolchain file. Enable `ATOM_WITH_FFI`, `ATOM_WITH_TLS`, and `ATOM_WITH_HTTP` explicitly when cross-compiling. The bundled transport build uses GNU Make, a POSIX shell, and Perl. Enable `ATOM_WITH_JIT` for Linux x86-64 or ARM64.

On Windows, use the MSYS2 `CLANG64` shell for x86-64 or `CLANGARM64` for ARM64. Install `make` and `perl` from the MSYS repository and `clang`, `cmake`, `ninja`, `python`, and `openssl` for the selected target. Build with `-G Ninja -DCMAKE_C_COMPILER=clang`. For applications built outside the MSYS2 shell, use the installed SDK and set `ATOM_CC` to the full path of the MinGW compiler.

`build` invokes the host C compiler on Linux, macOS, and Windows with MinGW. `publish` is available on Linux and Windows. The portable `emit-c` command generates native C for a separate toolchain. Install the Atom libraries built for the target, then use the generated file in a CMake project.

~~~cmake
cmake_minimum_required(VERSION 3.25)
project(AtomApplication LANGUAGES C)
find_package(Atom CONFIG REQUIRED)
add_executable(app app.c)
set_target_properties(app PROPERTIES C_STANDARD 17 C_STANDARD_REQUIRED ON)
target_link_libraries(app PRIVATE Atom::Static)
~~~

Set `CMAKE_PREFIX_PATH` to the target installation when configuring the application. Use matching Atom releases to emit and link the C source. If the selected MinGW runtime uses shared compiler support DLLs, place those DLLs next to the executable or make them available through the application search path.

## Hosted matrix

| Platform | Release | Debug | Execution | Packaging |
| --- | --- | --- | --- | --- |
| Linux | x86-64, ARM64 | x86-64 with ASan, UBSan and leak detection | VM, JIT, AOT | `build`, `publish` |
| Windows | x86-64, ARM64 | | VM, AOT | `build`, `publish` |
| macOS | x86-64, ARM64 | | VM, AOT | `build` |

The [workflow](../.github/workflows/ci.yml) requests native GitHub-hosted runners and checks the target architecture from the installed CLI. Each job builds Atom once, installs it into a scratch prefix, and uses the installed binaries and CMake package for the conformance suite. The installed AtomLS protocol and standard library metadata checks run in each job. The Linux x86-64 release job also compiles and packages the VSIX.

Local release and sanitizer validation covers Linux x86-64. Linux ARM64 VM, JIT, and AOT checks have run under QEMU user-mode emulation. Windows x86-64 checks have run in a Windows 10 VirtualBox guest and cover TLS, HTTPS, FFI, packaging, and native executables built using the guest compiler. Windows ARM64 executables and SDK have been cross-built. Hosted results are required to confirm Windows ARM64 and both macOS targets.

## Run the conformance suite

Use Python 3 and the `openssl` command to run the suite. It exercises source and bytecode execution, compiled execution, native record calls and callbacks, static and shared embedding, garbage collection, packed storage, Unicode, filesystem and process operations, TLS and loopback networking, archives, and SQLite. It verifies that emitted C builds with the installed SDK and that packaged modules and resources still work after the source directory is moved.

~~~sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DATOM_WITH_SQLITE=ON -DATOM_WITH_JIT=ON
cmake --build build --parallel
python3 tests/run.py build
~~~

On Windows and macOS, leave `ATOM_WITH_JIT` off. The Linux JIT test requires nonzero JIT compilation and native instruction counters. The AOT test checks native entry through a packaged import and a resumed coroutine. On Linux with `objdump` available, it also checks an AOT function for compiled floating-point arithmetic.

For an address and undefined behavior sanitizer build, use a GCC toolchain
with its sanitizer runtimes installed.

~~~sh
cmake -S . -B build-sanitize -DCMAKE_C_COMPILER=gcc -DCMAKE_BUILD_TYPE=Debug \
  -DATOM_WITH_JIT=ON -DATOM_WITH_SQLITE=ON \
  -DCMAKE_C_FLAGS="-fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all"
cmake --build build-sanitize --parallel
ASAN_OPTIONS=detect_stack_use_after_return=0:detect_leaks=1 \
  UBSAN_OPTIONS=print_stacktrace=1 python3 tests/run.py build-sanitize --cc gcc --sanitizers
~~~

BDWGC 8.2.12 uses the real native stack for conservative roots. Keep
AddressSanitizer's optional fake stack disabled for this build.

## C source formatting

Use the repository's `.clang-format` for maintained C source and headers. Keep braces on control bodies, put distinct operations on separate lines, and split functions by responsibility. CI verifies the same formatter version as the local check.

~~~sh
python3 -m venv build/format-tools
build/format-tools/bin/pip install clang-format==22.1.8
python3 .github/scripts/check-c-format.py --clang-format build/format-tools/bin/clang-format
~~~

The check covers Atom's maintained C sources and headers in `benchmarks`, `cli`, `examples`, `include`, `src`, and `tests`. It leaves generated native C and dependency sources out of the formatting pass.

## Benchmarks

For published SDK baselines, use the pinned build environment and provenance checks in the [release toolchain guide](release-toolchain.md#benchmark-a-release-sdk).
See the [expanded performance investigation](performance-investigation.md) for
measured results.

The Linux driver compares Atom VM, JIT, and AOT from one or more SDKs. Pass Lua
5.3 or later, LuaJIT 2.1, and Go 1.25 or later to add the available peer
workloads. Use matching C headers for the Lua clock modules. A Lua source tree
already has the headers next to its executable.

~~~sh
cmake --install build --prefix "$PWD/build/sdk"
python3 benchmarks/run.py \
  --atom build/sdk/bin/atom \
  --baseline Published=/path/to/published/bin/atom \
  --lua /path/to/lua --lua-include /path/to/lua/headers \
  --luajit /path/to/luajit --luajit-include /path/to/luajit/headers \
  --go /path/to/go --aot-cc gcc --output build/measurements
~~~

Use a release Atom SDK with MIR enabled. Run `python3 benchmarks/run.py --list`
to see case names and groups. The default sizes are 64, 512, and 4096.
Supply repeatable `--workload` and `--size` arguments for focused measurements.
Fresh-process samples report wall time and peak RSS. Warm samples execute
untimed calls before a directly timed batch in the same process. Every
timed result must match the workload checksum multiplied by its repetition
count. Raw samples go to `results.json` and medians go to `results.md`.

The driver uses one logical CPU. Pass `--cpu` to select it, `--build-cpus` to
measure compilation on multiple cores, and `--parallel-cpus` with distinct
cores for the parallel case. Compilation measurements use primed caches.
Large AOT packages distribute generated code across up to four compiler
processes. Compilation RSS is the peak for a single process.
Atom's bytecode artifact contains the entry
program. The VM and JIT compile imported source modules during cold startup.
The AOT build emits and links all imported modules. Lua bytecode compilation
uses the `luac` executable alongside the selected interpreter. LuaJIT's
bytecode compiler needs its `jit` modules available on the Lua module path.

Atom and Go report cumulative managed allocations during the timed batch.
Lua and LuaJIT report net live heap change, which can be negative after
collection. Pass `--library-headers` with the matching yyjson and OpenSSL
header directories to add controls that call the final SDK's bundled
libraries directly.

Build the collector probe against an SDK produced from the same Atom source
revision. It uses the runtime's internal dictionary layout and the matching
BDWGC headers.

~~~sh
cmake -S benchmarks/collector -B build/collector-probe \
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="$PWD/build/sdk" \
  -DBDWGC_HEADERS="$PWD/build/_deps/atom_bdwgc-src/include"
cmake --build build/collector-probe
GC_MARKERS=1 build/collector-probe/atom-collector raw off 75000
GC_MARKERS=1 build/collector-probe/atom-collector nodes on 75000
~~~

The probe prints the checksum, timed allocation milliseconds, bytes
allocated, mark milliseconds, reclaim milliseconds, stop-the-world
milliseconds and event count, and the latency of a forced collection after
the batch. Compare `raw` and `nodes` with automatic collection off to
estimate dictionary initialization and access costs.

## Diagnose host finalizer resurrection

The collector project above also builds an opt-in diagnostic for the
[embedding reference's finalizer limitation](ATOM.md#managed-allocation-limits).

~~~sh
GC_MARKERS=1 build/collector-probe/atom-collector-resurrection
~~~

The diagnostic deliberately registers an external BDWGC finalizer that restores
an Atom-managed payload. It reports the disappearing and long link states and
the managed charge before collection and after restoration. The current
allocator releases the charge even though the payload is reachable again.
The diagnostic checks that resurrection occurred and reports the charge as an
observation. The embedding conformance suite exercises supported lifetime rules.

## Documentation website

Regenerate the static site and its search metadata with
`uv run website/learn/render_manual.py`. The production base URL is
`https://atom-lang.com/`. Pass `--site-url` when testing another HTTPS base.
Serve `website/` at the domain root so the crawler can retrieve
`/robots.txt` and the sitemap can resolve its canonical URLs.
