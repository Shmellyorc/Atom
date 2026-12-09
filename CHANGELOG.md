# Atom release notes

## 0.3.2

- The debugger handles fragmented and buffered requests, protects debugger input from the program, and forwards bounded native stdout and stderr to the Debug Console. During execution, it polls for idle input every 16 instructions and checks breakpoints on every instruction.
- Exception diagnostics preserve the original fault location through `finally`. Debugger launch diagnostics and stack locations use the editor protocol's source coordinates.
- VS Code and VSCodium show Atom-specific file icons in light and dark themes. The WebAssembly archive includes the rebuilt Atom 0.3.2 runtime.

The native ABI remains 7. The SDK continues to read compact bytecode format 4 and supports formats 5 and 6.

## 0.3.1

- Larger modules and functions use independently indexed bindings and wide bytecode where needed. The compiler continues to emit compact bytecode for programs that fit the earlier format.
- AtomLS completes members of large modules and dictionaries returned from factories. VS Code and VSCodium show signatures, hover, navigation, and semantic highlighting for native functions exposed through Atom wrappers.
- The SDK includes an Atom debug adapter. Press **F5** in a saved Atom file to set breakpoints, step through source, and inspect variables and watches in VS Code or VSCodium.

The native ABI remains 7. The SDK reads compact format 4 and supports formats 5 and 6 for independently indexed bindings and wide operands. See the [editor setup guide](docs/editors.md) and [Atom Language Bible](docs/ATOM.md).

## 0.3.0

This release adds the Atom Playground and integrates runnable examples throughout the Atom website.

- The Playground compiles Atom source to bytecode and runs it in a dedicated Web Worker. It uses Emscripten 6.0.13 and limits source size, output, instructions, memory, and execution time.
- Browser-compatible examples in the documentation open in the Playground with their source loaded. The native SDK continues to provide filesystem access, networking, FFI, worker threads, archives, and SQLite.
- The website shares its navigation across the Playground, Examples, Manual, and Standard Library. Code examples use the same toolbar across the site.
- Native distribution includes six SDK archives, the VS Code and VSCodium extension, and tagged source. The release also includes the matching WebAssembly binary and JavaScript module.

The native ABI is 7 and the bytecode format is 4. Install the SDK in a new directory and point your PATH and editor at that installation. See the [installation guide](https://atom-lang.com/install/) and [editor setup](docs/editors.md).

## 0.2.0

This development prerelease adds editor tooling and the complete Atom Language Bible.

- AtomLS provides diagnostics, contextual completion, hover, signature help, navigation, rename, code actions, formatting, and semantic highlighting.
- The VS Code and VSCodium extension discovers the Atom SDK and provides commands to run, check, compile, and build programs.
- The SDK includes Neovim and Vim integrations. See the [editor setup guide](docs/editors.md).
- The [Atom Language Bible](docs/ATOM.md) covers the language, standard library, native interoperability, embedding, and complete example programs.
- The seven-job conformance matrix validates the installed language server. Release downloads include six native SDK packages, a VSIX, tagged source, and SHA-256 checksums.

This release uses native ABI 7 and bytecode format 4. Debug adapter support is deferred.

## 0.1.0

The first development release includes the Atom language, its C17 runtime, and command-line and embedding tools.

- Indentation-based source, Unicode text, closures, ordered collections, packed data, modules, and structured exceptions.
- Register bytecode, an optional MIR JIT on Linux, and ahead-of-time compilation through generated C.
- Coroutines, isolated workers, channels, TCP and UDP, HTTP and HTTPS, cryptography, and native interoperability.
- Source and bytecode execution, formatting, disassembly, a REPL, embedded resources, and standalone application packaging.
- Static and shared embedding libraries, an installed CMake package, and optional JSON, regex, compression, and database support.

See the [platform guide](docs/local-validation.md) for tested configurations and the [language specification](docs/language.md) for execution and embedding semantics. Generate native C with the same native ABI as the target installation. The native ABI is 7 and the bytecode format is 4.
