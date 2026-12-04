"""Select and verify an exact native SDK release toolchain."""
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tarfile
import urllib.request
import zipfile

LOCK_PATH = Path(__file__).with_name("release-toolchains.json")
LOCK = json.loads(LOCK_PATH.read_text(encoding="utf-8"))


def checked(label, actual, expected):
    if actual != expected:
        raise SystemExit(f"{label}: expected {expected!r}, got {actual!r}")
    return actual


def command(*args, input=None, check=True):
    result = subprocess.run(args, input=input, text=True, check=check, stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT, timeout=30)
    return result.stdout.strip()


def archive(repo, tag, name, digest, tools):
    distro = tools / name
    if not distro.exists():
        request = urllib.request.Request(f"https://github.com/{repo}/releases/download/{tag}/{name}",
                                         headers={"User-Agent": "Atom-release-toolchain"})
        with urllib.request.urlopen(request, timeout=90) as source, distro.open("wb") as out:
            shutil.copyfileobj(source, out)
    with distro.open("rb") as data:
        checked(name + " SHA-256", hashlib.file_digest(data, "sha256").hexdigest(), digest)
    destination = tools / name.removesuffix(".zip").removesuffix(".tar.gz")
    if name.endswith(".zip"):
        with zipfile.ZipFile(distro) as source:
            source.extractall(destination)
    else:
        with tarfile.open(distro) as source:
            source.extractall(destination, filter="data")
    return destination


def one(root, name, parent=None):
    choices = [path for path in root.rglob(name) if path.is_file() and (parent is None or path.parent.name == parent)]
    if len(choices) != 1:
        raise SystemExit(f"Expected one {name} in {root}, found {len(choices)}")
    return choices[0]


def setup_build_tools(platform, arch, tools):
    suffix = ".exe" if platform == "windows" else ""
    cmake = LOCK["cmake"]
    name, digest = cmake["assets"][f"{platform}-{arch}"]
    cmake_path = one(archive("Kitware/CMake", "v" + cmake["version"],
                             f"cmake-{cmake['version']}-{name}", digest, tools), "cmake" + suffix, parent="bin")
    ninja = LOCK["ninja"]
    name, digest = ninja["assets"][f"{platform}-{arch}"]
    ninja_path = one(archive("ninja-build/ninja", "v" + ninja["version"],
                             "ninja-" + name, digest, tools), "ninja" + suffix)
    if platform != "windows":
        ninja_path.chmod(0o755)
    checked("CMake", command(cmake_path, "--version").splitlines()[0], "cmake version " + cmake["version"])
    checked("Ninja", command(ninja_path, "--version"), ninja["version"])
    os.environ["PATH"] = os.pathsep.join((str(cmake_path.parent), str(ninja_path.parent), os.environ["PATH"]))
    return cmake_path, ninja_path


def linux_toolchain(arch):
    linux = LOCK["linux"]
    compiler = Path(linux["compiler"])
    checked("GCC", command(compiler, "-dumpfullversion"), linux["compiler_version"])
    checked("image libc", command("getconf", "GNU_LIBC_VERSION"), linux["libc"])
    expected_target = "x86_64" if arch == "x86_64" else "aarch64"
    checked("GCC target architecture", command(compiler, "-dumpmachine").split("-", 1)[0], expected_target)
    linker_name = command(compiler, "-print-prog-name=ld")
    linker_path = shutil.which(linker_name)
    if not linker_path:
        raise SystemExit(f"GCC's selected linker {linker_name!r} is unavailable")
    linker = Path(linker_path).resolve()
    banner = command(linker, "-v").splitlines()[0]
    if not banner.startswith("GNU ld "):
        raise SystemExit(f"Expected GNU ld, got {banner!r}")
    checked("GNU ld", banner.split()[-1], linux["linker_version"])
    return compiler, linker, banner, ["-DCMAKE_LINKER_TYPE=BFD"], {"image": linux["image"], "libc": linux["libc"]}


def windows_toolchain(arch, tools):
    windows = LOCK["windows"]
    target_arch = "x86_64" if arch == "x86_64" else "aarch64"
    name = f"llvm-mingw-{windows['version']}-ucrt-{target_arch}.zip"
    path = archive("mstorsjo/llvm-mingw", windows["version"], name, windows["sha256"][arch], tools)
    compiler = one(path, f"{target_arch}-w64-mingw32-clang.exe")
    linker = one(path, "ld.lld.exe")
    compiler_banner = command(compiler, "--version").splitlines()[0]
    linker_banner = command(linker, "--version").splitlines()[0]
    checked("LLVM-MinGW Clang", compiler_banner.split()[2], windows["compiler_version"])
    checked("LLVM-MinGW LLD", linker_banner.split()[1], windows["linker_version"])
    checked("LLVM-MinGW target architecture", command(compiler, "-dumpmachine").split("-", 1)[0], target_arch)
    os.environ["PATH"] = str(compiler.parent) + os.pathsep + os.environ["PATH"]
    return compiler, linker, linker_banner, [], {"llvm_mingw": windows["version"], "crt": "UCRT"}


