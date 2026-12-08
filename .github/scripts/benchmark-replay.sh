#!/usr/bin/env bash
set -euo pipefail
export LC_ALL=C

probe_counters() {
    local report=$1
    local events=cycles:u,instructions:u,branches:u,branch-misses:u
    if ! command -v perf >/dev/null; then
        printf '%s\n' 'Hardware counters unavailable: perf is absent from this environment.' | tee "$report"
        return 1
    fi
    if perf stat --no-big-num -x, -e "$events" -- python3 -c 'sum(range(10_000_000))' >"$report" 2>&1 &&
        awk -F, '
            $1 ~ /^[0-9]+$/ && $1 > 0 && $5 + 0 >= 99 &&
            $3 ~ /^(cycles|instructions|branches|branch-misses):u$/ { counted[$3] = 1 }
            END { exit !(length(counted) == 4) }
        ' "$report"; then
        cat "$report"
        return 0
    fi
    cat "$report"
    printf '%s\n' 'Hardware counters unavailable at 99% coverage in this environment.' | tee -a "$report"
    return 1
}

record_scheduling() {
    local output=$1
    {
        awk '/^cpu[0-9]* / { print }' /proc/stat
        if [[ -r /sys/fs/cgroup/cpu.stat ]]; then
            cat /sys/fs/cgroup/cpu.stat
        fi
    } >"$output"
}

operation=$1
results=$2
case "$operation" in
    host)
        {
            uname -sr
            lscpu
            grep '^Cpus_allowed_list:' /proc/self/status
            cat /proc/sys/kernel/perf_event_paranoid
        } | tee "$results/host-system.txt"
        probe_counters "$results/host-perf.txt" || true
        ;;
    replay)
        cd /atom/package
        {
            cat /etc/os-release
            getconf GNU_LIBC_VERSION
            python3 --version
            perf --version
        } | tee "$results/container-system.txt"
        sha256sum -c SHA256SUMS | tee "$results/package-checksums.txt"
        options=()
        if probe_counters "$results/container-perf.txt"; then
            options+=(--perf)
        fi
        record_scheduling "$results/scheduling-before.txt"
        for round in first second; do
            python3 ./run-benchmarks.py --samples 15 "${options[@]}" --output "$results/$round"
        done
        record_scheduling "$results/scheduling-after.txt"
        ;;
    *)
        exit 2
        ;;
esac
