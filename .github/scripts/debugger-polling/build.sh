#!/usr/bin/env bash
set -euo pipefail

source_dir=$1
destination=$2
script_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
build="$destination/atom-release-build"
artifacts="$destination/atom-variants"
mkdir -p "$artifacts"

options=()
if [[ -n ${ATOM_DEPENDENCY_CACHE:-} ]]; then
    options+=(-C "$ATOM_DEPENDENCY_CACHE")
fi
if command -v ninja >/dev/null; then
    options+=(-G Ninja)
fi
cmake -S "$source_dir" -B "$build" "${options[@]}" -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_C_COMPILER="${CC:-clang}" -DATOM_BUILD_LSP=ON -DATOM_WITH_JIT=OFF -DATOM_WITH_SQLITE=ON
cmake --build "$build" --target atom --parallel "${ATOM_BUILD_JOBS:-4}"
install -m 755 "$build/atom" "$artifacts/per-instruction"
python3 - "$build" "$destination" <<'PY'
import hashlib
from pathlib import Path
import sys
root, destination = map(Path, sys.argv[1:])
digest = hashlib.sha256((root / 'libatom.a').read_bytes()).hexdigest()
(destination / 'runtime-sha256.txt').write_text(digest + '\n')
print('Atom static runtime SHA-256', digest)
PY

git -C "$source_dir" apply --check "$script_dir/interval.patch"
git -C "$source_dir" apply "$script_dir/interval.patch"
for variant in interval-16 interval-64 interval-256 traced-instruction traced-64; do
    case "$variant" in
        interval-*) slots=${variant#interval-}; measure=0 ;;
        traced-instruction) slots=1; measure=1 ;;
        traced-64) slots=64; measure=1 ;;
    esac
    {
        printf '#define ATOM_DEBUG_POLL_INTERVAL %s\n' "$slots"
        printf '#define ATOM_DEBUG_POLL_MEASURE %s\n' "$measure"
    } >"$source_dir/cli/debug_poll_config.h"
    cmake --build "$build" --target atom --parallel "${ATOM_BUILD_JOBS:-4}"
    install -m 755 "$build/atom" "$artifacts/$variant"
done
python3 - "$build" "$artifacts" <<'PY'
import hashlib
from pathlib import Path
import sys
root, executables = map(Path, sys.argv[1:])
runtime = root / 'libatom.a'
assert hashlib.sha256(runtime.read_bytes()).hexdigest() == (executables.parent / 'runtime-sha256.txt').read_text().strip()
paths = [runtime, *sorted(executables.iterdir())]
(executables.parent / 'executable-sha256.txt').write_text(''.join(
    f'{hashlib.sha256(path.read_bytes()).hexdigest()}  {path.name}\n' for path in paths
))
PY

if [[ $(uname -s) == Darwin ]]; then
    fixture="$destination/ffi-fixture.dylib"
    "${CC:-clang}" -dynamiclib -pthread "$source_dir/tests/fixture.c" -o "$fixture"
else
    fixture="$destination/ffi-fixture.so"
    "${CC:-clang}" -shared -fPIC -pthread "$source_dir/tests/fixture.c" -o "$fixture"
fi
printf '%s\n' "$fixture" >"$destination/fixture-path.txt"