def xcode_toolchain(arch):
    mac = LOCK["macos"][arch]
    os.environ["DEVELOPER_DIR"] = f"/Applications/Xcode_{mac['xcode']}.app/Contents/Developer"
    checked("Xcode", command("/usr/bin/xcodebuild", "-version"),
            f"Xcode {mac['xcode']}\nBuild version {mac['xcode_build']}")
    compiler = Path(command("/usr/bin/xcrun", "--sdk", "macosx", "--find", "clang"))
    linker = Path(command("/usr/bin/xcrun", "--sdk", "macosx", "--find", "ld"))
    sdk_path = command("/usr/bin/xcrun", "--sdk", "macosx", "--show-sdk-path")
    checked("macOS SDK", command("/usr/bin/xcrun", "--sdk", "macosx", "--show-sdk-version"), mac["sdk"])
    compiler_banner = command(compiler, "--version").splitlines()[0]
    checked("Apple Clang", compiler_banner.split()[3], mac["compiler_version"])
    macros = command(compiler, "-dM", "-E", "-x", "c", "-", input="")
    match = re.search(r"^#define __apple_build_version__ (\d+)$", macros, re.MULTILINE)
    checked("Apple Clang build", match.group(1) if match else None, mac["compiler_build"])
    output = command(linker, "-v", check=False)
    match = re.search(r"PROJECT:ld-([\d.]+)", output)
    if not match:
        raise SystemExit(f"Could not identify the Xcode linker: {output}")
    version = match.group(1)
    components = (version + ".0").split(".")
    checked("Xcode linker", ".".join(components[:2]), mac["linker_version"])
    os.environ["SDKROOT"] = sdk_path
    flags = [f"-DCMAKE_OSX_SYSROOT={sdk_path}", f"-DCMAKE_OSX_DEPLOYMENT_TARGET={mac['deployment_target']}",
             f"-DCMAKE_OSX_ARCHITECTURES={arch}"]
    return compiler, linker, "Apple ld " + version, flags, {
        "xcode": mac["xcode"], "xcode_build": mac["xcode_build"], "sdk": mac["sdk"],
        "deployment_target": mac["deployment_target"],
    }


def configure(platform, arch, tools):
    for name in ("CC", "CFLAGS", "CPPFLAGS", "LDFLAGS", "CPATH", "C_INCLUDE_PATH", "LIBRARY_PATH",
                 "CMAKE_TOOLCHAIN_FILE", "SDKROOT", "MACOSX_DEPLOYMENT_TARGET"):
        os.environ.pop(name, None)
    tools.mkdir(parents=True, exist_ok=True)
    if platform == "linux":
        compiler, linker, banner, flags, provider = linux_toolchain(arch)
    elif platform == "windows":
        compiler, linker, banner, flags, provider = windows_toolchain(arch, tools)
    elif platform == "macos":
        compiler, linker, banner, flags, provider = xcode_toolchain(arch)
    else:
        raise SystemExit(f"Unsupported release platform {platform!r}")
    cmake, ninja = setup_build_tools(platform, arch, tools)
    compiler_banner = command(compiler, "--version").splitlines()[0]
    metadata = {"compiler": compiler_banner, "linker": banner, "compiler_executable": compiler.name,
                "cmake": LOCK["cmake"]["version"], "ninja": LOCK["ninja"]["version"], **provider}
    print(json.dumps(metadata, sort_keys=True), flush=True)
    options = [f"-DCMAKE_C_COMPILER={compiler.as_posix()}", f"-DCMAKE_LINKER={linker.as_posix()}",
               f"-DCMAKE_MAKE_PROGRAM={ninja.as_posix()}", *flags]
    return cmake, compiler, options, metadata


def check_linux_abi(sdk):
    limit = LOCK["linux"]["glibc_abi_max"]
    ceiling = tuple(map(int, limit.split(".")))
    for binary in [*sorted((sdk / "bin").glob("atom*")), *sorted((sdk / "lib").glob("libatom.so.*"))]:
        matches = re.findall(r"\bGLIBC_(\d+)\.(\d+)(?:\.\d+)?\b", command("readelf", "--version-info", binary))
        if not matches or max(tuple(map(int, version)) for version in matches) > ceiling:
            raise SystemExit(f"{binary.name} requires a glibc ABI newer than {limit}: {sorted(set(matches))}")


if __name__ == "__main__":
    checked("release toolchain query", sys.argv[1:], ["--linux-image"])
    print(LOCK["linux"]["image"])
