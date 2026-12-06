# WebAssembly and the browser playground

The playground runs Atom source in a dedicated Web Worker on the local device. Select an example or edit the source, then choose **Run**. Use **Stop** to end an active run or **Reset** to restore the selected example and release the worker. Each run uses a fresh VM. The console shows standard output, diagnostic locations and traces, execution time, and the VM's managed allocation charge at the end of the run.

## Build and serve

Use CMake 3.25 or newer, a CMake-supported build tool such as Make, Git, Bash, and the pinned Emscripten SDK. The SDK includes Node.js and npm. Python 3 can serve the site locally.

```sh
version=$(cat cmake/emscripten-version.txt)
git clone --depth 1 --branch "$version" https://github.com/emscripten-core/emsdk.git build/emsdk
build/emsdk/emsdk install "$version"
build/emsdk/emsdk activate "$version"
source build/emsdk/emsdk_env.sh

bash scripts/build-wasm.sh build/wasm
npm --prefix website/playground ci --ignore-scripts
npm --prefix website/playground run stage -- "$PWD/build/wasm"
python3 -m http.server 8016 --bind 127.0.0.1 --directory website
```

Open `http://127.0.0.1:8016/playground/`. For static hosting, serve the `website/` directory with the staged `website/playground/assets/` files. Serve the `.wasm` file as `application/wasm` and the `.mjs` modules as JavaScript. The editor loads on the playground page. The Wasm binary loads on the first run.

The build produces `atom.wasm` and `atom.mjs`. Staging places the pair together in a content-versioned directory under `assets/` and writes `assets/runtime.mjs` to select it. The staged files also include the bundled CodeMirror editor and `THIRD-PARTY-NOTICES.txt`.

Git-based deployments serve the checked-in playground assets. When changing the runtime, editor, or staging inputs, rebuild them with the pinned SDK and commit the staged files with the source change. CI rebuilds the assets and checks that the checkout matches.

Publish the complete staged site over HTTPS. Revalidate the page, its scripts, and `assets/runtime.mjs` so clients pick up deployments. The content-versioned directories can use a long immutable cache lifetime. Publish the new pair before the selector that references it, and keep prior versioned directories available for clients that still reference them. Enable compression for JavaScript and WebAssembly on the static host.

## Runtime capabilities

| Available | Browser scope |
| --- | --- |
| Core language | Functions, closures, errors, arrays, dictionaries, packed records, strings, characters, signed and unsigned 64-bit integers, and 64-bit floating point |
| `math`, `collection`, `binary`, `text`, `json`, `random` | Math, collections, byte buffers and encodings, Unicode and regular expressions, JSON, and deterministic pseudorandom numbers |
| `runtime` | Collection, heap statistics, weak references, VM profiling, and reducing instruction and call limits |
| `task` | Coroutines using `create(coroutine, ...)`, `task.resume`, `task.cancel`, and `task.status` |

The browser leaves out filesystem and resource loaders, native libraries, FFI, processes, sockets and HTTP, OS and clock modules, worker threads, channels, timers, archive, SQLite, and OpenSSL. An unavailable standard module reports an unknown-module diagnostic. File imports report that the host disabled them.

The C17 compiler produces the same Atom bytecode used by the native VM. The browser runs that bytecode in the interpreter. MIR and AOT generate native machine code on supported desktop targets and are outside the playground. The browser uses wasm32 pointers and the size limits of its bounded memory, while Atom's numeric values stay inside the VM. The JavaScript interface exchanges UTF-8 source, console text, and diagnostics.

## Limits

| Playground resource | Limit |
| --- | ---: |
| UTF-8 source | 128 KiB |
| Standard output | 64 KiB |
| Interpreter instruction budget | 5,000,000 |
| Atom call depth | 128 frames |
| Managed VM allocation charge | 16 MiB |
| WebAssembly linear memory | 128 MiB per worker |
| Program execution | 5 seconds after initialization |

The managed figure covers Atom's charged allocations, including their accounting headers. The collector heap has a separate 96 MiB cap. WebAssembly linear memory also holds C and Asyncify stacks, collector bookkeeping, library allocations, and other runtime state. The page gives the runtime 20 seconds to load and initialize. It enforces the execution deadline by terminating the worker, which also releases the instance's linear memory. The next run creates a new worker after a Stop, Reset, or timeout.

## Qualification

Run the optimized collector and runtime conformance tests after building.

```sh
cmake --build build/wasm --target atom_wasm_probe --parallel
node tests/wasm/conformance.mjs build/wasm
```

Pass an installed native Atom executable as a second argument to compare fixture output and checksums with the native VM and test native bytecode in the browser interpreter. The collector probe verifies that an optimized Wasm local keeps an interior pointer alive across collection. Its control disables register scanning and verifies that the weak target disappears.

The browser suite checks the actual page and worker, including cold loading, examples, allocation and output limits, stopping a run, automatic timeout, worker recreation, and mobile layout.

```sh
(cd website/playground && npx playwright install chromium firefox webkit)
npm --prefix website/playground run test:browser
```

Run the browser command while the local server is active. Hosted conformance exercises Chromium, Firefox, and Playwright WebKit. A separate macOS job uses SafariDriver and the same staged assets to exercise Apple Safari.
