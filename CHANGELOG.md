# Atom release notes

## 0.1.0

The first development release includes the Atom language, its C17 runtime, and command-line and embedding tools.

- Indentation-based source, Unicode text, closures, ordered collections, packed data, modules, and structured exceptions.
- Register bytecode, an optional MIR JIT on Linux, and ahead-of-time compilation through generated C.
- Coroutines, isolated workers, channels, TCP and UDP, HTTP and HTTPS, cryptography, and native interoperability.
- Source and bytecode execution, formatting, disassembly, a REPL, embedded resources, and standalone application packaging.
- Static and shared embedding libraries, an installed CMake package, and optional JSON, regex, compression, and database support.

See the [platform guide](docs/local-validation.md) for tested configurations and the [language specification](docs/language.md) for execution and embedding semantics. Generate native C with the same native ABI as the target installation. The native ABI is 7 and the bytecode format is 4.
