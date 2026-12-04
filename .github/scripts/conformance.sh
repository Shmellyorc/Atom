#!/usr/bin/env bash
set -euo pipefail

flags=
set --
if [[ "$ATOM_CI_SANITIZERS" == true ]]; then
    flags='-fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer'
    set -- --sanitizers
fi

cmake -S . -B build-ci -G Ninja \
    -DCMAKE_BUILD_TYPE="$ATOM_CI_CONFIG" -DCMAKE_C_COMPILER="$ATOM_CI_CC" \
    -DCMAKE_C_FLAGS="$flags" -DATOM_BUILD_LSP=ON -DATOM_WITH_JIT="$ATOM_CI_JIT" -DATOM_WITH_SQLITE=ON
cmake --build build-ci --parallel 4
python3 tests/run.py build-ci --arch "$ATOM_CI_ARCH" "$@"
