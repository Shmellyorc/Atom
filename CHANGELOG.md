# Atom release notes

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
