# CLI performance gate

Run the gate with two installed Atom SDKs and a pinned GCC 16.2.0 compiler. Choose one logical CPU per physical core. On the development Zen 1 workstation the established pair is CPU 1 and CPU 7.

```sh
python3 benchmarks/cli_gate.py \
    --baseline /path/to/baseline/bin/atom \
    --candidate /path/to/candidate/bin/atom \
    --cc /path/to/gcc-16.2.0 \
    --cpu 1 7 --output build/cli-gate
```

The gate runs the VM, JIT, and AOT with seeds 37 and 61. It covers direct and indirect calls, numeric and protected loops, packed fills and records, scalar and pointer FFI, tiles and entities, array and dictionary access, and coroutine switching. It also compares CLI startup and expanded-program AOT compilation. Where a checked-in checksum is unavailable, the baseline execution supplies the expected checksum.

The gate runs 12 workload calls before timing MIR and five before timing VM and AOT. A separate MIR probe checks that the timed batch completes without a new successful compilation. Functions can remain in the interpreter. The expanded driver (`run.py`) starts with 12 warmup calls and records its separate first-call and warmup checks. If a warm probe compiles, the driver tries 24, 48, then 96 calls and records which count it used. Use the recorded warmup counts and compilation deltas when comparing results.

Each timed pair randomizes baseline and candidate order. A workload change is the geometric mean of its per-core and per-seed median paired ratios. An initial slowdown above 5% on any core and seed triggers a longer retest for that workload. A suite geometric mean above 2% triggers a longer retest of the suite. The report flags changes that cross the threshold in both passes. The thresholds identify work to investigate and do not change the program exit status.

Keep the host idle and use the same compiler and dependency configuration for both SDKs. The JSON report records the raw pairs, allocations, RSS, artifact hashes, and selected CPUs. Use `--case` or `--mode` to narrow a follow-up investigation. Run the complete gate when evaluating an architectural change.
