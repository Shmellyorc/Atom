#!/usr/bin/env python3
"""Build, test, and archive the SDK from an exact release candidate commit."""

import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import tarfile
import zipfile

from release_toolchain import LOCK, check_linux_abi, configure


def archive_sdk(sdk, asset, destination, windows):
    if windows:
        with zipfile.ZipFile(asset, "w", zipfile.ZIP_DEFLATED, compresslevel=6) as archive:
            for path in sorted(sdk.rglob("*")):
                if path.is_file():
                    archive.write(path, path.relative_to(sdk.parent))
        with zipfile.ZipFile(asset) as archive:
            archive.extractall(destination)
    else:
        with tarfile.open(asset, "w:gz", compresslevel=6) as archive:
            archive.add(sdk, arcname=sdk.name)
        with tarfile.open(asset) as archive:
            archive.extractall(destination, filter="data")


def package_release(tools):
    tag = os.environ["ATOM_RELEASE_TAG"]
    commit = os.environ["ATOM_RELEASE_COMMIT"]
    platform = os.environ["ATOM_RELEASE_OS"]
    arch = os.environ["ATOM_RELEASE_ARCH"]
    git = os.environ.get("ATOM_RELEASE_GIT") or shutil.which("git")
    revision = os.environ["ATOM_RELEASE_CHECKOUT"]
    if not re.fullmatch(r"v\d+\.\d+\.\d+", tag) or not re.fullmatch(r"[0-9a-f]{40}", commit) or commit != revision:
        raise SystemExit(f"Invalid release version or a mismatch in the requested release commit ({revision})")
    if git is None:
        raise SystemExit("Git is unavailable for enumerating release sources")
    if subprocess.check_output([git, "rev-parse", "HEAD"], text=True).strip() != commit:
        raise SystemExit("The working checkout does not match the requested commit")
    cmake, compiler_path, toolchain_options, toolchain = configure(platform, arch, tools)
    compiler = compiler_path.as_posix()

    root = Path.cwd()
    sys.path.insert(0, str(root / "tests"))
    import run as suite

    build = (root / "build-ci").resolve()
    work = build / "release-check"
    jit = "ON" if platform == "linux" else "OFF"
    features = {name: "ON" for name in ("ARCHIVE", "SQLITE", "JSON", "REGEX", "RANDOM", "UV", "FFI", "TLS", "HTTP")}
    features["JIT"] = jit
    subprocess.run([cmake, "-S", str(root), "-B", str(build), "-G", "Ninja", *toolchain_options,
                    "-DCMAKE_BUILD_TYPE=Release", f"-DCMAKE_C_FLAGS_RELEASE={LOCK['release_flags']}",
                    "-DATOM_BUILD_CLI=ON", "-DATOM_BUILD_SHARED=ON",
                    *(f"-DATOM_WITH_{name}={setting}" for name, setting in features.items())], check=True)
    subprocess.run([cmake, "--build", str(build), "--parallel", "4"], check=True)
    subprocess.run([sys.executable, "tests/run.py", str(build), "--work", str(work), "--arch", arch,
                    "--cc", compiler], check=True)

    name = f"Atom-{tag}-{platform}-{arch}"
    sdk = work / name
    (work / "sdk").rename(sdk)
    for filename in ("README.md", "CHANGELOG.md", "LICENSE"):
        shutil.copy2(root / filename, sdk)
    tracked = subprocess.check_output([git, "ls-files", "-z", "--", "docs", "examples", "editors"], cwd=root)
    for filename in tracked.decode("utf-8").split("\0"):
        if not filename:
            continue
        destination = sdk / filename
        destination.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(root / filename, destination)

    if platform == "linux":
        check_linux_abi(sdk)
    atom_path = sdk / "bin" / f"atom{suite.EXE}"
    dependency_recipes = ("cmake/Dependencies.cmake", "cmake/Libffi.cmake", "cmake/Transport.cmake")
    provenance = {
        "tag": tag, "commit": commit, "platform": platform, "arch": arch,
        "toolchain": toolchain, "c_flags_release": LOCK["release_flags"], "features": features,
        "aot_flags": ["-std=c17", "-O2", "-Wl,-dead_strip" if platform == "macos" else "-Wl,--gc-sections"],
        "dependency_recipes_sha256": {path: hashlib.sha256((root / path).read_bytes()).hexdigest()
                                       for path in dependency_recipes},
        "atom_sha256": hashlib.sha256(atom_path.read_bytes()).hexdigest(),
    }
    if platform == "windows":
        provenance["aot_flags"].append("-static")
    (sdk / "release-build.json").write_text(json.dumps(provenance, indent=2) + "\n", encoding="utf-8")

    dist = root.parent / "release-assets"
    dist.mkdir(exist_ok=True)
    windows = platform == "windows"
    extension = ".zip" if windows else ".tar.gz"
    asset = dist / (name + extension)
    extracted = work / "extracted"
    archive_sdk(sdk, asset, extracted, windows)

    package = extracted / name
    atom = package / "bin" / f"atom{suite.EXE}"
    atomc = atom.with_name(f"atomc{suite.EXE}")
    example = package / "examples" / "config.atom"
    standalone = dict(os.environ, PATH="", ATOM_CC=str(work / "unavailable-compiler"))
    assert suite.command(atom, "--version", env=standalone)[0] == f"Atom {tag[1:]}"
    if (root / "src" / "lsp" / "server.c").is_file():
        atomls = atom.with_name(f"atomls{suite.EXE}")
        assert suite.command(atomls, "--version", env=standalone)[0].startswith(f"atomls {tag[1:]} ")
        assert (package / "editors" / "vscode" / "package-lock.json").is_file()
        assert (package / "share" / "atom" / "editors" / "neovim" / "lsp" / "atomls.lua").is_file()
    output = suite.command(atom, "run", example, "--vm", env=standalone)[0]
    assert '"width": 1920' in output
    suite.command(atomc, example, "-o", work / "config.atomb", env=standalone)
    assert suite.command(atom, "run", work / "config.atomb", env=standalone)[0] == output
    smoke = work / "archive-check"
    smoke.mkdir()
    suite.packaging(atom, smoke, dict(os.environ, ATOM_CC=compiler))
    print(f"Verified {asset.name} from {commit}", flush=True)


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="atom-release-toolchain-") as tools:
        package_release(Path(tools))
