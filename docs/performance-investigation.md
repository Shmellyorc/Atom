# Atom expanded performance investigation

Measured December 3, 2026 on Linux x86-64. The suite covers 79 workloads at sizes 64, 512, and 4096. It checks Atom VM, JIT, and AOT against the published SDK, the existing optimized runtime, and equivalent Go, Lua, and LuaJIT workloads where available.

## Baselines and toolchains

| Build | Provenance |
| --- | --- |
| Published | Linux x86-64 Atom v0.2.0 SDK at tag commit `c2ced09692939d4a8df50d7075b21917ff69c5a3`. The published archive matches SHA-256 `c7f86ae077cdd5db38ada24aab7fa408708ebe75a6a4b5492f51c58307dffaa3`. The SDK's ELF compiler note records Ubuntu GCC 13.3.0. |
| Current | Runtime at `15861b4`, built in the extracted, digest-pinned GCC 16.2.0 trixie image with BFD 2.44 and a glibc 2.41 sysroot. Atom executable SHA-256 `c9bf4a420ed0387f5d25ee9f57e412df6533467bc93ae11323239cfb8d999edb`. |
| Final | Runtime at `d40152a`, built with the same pinned toolchain and bundled dependencies as Current. Atom executable SHA-256 `3be8408152adf7055aac4637e5f957d50b10ee0310220ca7ab85e4d1fb65e2ec`. |

