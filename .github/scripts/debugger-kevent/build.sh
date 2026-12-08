#!/usr/bin/env bash
set -euo pipefail
source_dir=$1
destination=$2
script_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
bash "$script_dir/../debugger-polling/build.sh" "$source_dir" "$destination"

build="$destination/atom-release-build"
kevent_source="$build/_deps/atom_libuv-src/src/unix/kqueue.c"
install -m 644 "$script_dir/kevent-probe.inc" "$(dirname "$kevent_source")/atom-kevent-probe.inc"
python3 - "$kevent_source" <<'PY'
from pathlib import Path
import sys

path = Path(sys.argv[1])
text = path.read_text()
entry = "void uv__io_poll(uv_loop_t* loop, int timeout) {"
call = "    nfds = kevent(loop->backend_fd,"
assert text.count(entry) == text.count(call) == 1
path.write_text(text.replace(entry, '#include "atom-kevent-probe.inc"\n\n' + entry)
                    .replace(call, "    nfds = atom_observe_kevent(loop->backend_fd,"))
PY
for interval in 1 16; do
    {
        printf '#define ATOM_DEBUG_POLL_INTERVAL %s\n' "$interval"
        printf '#define ATOM_DEBUG_POLL_MEASURE 1\n'
    } >"$source_dir/cli/debug_poll_config.h"
    cmake --build "$build" --target atom --parallel 4
    install -m 755 "$build/atom" "$destination/atom-variants/kevent-$interval"
done
