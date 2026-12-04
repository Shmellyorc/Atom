#!/usr/bin/env python3
"""Build, test, and archive the SDK from a release tag checkout."""

import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tarfile
import zipfile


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


def main():
    tag = os.environ["ATOM_RELEASE_TAG"]
    commit = os.environ["ATOM_RELEASE_COMMIT"]
    platform = os.environ["ATOM_RELEASE_OS"]
    arch = os.environ["ATOM_RELEASE_ARCH"]
    compiler = shutil.which(os.environ["ATOM_RELEASE_CC"])
    git = os.environ.get("ATOM_RELEASE_GIT") or shutil.which("git")
    revision = os.environ["ATOM_RELEASE_CHECKOUT"]
    if not re.fullmatch(r"v\d+\.\d+\.\d+", tag) or not re.fullmatch(r"[0-9a-f]{40}", commit) or commit != revision:
        raise SystemExit(f"Release tag and checked-out commit do not match the requested release ({revision})")
    if compiler is None:
        raise SystemExit("Release C compiler is unavailable")
    if git is None:
        raise SystemExit("Git is unavailable for enumerating release sources")
    compiler = Path(compiler).as_posix()

    root = Path.cwd()
    sys.path.insert(0, str(root / "tests"))
    import run as suite

    build = root / "build-ci"
    work = build / "release-check"
    jit = "ON" if platform == "linux" else "OFF"
    subprocess.run(["cmake", "-S", str(root), "-B", str(build), "-G", "Ninja",
                    "-DCMAKE_BUILD_TYPE=Release", f"-DCMAKE_C_COMPILER={compiler}",
                    f"-DATOM_WITH_JIT={jit}", "-DATOM_WITH_SQLITE=ON"], check=True)
    subprocess.run(["cmake", "--build", str(build), "--parallel", "4"], check=True)
    subprocess.run([sys.executable, "tests/run.py", str(build), "--work", str(work), "--arch", arch], check=True)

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
    main()