The Linux release builds use CMake 4.3.4, Ninja 1.13.2, `-O3 -DNDEBUG`, MIR 1.0.0, and BDWGC 8.2.12. All three SDKs compile generated C at the Atom CLI's C17 and `-O2` defaults using the pinned image's GCC, BFD, and sysroot. The measurement host executes the resulting programs with glibc 2.44. Peer versions are Go 1.27.4, Lua 5.5.1, and LuaJIT 2.1.1795877850 at revision `b82d612fe6d4d9901e63cb9fb9d7ddd201b03180`. [Published SDK](https://github.com/Shmellyorc/Atom/releases/tag/v0.2.0) · [Release toolchain](release-toolchain.md)

## Measurement method

The Ryzen 7 1700X host ran cases on logical CPU 3 with one BDWGC marker. Parallel processing used CPUs 3, 5, 7, and 9, which are four distinct physical cores. Each row is the median of five rotated trials. Suite startup uses 15 trials. Compilation uses three trials after a priming build, including a warm Go cache. Linux `wait4` reports peak RSS for the fresh process.

Cold execution includes process launch and first use. The OS page cache stays available. Warm execution runs five untimed calls, followed by a timed batch of at least three calls. The batch target is 10 ms, capped at 256 calls, and every runtime reads a monotonic clock inside the process. High-variance cases such as thread creation, forced collection, and filesystem work should be interpreted with their raw sample spread.

Size and seed are runtime arguments. Each invocation checks its checksum. The primary matrix uses seed 37 and three sizes. A second run uses seed 61 at 64 and 512. Atom-only operations also run against the published SDK where supported. The embedded-resource case runs in AOT, which carries the fixture in its package. [Driver and fixtures](../benchmarks) · [Reproduction commands](local-validation.md#benchmarks)

Cross-language rows share inputs, logical operations, checksums, and retained lifetimes where the language supports them. Hash-map iteration order can differ when the checksum is order-independent. Go uses typed scalars, slices and maps where those representations fit. Its game entities remain dictionaries. Go's tree and cyclic-node fixtures use typed node objects, and its buffered channel transfers a typed message by value. The Atom channel copies dynamic dictionaries into the receiving VM. Lua's protected calls include a function boundary. Plain Lua lacks the mutable packed storage and native-call interface exercised here. LuaJIT uses FFI for those rows and runs the callback loop outside tracing. The suite skips cross-language entries without a suitable equivalent.

## Identified bottlenecks

- **Dictionary deletion.** In the size-4096 VM profile, rebuilding the slot index, XXH64, and value hashing accounted for about 93% of sampled time. Atom now repairs the affected open-addressing probe chain, compacts the ordered entries, and updates slot offsets. The same rotated VM counter workload retired 26.34 billion → 4.75 billion instructions and 120.51 million → 0.73 million branch misses. The conformance case exercises deletion and reinsertion through colliding, equivalent numeric keys and checks insertion order. [Table implementation](../src/runtime/table.c)
- **Dynamic lookup and dispatch.** At size 4096, VM dispatch accounted for about 50% of pathfinding samples and 34% of entity-update samples. Dictionary probing and lookup accounted for another 19% of entity-update samples. A small VM-local builtin cache removes repeat builtin name resolution from array growth, type checks, and other ordinary calls. Interactive bindings retain precedence, and replacement through the embedding API clears the cache. [VM lookup](../src/vm/execute.c)
- **Call setup and allocation.** Variadic calls and dense slices know their output length. They allocate the destination buffer at that size and copy contiguous values together. Frame preparation and call dispatch remain visible in pathfinding. The dictionary-method workload still allocates a bound function per member expression. Those functions are first-class values with observable identity. [Call setup](../src/vm/call.c) · [Array slicing](../src/runtime/access.c)
- **Standard library overhead.** JSON decoding now reserves array storage at the parsed size and obtains one dictionary value slot per unique object key. This keeps duplicate-key rejection and removes the previous lookup before insertion. The direct yyjson control parses the same bytes and reads the same fields. The OpenSSL control performs the same one-shot SHA-256 operation. The difference from Atom includes argument conversion, managed values, dispatch and final result access. [JSON implementation](../src/stdlib/json.c)

## Reading the results

Warmed values are milliseconds per invocation. Cold values include process startup. RSS is resident memory for the measured process. Executable sizes count bytes on disk and exclude separate shared libraries. The suite's VM and JIT share the SDK executable. Their bytecode is the entry module, so fresh startup still compiles imported source modules. The AOT executable embeds all suite modules and the sample resource.

Atom and Go report cumulative managed bytes per warmed invocation. Lua and LuaJIT report net heap change, which can be negative after collection. The C dependency control does not instrument allocation. The collector experiment times raw managed allocation and the same allocation followed by dictionary initialization, two writes, and two reads. Mark and reclaim intervals can overlap stop-the-world time. Variation in the raw controls reflects collection scheduling on this host.

## Warmed execution at size 4096

| Workload | Published VM / JIT / AOT | Current VM / JIT / AOT | Final VM / JIT / AOT | Go | Lua | LuaJIT |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Mixed arithmetic | 0.773 / 0.552 / 0.235 | 0.329 / 0.512 / 0.223 | 0.348 / 0.479 / 0.222 | 0.016 | 0.148 | 0.024 |
| Indirect calls | 0.939 / 0.713 / 0.576 | 0.508 / 0.657 / 0.465 | 0.479 / 0.635 / 0.445 | 0.013 | 0.219 | 0.035 |
| Default and variadic arguments | 4.934 / 4.939 / 4.370 | 3.705 / 4.354 / 4.025 | 3.351 / 3.643 / 3.526 | — | 1.726 | 0.695 |
| Mutable closures | 0.923 / 0.739 / 0.634 | 0.482 / 0.665 / 0.432 | 0.479 / 0.620 / 0.424 | 0.013 | 0.206 | 0.026 |
| Dictionary lookup and update | 10.596 / 8.803 / 8.719 | 7.014 / 7.770 / 6.720 | 6.902 / 7.440 / 6.734 | 1.652 | 2.351 | 0.546 |
| Dictionary deletion and reinsertion | 127.437 / 126.431 / 132.936 | 304.399 / 292.458 / 304.762 | 35.787 / 36.493 / 35.482 | 0.618 | 0.758 | 455.932 |
| Packed floating-point arrays | 1.060 / 1.295 / 0.613 | 0.693 / 1.195 / 0.510 | 0.765 / 1.216 / 0.504 | 0.034 | — | 0.034 |
| Packed particles | 3.926 / 3.923 / 3.221 | 2.780 / 3.629 / 3.031 | 2.938 / 3.589 / 3.108 | 0.076 | — | 0.213 |
| Cyclic objects | 2.462 / 2.397 / 1.914 | 1.587 / 2.026 / 1.575 | 1.692 / 2.119 / 1.624 | 0.093 | 1.057 | 0.376 |
| Entity updates | 16.997 / 15.567 / 12.977 | 12.999 / 12.478 / 11.805 | 13.068 / 12.696 / 11.697 | 2.968 | 4.700 | 0.954 |
| Inventory | 14.848 / 7.112 / 5.632 | 7.834 / 6.389 / 4.800 | 7.822 / 6.366 / 4.722 | 1.633 | 4.817 | 0.567 |
| Tile collision | 23.277 / 9.816 / 11.159 | 11.366 / 9.404 / 8.884 | 11.462 / 9.138 / 8.764 | 0.391 | 6.623 | 0.714 |
| Pathfinding | 171.437 / 125.447 / 130.235 | 123.338 / 122.523 / 111.984 | 122.867 / 117.344 / 105.374 | 1.243 | 37.171 | 10.803 |
| Event dispatch | 40.989 / 36.385 / 33.836 | 25.562 / 29.010 / 26.366 | 27.573 / 30.209 / 27.128 | 8.567 | 16.142 | 0.515 |
| JSON configuration round trip | 35.164 / 36.993 / 35.169 | 28.708 / 33.051 / 30.070 | 26.721 / 31.495 / 30.620 | 76.741 | — | — |
| Channels with message transfer | 16.310 / 15.102 / 14.810 | 11.330 / 13.038 / 13.380 | 11.615 / 12.889 / 12.611 | 0.242 | — | — |
| Parallel processing | 3.933 / 4.202 / 3.470 | 3.121 / 3.676 / 2.998 | 2.922 / 3.367 / 2.699 | 0.160 | — | — |
| Retained-graph GC pause | 0.345 / 0.457 / 0.313 | 0.308 / 0.417 / 0.284 | 0.316 / 0.408 / 0.283 | — | — | — |
| Nested exceptions | 111.996 / 114.156 / 118.550 | 103.179 / 112.719 / 105.404 | 99.424 / 109.943 / 107.776 | — | — | — |

## Scaling in the VM

| Workload | 64 current → final | 512 current → final | 4096 current → final |
| --- | ---: | ---: | ---: |
| Dictionary edit | 0.090 → 0.041 | 4.206 → 0.698 | 304.399 → 35.787 |
| Dictionary lookup | 0.119 → 0.125 | 0.917 → 0.938 | 7.014 → 6.902 |
| Entities | 0.212 → 0.224 | 1.656 → 1.644 | 12.999 → 13.068 |
| Inventory | 0.323 → 0.329 | 1.138 → 1.132 | 7.834 → 7.822 |
| Pathfinding | 2.012 → 1.950 | 15.094 → 13.982 | 123.338 → 122.867 |
| Events | 0.422 → 0.436 | 3.232 → 3.394 | 25.562 → 27.573 |
| JSON parse | 0.209 → 0.187 | 1.540 → 1.450 | 12.264 → 11.361 |

## Cold startup and executable size

| Runtime | Startup ms | Startup RSS KiB | Executable KiB |
| --- | ---: | ---: | ---: |
| Published VM | 10.059 | 6,104 | 12,203.2 |
| Published JIT | 9.983 | 6,084 | 12,203.2 |
| Published AOT | 2.964 | 4,440 | 7,787.9 |
| Current VM | 8.436 | 4,872 | 11,784.5 |
| Current JIT | 8.321 | 4,888 | 11,784.5 |
| Current AOT | 2.899 | 4,272 | 7,900.7 |
| Final VM | 8.395 | 4,884 | 11,788.6 |
| Final JIT | 8.402 | 4,940 | 11,788.6 |
| Final AOT | 2.940 | 4,248 | 7,900.8 |
| Lua | 1.327 | 2,632 | 325.1 |
| LuaJIT | 1.239 | 2,808 | 586.8 |
| Go | 1.886 | 4,500 | 4,242.6 |
| C dependencies | 0.949 | 2,640 | 5,885.5 |

## Source startup

| Runtime | Startup wall ms | Peak RSS KiB |
| --- | ---: | ---: |
| Published source | 10.549 | 6,144 |
| Current source | 8.752 | 4,956 |
| Final source | 8.746 | 5,004 |
| Lua source | 2.163 | 2,768 |
| LuaJIT source | 1.968 | 2,944 |

## Compilation

| Build target | Median ms | Peak RSS KiB | Artifact KiB |
| --- | ---: | ---: | ---: |
| Published bytecode | 3.363 | 5,384 | 3.8 |
| Published AOT | 13,070.631 | 272,912 | 7,787.9 |
| Current bytecode | 2.440 | 3,996 | 3.8 |
| Current AOT | 12,796.901 | 260,024 | 7,900.7 |
| Final bytecode | 2.771 | 3,984 | 3.8 |
| Final AOT | 12,953.629 | 260,132 | 7,900.8 |
| Lua bytecode | 2.728 | 2,688 | 20.0 |
| LuaJIT bytecode | 2.818 | 3,224 | 10.7 |
| Go executable | 89.954 | 25,464 | 4,242.6 |
| C dependencies | 431.111 | 64,564 | 5,885.5 |

## Cold workload wall time at size 4096

| Workload | Published VM / JIT / AOT | Current VM / JIT / AOT | Final VM / JIT / AOT | Go | Lua | LuaJIT |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Dictionary deletion and reinsertion | 137.322 / 143.176 / 133.893 | 310.699 / 314.581 / 302.792 | 44.936 / 52.022 / 39.027 | 3.020 | 2.376 | 436.014 |
| Packed particles | 14.190 / 26.676 / 6.288 | 11.203 / 24.479 / 6.087 | 11.424 / 24.414 / 6.071 | 2.090 | — | 2.042 |
| Entity updates | 27.060 / 42.940 / 18.010 | 21.682 / 38.610 / 15.505 | 22.537 / 38.486 / 15.769 | 4.732 | 6.721 | 2.945 |
| Event dispatch | 51.274 / 61.799 / 36.938 | 34.571 / 51.699 / 29.646 | 35.100 / 51.754 / 29.919 | 10.663 | 17.989 | 2.070 |
| JSON configuration round trip | 44.009 / 44.818 / 37.460 | 37.563 / 37.671 / 33.754 | 36.898 / 36.039 / 32.446 | 77.097 | — | — |

## Allocation and resident memory at size 4096

| Workload | VM allocated KiB current → final | VM warm RSS KiB current → final | Go allocated KiB |
| --- | ---: | ---: | ---: |
| Default and variadic arguments | 1,344.0 → 1,024.0 | 4,820 → 4,832 | — |
| Packed particles | 771.0 → 770.6 | 5,288 → 5,120 | 256.0 |
| Cyclic objects | 578.5 → 578.4 | 4,776 → 4,772 | 128.0 |
| Entity updates | 3,266.3 → 3,264.6 | 9,352 → 13,980 | 1,175.1 |
| JSON configuration round trip | 9,280.8 → 8,513.3 | 5,016 → 5,120 | 11,362.7 |

## Native and dependency controls at size 4096

| Workload | Final VM / JIT / AOT ms | Go ms | LuaJIT ms | C dependency ms |
| --- | ---: | ---: | ---: | ---: |
| FFI scalar | 0.330 / 0.500 / 0.280 | — | 0.019 | — |
| FFI arguments | 0.472 / 0.487 / 0.363 | — | 0.022 | — |
| FFI record | 2.428 / 2.809 / 2.367 | — | 1.148 | — |
| FFI pointer | 0.658 / 0.711 / 0.563 | — | 0.076 | — |
| FFI callback | 0.768 / 0.891 / 0.783 | — | 1.248 | — |
| JSON parse | 11.361 / 12.779 / 12.002 | 28.274 | — | 0.798 |
| Digest | 4.860 / 5.443 / 5.059 | 0.387 | — | 1.921 |

## Collector phases for 75,000 allocations

| C control | Automatic GC | Wall ms | Mark ms | Reclaim ms | Stopped ms | Allocated MiB | Forced GC ms |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Current raw allocation | on | 29.339 | 21.617 | 1.649 | 21.634 | 10.298 | 0.142 |
| Final raw allocation | on | 25.878 | 19.327 | 1.485 | 19.337 | 10.296 | 0.144 |
| Current initialized dictionaries | on | 27.998 | 18.689 | 1.455 | 18.700 | 10.299 | 0.136 |
| Final initialized dictionaries | on | 27.537 | 18.322 | 1.337 | 18.334 | 10.297 | 0.134 |
| Current raw allocation | off | 8.049 | 0.000 | 0.000 | 0.000 | 10.299 | 0.761 |
| Final raw allocation | off | 8.154 | 0.000 | 0.000 | 0.000 | 10.299 | 0.720 |
| Current initialized dictionaries | off | 10.289 | 0.000 | 0.000 | 0.000 | 10.299 | 0.657 |
| Final initialized dictionaries | off | 10.546 | 0.000 | 0.000 | 0.000 | 10.299 | 0.745 |

## Paired AOT preservation controls

| Legacy workload | Current ms | Final ms |
| --- | ---: | ---: |
| Numeric | 1.772 | 1.773 |
| Packed | 1.016 | 1.015 |
| Particles | 1.670 | 1.695 |
| Game grid | 1.865 | 1.804 |
| Streaming | 6.121 | 5.457 |

## Results and remaining costs

- At size 4096, deletion and reinsertion is 8.5× faster in VM, 8.0× in JIT, and 8.6× in AOT than Current. It is 3.5–3.7× faster than Published. Deleting an entry still moves the ordered suffix and, when necessary, adjusts the slot array. Sustained deletion remains linear in the dictionary size. The LuaJIT result for this particular negative-integer key churn also reproduced with tracing disabled.
- Across matched workload and size medians, the final build's geometric mean speedup over Current is 1.028× in VM, 1.051× in JIT, and 1.036× in AOT. Excluding dictionary edits gives 1.008×, 1.028×, and 1.016×. Relative to Published the gains are 1.480×, 1.138×, and 1.206×.
- In the full matrix, AOT pathfinding took 112.0 → 105.4 ms, and VM JSON round trips took 28.7 → 26.7 ms. A seven-trial paired rerun on another idle core measured 31.2 → 27.3 ms for VM JSON round trips and 4.44 → 3.92 ms for JIT default and variadic calls. VM event dispatch was 29.65 → 29.52 ms in that rerun. Entity update time moved by about 2% in the same control. The matrix shows a higher warm RSS for entity updates despite a similar allocation volume, and the collector's live heap can vary across batches.
- The paired legacy AOT range and packed-array timings remain close to Current. Some expanded numeric cases slowed against Current. At size 4096, the paired AOT bitwise loop went 0.424 → 0.495 ms, VM packed i32 0.769 → 0.893 ms, and VM nested while 3.262 → 3.606 ms. They remain faster than Published in the full matrix. The paired run also found a smaller increase for AOT particle updates. These results leave packed indexing and dispatch as optimization targets.
- Both optimized SDKs emit byte-identical C for the suite. In longer hardware-counter trials, AOT bitwise execution and VM nested while retired effectively the same number of instructions while using about 20% and 11% more CPU cycles, respectively. Longer packed i32 trials reversed the paired elapsed result in cycle counts. The cause of the timing differences remains open.
- Cold source startup is about 8.75 ms for the full suite, and linking its AOT executable takes about 13 seconds and peaks near 254 MiB RSS. The runtime executable grew by about 4.1 KiB over Current. Concurrency rows cover in-process workers, channels, and cooperative scheduling. They do not establish elapsed performance on other machines or architectures.

## Verification

The Linux release build, GCC ASan and UBSan with leak detection, and the installed SDK built with the pinned toolchain passed the full conformance suite. The size-64 expanded workload matrix also passed under the sanitizers. The primary run checked 26,370 cold and warmed workload samples across 237 case and size combinations. The second seed checked 158 case and size combinations. The formatting check used ClangFormat 22.1.8. Hosted conformance covers Linux, Windows, and macOS on x86-64 and ARM64. [Build and conformance workflow](https://github.com/Shmellyorc/Atom/actions/workflows/ci.yml)

## Local GCC profile-guided optimization

The December 5, 2026 experiment used GCC 16.2.0 on the Ryzen 7 1700X workstation. It profiled the CLI and static runtime, including the runtime linked into generated AOT applications. The AOT application C used the usual C17 compilation flags. Training covered the language, configuration, calculator, file, coroutine, parallel, and packed particle examples, plus inventory, event dispatch, binary processing, JSON, worker, and FFI workloads. The benchmark gate used seeds 37 and 61. Additional holdouts covered pathfinding, text processing, graphs, and collection algorithms.

| Measurement | Profile-use change |
| --- | ---: |
| Permanent CLI gate, geometric mean | −6.9% |
| VM indirect calls, longer paired retest | +9.9% |
| Extra holdouts, VM / JIT / AOT geometric means | −0.8% / −2.2% / −4.3% |
| CLI startup / AOT application build | −2.8% / −9.1% |
| Generated application startup on the two test cores | 4.09 → 4.15 ms / 10.24 → 9.61 ms |
| CLI executable size | 12,851,880 → 12,844,776 bytes |
| Generated AOT executable size | 8,723,960 → 8,748,752 bytes |

The baseline rebuild took 3.88 s. The instrumented rebuild, training, and profile-use rebuild took 4.32 s, 55.33 s, and 3.85 s respectively. The profile-use build consumed 96 profile files with missing and mismatched profiles treated as errors. Local SDK conformance and VM, JIT, and AOT smoke checks against the glibc 2.41 build passed. GCC reported possible uninitialized uses in the profile-use JSON build.

To reproduce the experiment, instrument `atom_cli` and `atom_static` with `-fprofile-generate=<directory>` and `-fprofile-update=atomic`, and link the CLI tools with `-fprofile-generate=<directory>`. Link the training AOT artifacts with `-lgcov` so the instrumented runtime can write its counters. Rebuild in the same object directory with `-fprofile-use=<directory>`, `-fprofile-partial-training`, `-Werror=missing-profile`, and `-Werror=coverage-mismatch`, then compare the installed SDKs with the permanent CLI gate. The repeated indirect-call slowdown keeps PGO a local, opt-in experiment. [CLI gate](../benchmarks/README.md)

## MIR literal reads and native follow-up

MIR and AOT use the same bytecode analysis to recognize an immediate, in-bounds read of an array literal built from constants and unchanged local registers. MIR polls at the original reserve and append instructions, keeps the original instruction positions for accounting, and uses ordinary array construction under either heap limit. The local embedding probe checked 843 matching results against `80649a7`, including every instruction-limit boundary in the probe, diagnostic line and column, callback interruption with and without accounting, aliasing, and per-VM and process-wide heap limits.

In 15 randomized pairs on each of two physical cores with GCC 16.2.0, the 200,000-call MIR literal probe took 74% less time and managed allocations fell from 28.8 MB to 6.2 kB. The permanent suite's workload modules had zero eligible immediate reads across their 21 array reserve sites.

The permanent application suite tested entities, inventory, tiles, pathfinding, and event dispatch at size 4096 with seeds 37 and 61. Across their warmed medians, the candidate's geometric mean change was +0.2% in the VM, +1.3% in MIR, and −1.4% in AOT. All checksums matched.

The full paired CLI gate changed by −0.3% overall. VM scalar FFI took 4.5% longer in its extended retest and 5.1% longer in a targeted retest on two additional cores. Hardware-counter runs showed a 5.0–7.1% increase in cycles with effectively identical retired instruction counts. A diagnostic GNU linker build placed JIT code in separate output sections and gave the hot VM and FFI functions identical offsets in the two executables. In this control, the timing difference moved to between −1.5% and −0.9%. The result points to native code placement, and the normal build's repeated slowdown keeps the candidate local.

### Packed collections

Replacing pathfinding's dynamic queue entries with a fixed packed i64 queue in a source control reduced allocation by 60% and AOT time by 27–29%. At the same size, disassembly shows that the temporary array in `visit` is passed to `add` and read back in `distance`. The existing packed-record alias analysis treats call operands as escaping. Automatic flattening needs to establish the builtin and callee identities, follow ownership of the containing collection across calls, and check for observable identity, mutation, and aliases. That gives a path for optimizing local collections that share these properties.

A separate runtime experiment gave exact i64 indices and values a direct packed-scalar load and store. On the permanent size-4096 workloads it reduced elapsed time for `packed_i64` by 5–8% across VM and MIR. It changed the already-packed queue's JIT time by about +0.2% and −1.2% on the two seed and core combinations. The JIT f64 controls slowed by 3.6–5.5%. This path remains an experiment.

An AOT experiment relaxed the static eligibility rule for using the existing dense-read guard. The resulting executable ran pathfinding 4.9–6.4% faster in 11 randomized pairs per seed and slowed inventory by 5.1% on both cores. Tiles, entities, and packed records stayed within 1.1%. The mixed results keep this experiment local. Using the previously built Go 1.27.4 suite executable in these runs, the current size-4096 AOT pathfinding case took 68–72 times as long as Go and the tiles case took about 15 times as long.

### Function calls

The fixed-call experiment lets MIR pass decoded callee and destination register addresses to the existing AOT call helper. It still prepares frames, checks the arguments, and supports normal runtime dispatch. Across two seeds and cores, paired size-4096 runs reduced JIT execution time by 4–6% for direct calls, 5–7% for indirect calls, and 3–4% for pathfinding. Tiles and inventory changed by around 1% or less. The experiment also matched the 843-result embedding check and remains local.

The earlier source control that substituted three simple leaf calls ran 85% faster in MIR. Those leaf regions cover almost all fixed calls in the direct-call workload. The same eligibility rules cover none of the fixed calls observed in pathfinding, where the main callees do more work and can call builtins. The frame-safety analysis can help identify a wider set of specialization candidates. A guarded implementation still needs arity, target identity and stack checks, original polling, and the callee's diagnostic context. These measurements are from one workstation.

## Isolated MIR fixed calls

The fixed-call follow-up starts from `80649a7`. MIR passes predecoded register addresses and arity to the existing AOT helper for ordinary calls. Method dispatch and FFI record reuse use their established paths. The helper still enters ordinary frames and reports errors at the original bytecode position. The Release and ASan/UBSan suites passed with GCC 16.2.0. A warmed call site switched among script and native targets, defaults, and rest arguments, then checked an arity error. VM, MIR, and AOT each counted 95,928 instructions in that fixture.

The permanent paired gate ran 1.3% faster overall. MIR direct and indirect calls ran 4.5% and 3.9% faster, respectively. In the five application workloads at size 4096, the warmed MIR geometric mean was 0.8% faster across seeds 37 and 61. Pathfinding was 0.7% slower on one seed and 1.4% faster on the other. VM scalar FFI slowed by 12.0% on the longer gate retest, so the fixed-call implementation remains in a local experimental branch.

A separate MIR prototype reused the native entry-point analysis to prove that recent producers had set the argument slots for a fixed call. It skipped repeated argument checks and still used normal frame setup, callee validation, and source locations. Compared with the fixed-call branch in paired tests, it reduced direct and indirect call time by about 2% and recursion time by 6–8%. Pathfinding gained up to 1.3%. Inventory slowed by 0.4% and 2.8%, and default/variadic argument timings varied by seed. This prototype remains local.

### Temporary collection analysis

A local census of the permanent benchmark bytecode found small array literals passed into calls in both tiles and pathfinding. The returned pair in `make_pair` is a narrower opportunity because the observed caller consumes only the two constant-indexed elements. The existing packed-record alias analysis already follows register copies and tracks escape points. Extending it across a known call would require proving the callee identity, the uses of the returned value, and the absence of observable aliases. The existing literal-read checks supply the evaluation-order and budget constraints for any such specialization.

A paired source control returned the scalar sum from the callee and kept the ordinary call boundary. At size 4096, allocations fell from about 459 kB to under 0.3 kB per invocation and elapsed time fell 79–82% across VM, MIR, and AOT on both seeds. The control moves arithmetic into the callee, so a compiler implementation would still need to preserve the original instruction accounts and diagnostic locations.

## Automatic reuse of returned scalar pairs

The returned-pair experiment starts from `80649a7`. The compiler reuses the existing bytecode entry-point and alias analysis to prove that a call result is consumed through constant indices 0 and 1 and that its aliases die before the next reuse. The runtime verifies the actual callee and i64 operands. The producer proof admits a straight-line two-element array with scalar values. It runs its ordinary frame, array appends, and return. The caller reuses a Table with atomic scalar backing storage. Dynamic targets outside the proof, escaping results, coroutine execution, and either heap limit use ordinary array construction.

In 15 randomized pairs on each of two physical cores, at size 4096 and seeds 37 and 61, the prototype reduced warm time by 62–63% in the VM, about 65% in MIR, and 69% in AOT. Managed allocation fell from about 459 kB to 0.44–0.45 kB per invocation. The permanent expanded matrix at size 4096 measured 59–60%, 59–62%, and 63–66% less time respectively. MIR at size 64 varied by seed. In a separate paired run against the existing Go 1.27.4 executable, Atom AOT time for this workload fell from 389–403 times Go's to 132–144 times Go's.

Release and ASan/UBSan conformance passed with GCC 16.2.0. The embedding probe matched 866 observations in each execution mode for results, instruction counts, diagnostic locations, and heap behavior. Both builds performed all 240 pair allocations when a process limit was installed before or after bytecode planning, or when a per-VM budget was configured. The unmetered candidate reused those pairs. The baseline and candidate also emitted byte-identical AOT C for this probe.

The CLI gate changed by +0.1% overall. The longer retest measured +9.1% for VM scalar FFI, +5.6% for VM coroutine switching, and +8.3% for MIR entities. The candidate stays local. In the improved AOT returned-pair case, sampled user-space cycles included 19.4% in the VM dispatcher and 17.1% in frame setup. These costs remain after the repeated allocation has gone.

The standalone collector report, experimental patches, and verified portability limits are recorded upstream. [BDWGC issue #1019](https://github.com/bdwgc/bdwgc/issues/1019)
