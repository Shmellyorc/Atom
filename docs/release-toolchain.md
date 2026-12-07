# Release toolchains and benchmark reproduction

The release workflow checks out the requested tag and verifies its commit before configuring the build. The toolchain lock records the compiler and linker selection for every package target. SDK archives include a `release-build.json` with the tag, commit, platform, architecture, tool versions, flags, enabled modules, checksums of the dependency recipes, and the Atom executable checksum. [Toolchain lock](../.github/scripts/release-toolchains.json) · [Release workflow](../.github/workflows/release-build.yml)

## Compiler and linker versions

| Target | Compiler | Linker and platform inputs |
| --- | --- | --- |
| Linux x86-64 and ARM64 | GCC 16.2.0 from the digest-pinned `gcc:16.2.0-trixie` image | GNU BFD ld 2.44 from the same image, with glibc 2.41 as the build sysroot. The package check enforces the existing glibc 2.38 symbol ceiling for the CLI and shared library. |
| Windows x86-64 and ARM64 | Clang 23.1.7 from the SHA-256-verified LLVM-MinGW `20261202` UCRT archive for each target | LLD 23.1.7 and the UCRT target headers and libraries from that archive. MSYS2 supplies the POSIX build utilities. |
| macOS x86-64 | Apple Clang 17.0.0, build `17000013`, from Xcode 16.4 build `16F6` | Apple ld 1167.5 and macOS SDK 15.5, with deployment target 15.0. |
| macOS ARM64 | Apple Clang 21.0.0, build `21000101`, from Xcode 26.5 build `17F42` | Apple ld 1267.0 and macOS SDK 26.5, with deployment target 26.0. |

The packager verifies the versions before building. A missing pinned Xcode, mismatched compiler, or mismatched linker fails the release job. Update the lock explicitly when upgrading a toolchain. The asset hashes cover the exact Linux image, Windows toolchain archives, and the CMake 4.3.4 and Ninja 1.13.2 binaries used on all targets. [GCC official images](https://hub.docker.com/_/gcc) · [LLVM-MinGW release](https://github.com/mstorsjo/llvm-mingw/releases/tag/20261202)

## Optimization and dependencies

Native SDKs use the CMake `Release` configuration with `-O3 -DNDEBUG`. Atom's C17, visibility, and section options are set in CMake. The Linux SDKs use MIR 1.0.0, with its existing optimization level 1. The Linux ARM64 build uses `-fsigned-char` for MIR. SQLite and the other bundled runtime modules are enabled in the release packages.

`atom build` compiles generated C using C17 and `-O2`. It requests `--gc-sections` on Linux and Windows, `-dead_strip` on macOS, and static compiler runtime linkage on Windows. Release conformance and native build checks use the selected compiler through `ATOM_CC`.

The bundled library versions and source hashes are defined in the release tag's CMake recipes. The build uses those sources, including BDWGC 8.2.12, libuv 1.53.0, libffi 3.8.2, OpenSSL 4.1.1, and curl 8.23.0 for Atom v0.3.1. The dependency inventory lists the rest of the versions. [Dependency inventory](dependencies.md) · [Dependency recipes](../cmake/Dependencies.cmake) · [Transport recipes](../cmake/Transport.cmake) · [libffi recipe](../cmake/Libffi.cmake)

## Benchmark a release SDK

Verify the downloaded archive against its published SHA-256 manifest and extract it. Run Linux release benchmarks on the target architecture in the image recorded in the SDK's `release-build.json`. The harness checks the SDK executable and uses the same C compiler, linker, and libc for AOT builds. Release benchmark runs use one BDWGC marker, matching the package validation setting. Go, Lua, and LuaJIT must be runnable in the image. Keep their versions and paths with the results.

```sh
sdk=build/official-sdk/Atom-vX.Y.Z-linux-x86_64
image=$(python3 -c 'import json, sys; print(json.load(open(sys.argv[1]))["toolchain"]["image"])' "$sdk/release-build.json")
docker run --rm --user "$(id -u):$(id -g)" -v "$PWD:/workspace" -w /workspace "$image" \
  python3 benchmarks/run.py --require-release-build \
    --atom "$sdk/bin/atom" --go build/peers/go/bin/go \
    --lua build/peers/lua --luajit build/peers/luajit \
    --output build/measurements-release
```

For archives published before `release-build.json` was introduced, record the archive hash and the observed SDK and AOT toolchains in the benchmark report. The legacy command in the local validation guide supports those archives. [Local validation guide](local-validation.md#benchmarks)
