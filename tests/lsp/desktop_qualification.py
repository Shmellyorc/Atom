"""Run Atom extension tests against native VS Code and VSCodium installations."""

import os
from pathlib import Path
import shutil
from subprocess import Popen, run
import sys
from time import monotonic, sleep
from urllib.request import urlretrieve
from zipfile import ZipFile

ROOT = Path(__file__).resolve().parents[2]
WINDOWS = sys.platform == "win32"
CODIUM_VERSION = "1.143.17232"
CODE_VERSION = "1.147.0"


def launch_arguments(archive, folder, product):
    folder.mkdir()
    if WINDOWS:
        with ZipFile(archive) as files:
            files.extractall(folder)
        exe = next(folder.rglob("Code.exe" if product == "code" else "VSCodium.exe"))
        # Recent VS Code archives ship versioned resources alongside the launcher.
        relative = Path("resources/app/out/cli.js")
        cli = exe.parent / relative
        if not cli.is_file():
            paths = list(exe.parent.glob(f"*/{relative.as_posix()}"))
            assert len(paths) == 1, paths
            cli = paths[0]
    else:
        run(["ditto", "-x", "-k", archive, folder], check=True)
        app = next(folder.glob("*.app")) / "Contents"
        exe = next(path for path in (app / "MacOS").iterdir() if path.is_file() and os.access(path, os.X_OK))
        cli = app / "Resources/app/out/cli.js"
    assert cli.is_file(), cli
    return exe, cli


def verify(exe, cli, name, published, candidate, out, env, upgrade):
    profile = out / f"{name}-{'upgrade' if upgrade else 'fresh'}"
    work = profile / "workspace"
    work.mkdir(parents=True)
    common = ["--user-data-dir", str(profile / "profile"), "--extensions-dir", str(profile / "extensions")]
    node_env = dict(env, ELECTRON_RUN_AS_NODE="1")
    with (profile / "install.log").open("w", encoding="utf-8") as log:
        for vsix in (published, candidate) if upgrade else (candidate,):
            run([exe, cli, *common, "--install-extension", vsix, "--force"],
                env=node_env, stdout=log, stderr=log, check=True, timeout=90)

    extension = profile / "extensions/shmellyorc.atom-language-0.3.1"
    assert extension.is_dir(), extension
    test = ROOT / "tests/lsp/vscode.cjs"
    marker = work / "editor-tested"
    failure = work / "debug-test-failure.json"
    args = [exe, *common, "--disable-gpu", "--disable-workspace-trust", "--skip-welcome", work,
            f"--extensionDevelopmentPath={extension}", f"--extensionTestsPath={test}"]
    with (profile / "test.log").open("w", encoding="utf-8") as log, Popen(
            args, env=env, stdout=log, stderr=log) as process:
        deadline = monotonic() + 90
        try:
            while not (marker.is_file() or failure.is_file()) and monotonic() < deadline:
                if process.poll() not in (None, 0):
                    break
                sleep(0.25)
            if not marker.is_file():
                evidence = failure.read_text(encoding="utf-8") if failure.exists() else profile
                raise AssertionError(evidence)
        finally:
            if process.poll() is None:
                process.terminate()
    print(f"{name} {'upgrade' if upgrade else 'fresh'} passed on {sys.platform} with {marker.read_text()}", flush=True)


def main():
    sdk, out = (Path(arg).resolve() for arg in sys.argv[1:])
    out.mkdir()
    env = dict(os.environ)
    env.pop("ATOM_HOME", None)
    if WINDOWS:
        env["LOCALAPPDATA"] = str(out / "local-appdata")
        system = Path(os.environ["SystemRoot"])
        env["PATH"] = os.pathsep.join((str(system / "System32"), str(system)))
        install = Path(env["LOCALAPPDATA"]) / "Programs/Atom"
        code_platform, codium_platform = "win32-x64-archive", "win32-x64"
    else:
        env["PATH"] = "/usr/bin:/bin:/usr/sbin:/sbin"
        install = Path.home() / "Applications/Atom"
        code_platform, codium_platform = "darwin-arm64", "darwin-arm64"
    install.parent.mkdir(parents=True, exist_ok=True)
    shutil.copytree(sdk, install)
    published = out / "Atom-v0.3.0-vscode.vsix"
    urlretrieve("https://github.com/Shmellyorc/Atom/releases/download/v0.3.0/" + published.name, published)
    candidate = ROOT / "dist/Atom-v0.3.1-vscode.vsix"
    products = {
        "code": f"https://update.code.visualstudio.com/{CODE_VERSION}/{code_platform}/stable",
        "codium": ("https://github.com/VSCodium/vscodium/releases/download/"
                   f"{CODIUM_VERSION}/VSCodium-{codium_platform}-{CODIUM_VERSION}.zip"),
    }
    for name, url in products.items():
        archive = out / f"{name}.zip"
        urlretrieve(url, archive)
        exe, cli = launch_arguments(archive, out / name, name)
        for upgrade in (False, True):
            verify(exe, cli, name, published, candidate, out, env, upgrade)


if __name__ == "__main__":
    main()
