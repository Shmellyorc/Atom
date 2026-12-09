# Atom

Atom is an indentation-based, dynamically typed language with a C17 runtime. It supports scripting and native embedding, with contiguous packed storage for data that needs a predictable memory layout.

## Install

Download the Atom SDK for your operating system and architecture. Verify the archive against the published SHA-256 manifest, extract it, and put its `bin` directory on `PATH`. Run `atom --version` to confirm the version you installed. When upgrading, install in a new directory and update `PATH` and any explicit editor toolchain settings. [Install Atom](https://atom-lang.com/install/) · [Downloads](https://atom-lang.com/download/)

To download the latest published Linux x86-64 package with GitHub CLI, run the command below in an empty directory. Change the package suffix for your operating system and architecture. Add the desired release tag after `download` to pin a version.

~~~sh
gh release download --repo Shmellyorc/Atom --pattern 'Atom-v*-linux-x86_64.tar.gz' --pattern SHA256SUMS
~~~

## Build

Use CMake 3.25 or newer and a C17 compiler. The bundled native libraries use GNU Make, a POSIX shell, and Perl. On Windows use a MinGW-w64 toolchain for the full configuration. CMake downloads and verifies pinned source archives during configuration and build.

~~~sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
build/atom run examples/config.atom
~~~

The [platform and validation guide](docs/local-validation.md) lists native configurations, build prerequisites, and the hosted conformance matrix. Individual modules can be selected at configure time.

Build the browser interpreter and static playground using the [WebAssembly guide](docs/webassembly.md).

| CMake option | Controls |
| --- | --- |
| ATOM_WITH_JSON | The yyjson-backed JSON module |
| ATOM_WITH_JIT | MIR JIT compilation on Linux x86-64 and ARM64, enabled explicitly |
| ATOM_WITH_REGEX | PCRE2 regular expressions in the text module |
| ATOM_WITH_RANDOM | The PCG-backed random module |
| ATOM_WITH_UV | Clocks, filesystem, processes, workers, and networking |
| ATOM_WITH_FFI | Native library interoperation with Unix or MinGW toolchains |
| ATOM_WITH_TLS | OpenSSL-backed cryptography, Base64, and TLS |
| ATOM_WITH_HTTP | HTTP client and server support, using libcurl and llhttp |
| ATOM_WITH_ARCHIVE | miniz-backed compression and ZIP archives |
| ATOM_WITH_SQLITE | Embedded SQL, enabled explicitly |
| ATOM_BUILD_SHARED | The shared embedding library |
| ATOM_BUILD_CLI | The command-line tools |

## Run and distribute

~~~sh
build/atom check examples/config.atom
build/atomc examples/config.atom -o build/config.atomb
build/atom run build/config.atomb
build/atom disassemble build/config.atomb
build/atom fmt examples/config.atom
build/atom repl
~~~

Use `atom run FILE --profile` to report instruction and native execution counters to standard error. Program arguments go after `--`.

Use **build** for a native executable on Linux, Windows with MinGW, or macOS. On Linux and Windows, **publish** creates an executable that contains the Atom VM and validated bytecode. Use an `.exe` output name on Windows. **emit-c** writes the C source used by the native build.

~~~sh
build/atom build examples/config.atom -o build/config-native
build/atom publish examples/config.atom -o build/config-vm
~~~

The native build uses `cc` on Unix and `gcc` on Windows. Set `ATOM_CC` to the path of GCC or Clang to select it explicitly. Both executable formats bundle the Atom runtime and transitively imported Atom modules. Add `--resource NAME=FILE` for each embedded asset and read it with `resource.read(NAME)`. Use `--module-path DIRECTORY` to add a library directory, or `--project FILE` to load a project configuration with one `module_path = DIRECTORY` entry per line. Explicit relative imports resolve from the importing file.

To build an application with a separate toolchain, run `atom emit-c FILE -o app.c` and link `app.c` with `Atom::Static` from an installation built for the target. Generate the C with the same Atom release as the target runtime. The [platform and validation guide](docs/local-validation.md) includes an example CMake project.

`atom build` selects the standard modules imported anywhere in the bundled application and links the code they need. `atom publish` packages bytecode and resources with the existing VM executable and runs without a C compiler.

For workstation performance comparisons, use the [CLI performance gate](benchmarks/README.md). It runs separately from cross-platform conformance CI.

Use `atom build FILE -o APP --strip` for a stripped Linux executable. `--debug` emits source-level information for generated C. A Linux distribution can keep that information in an `APP.debug` file using `objcopy --only-keep-debug APP APP.debug`, then attach it with `objcopy --strip-debug --add-gnu-debuglink=APP.debug APP`.

To use the MIR JIT, configure a build with ATOM_WITH_JIT enabled and run a program with --jit.

~~~sh
cmake -S . -B build-jit -DCMAKE_BUILD_TYPE=Release -DATOM_WITH_JIT=ON
cmake --build build-jit --parallel
build-jit/atom run examples/particles.atom --jit
~~~

## Embed

~~~sh
cmake --install build --prefix /path/to/atom
~~~

Set `CMAKE_PREFIX_PATH` to the installation prefix when configuring an embedding project. The installed CMake package provides `Atom::Static` and `Atom::Shared`.

~~~cmake
find_package(Atom CONFIG REQUIRED)
add_executable(example embed.c)
target_link_libraries(example PRIVATE Atom::Static)
~~~

See [the embedding example](examples/embed.c), [the language specification](docs/language.md), [the standard library reference](docs/stdlib.md), [the dependency evaluation](docs/dependencies.md), [local validation and benchmarks](docs/local-validation.md), and [the release notes](CHANGELOG.md).

## Distribution files

The source distribution uses the versioned source tree. An SDK distribution comes from `cmake --install` into an empty staging directory. Distribute the project's MIT license and the applicable dependency notices with executables built using Atom. The SDK installs these files under `share/atom`. See [dependency licenses](docs/dependencies.md).

## Examples and editor support

The [examples directory](examples) includes TCP and HTTP programs, coroutines, parallel workers, native calls, an embedded VM, and two raylib applications. Run the raylib programs with a local raylib 6.0 shared library, for example `build/atom run examples/raylib/window.atom -- libraylib.so`. Pass `--verify` after the library path to exercise the native records or callback. Pass `--verify-window` to render three frames in a hidden window on an available display. [raylib 6.0 release](https://github.com/raysan5/raylib/releases/tag/6.0)

The SDK includes AtomLS for completion, diagnostics, navigation, rename, and formatting. The [Atom Language Bible](docs/ATOM.md) covers the language, standard library, embedding API, and complete example programs. See the [editor setup guide](docs/editors.md) for VS Code, VSCodium, Neovim, and Vim.
