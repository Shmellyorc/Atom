# /// script
# requires-python = ">=3.10"
# dependencies = ["markdown-it-py==4.0.0", "pygments==2.19.2"]
# ///
"""Build the static Atom docs with uv run website/learn/render_manual.py."""

import sys

sys.dont_write_bytecode = True

from build_docs import build

build()
