#!/usr/bin/env python3
"""Verify formatting of Atom's maintained C sources and headers."""

import argparse
from pathlib import Path
import re
import subprocess


FORMATTER_VERSION = "22.1.8"
SOURCE_DIRECTORIES = {"benchmarks", "cli", "examples", "include", "src", "tests"}
ROOT = Path(__file__).resolve().parents[2]


def maintained_sources():
    output = subprocess.check_output(
        ["git", "ls-files", "--cached", "--others", "--exclude-standard", "-z"],
        cwd=ROOT,
        text=True,
    )

    sources = []
    for name in sorted(set(output.strip("\0").split("\0"))):
        path = Path(name)
        if path.parts and path.parts[0] in SOURCE_DIRECTORIES and path.suffix in {".c", ".h"}:
            if (ROOT / path).is_file():
                sources.append(name)

    return sources


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--clang-format", default="clang-format", help="path to the clang-format executable")
    args = parser.parse_args()

    version = subprocess.check_output([args.clang_format, "--version"], text=True)
    match = re.search(r"\bversion ([\d.]+)", version)
    if not match or match.group(1) != FORMATTER_VERSION:
        parser.error(f"expected clang-format {FORMATTER_VERSION}, got {version.strip()}")

    subprocess.run(
        [args.clang_format, "--dry-run", "--Werror", *maintained_sources()],
        cwd=ROOT,
        check=True,
    )


if __name__ == "__main__":
    main()
