# /// script
# requires-python = ">=3.10"
# dependencies = ["markdown-it-py==4.0.0", "pygments==2.19.2"]
# ///
"""Build the static Atom docs with uv run website/learn/render_manual.py."""

import argparse
import sys

sys.dont_write_bytecode = True

from build_docs import build, refresh_site_links

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--site-url", default="https://atom-lang.com", help="public base URL for search metadata")
parser.add_argument("--links-only", action="store_true", help="refresh navigation and playground links without rebuilding articles")
options = parser.parse_args()
if options.links_only:
    refresh_site_links()
else:
    build(options.site_url)
