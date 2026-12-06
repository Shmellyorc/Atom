#!/usr/bin/env bash
set -euo pipefail

root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
build=${1:-"$root/build/wasm"}
version=$(cat "$root/cmake/emscripten-version.txt")
if ! command -v emcc >/dev/null || [[ $(emcc -dumpversion) != "$version" ]]; then
    echo "Activate Emscripten SDK $version before building Atom for WebAssembly." >&2
    exit 1
fi

emcmake cmake -S "$root" -B "$build" -DCMAKE_BUILD_TYPE=Release \
    -DATOM_BUILD_SHARED=OFF -DATOM_BUILD_CLI=OFF -DATOM_BUILD_LSP=OFF -DATOM_WITH_JIT=OFF \
    -DATOM_WITH_UV=OFF -DATOM_WITH_FFI=OFF -DATOM_WITH_TLS=OFF -DATOM_WITH_HTTP=OFF \
    -DATOM_WITH_ARCHIVE=OFF -DATOM_WITH_SQLITE=OFF \
    -DATOM_WITH_JSON=ON -DATOM_WITH_REGEX=ON -DATOM_WITH_RANDOM=ON
cmake --build "$build" --target atom_web --parallel
