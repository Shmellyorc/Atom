"""Render the shared code toolbar and open Atom source in the playground."""

from hashlib import sha256
from html import escape, unescape
import json
from pathlib import Path
import posixpath
import re
from urllib.parse import urlencode

PLAYGROUND = "playground/index.html"
CODE_BLOCK = re.compile(
    r'(?P<figure><figure class="(?:manual-example|code-sample|band-example)\b[^"]*">\s*)'
    r'<figcaption(?: class="code-toolbar")?>\s*(?P<caption>.*?)</figcaption>'
    r'(?P<block>\s*<pre\b[^>]*>\s*<code(?P<attributes>[^>]*)>(?P<code>.*?)</code>\s*</pre>\s*</figure>)',
    re.S,
)
EXCERPT_DISCLOSURE = re.compile(r'\s*<details class="example-source">\s*<summary>[^\n]*</summary>\s*')
CAPTION_LABEL = re.compile(r'(?:<span class="code-title">)?<span(?: class="code-label")?>([^<]+)</span>')
APPROVED = json.loads(Path(__file__).with_name("playground_examples.json").read_text(encoding="utf-8"))


def block_label(caption):
    caption = caption.strip()
    match = CAPTION_LABEL.match(caption)
    return match[1] if match else caption


def is_atom_block(match):
    label = block_label(match["caption"])
    return label == "Atom" or label.endswith(".atom") or 'data-language="atom"' in match["attributes"]


def add_code_toolbars(path, html):
    folder = posixpath.dirname(path) or "."
    target = posixpath.relpath(PLAYGROUND, folder)

    def replace(match):
        label = block_label(match["caption"])
        if label == "Output" or 'class="manual-example code-output"' in match["figure"]:
            return match["figure"] + f"<figcaption><span>{label}</span></figcaption>" + match["block"]

        atom = is_atom_block(match)
        if label == "Excerpt" and not atom:
            # Refresh older generated pages that have no language marker on excerpts.
            disclosure = EXCERPT_DISCLOSURE.match(html, match.end())
            full_source = CODE_BLOCK.match(html, disclosure.end()) if disclosure else None
            if full_source is None:
                raise ValueError(f"Expected full source after the excerpt in {path}")
            atom = is_atom_block(full_source)

        block = match["block"]
        run = ""
        note = ""
        if atom:
            if 'data-language="atom"' not in match["attributes"]:
                block = block.replace("<code", '<code data-language="atom"', 1)
            source = unescape(re.sub(r"<[^>]+>", "", match["code"]))
            href = escape(target + "#" + urlencode({"source": source}), quote=True)
            run = f'<a class="button code-action playground-example" href="{href}">Run in Playground</a>'
            digest = sha256(source.encode("utf-8")).hexdigest()
            if APPROVED.get(digest) == "":
                note = '<small class="code-note">No console output</small>'
        copy = '<button class="button code-action" type="button" data-copy-code hidden>Copy code</button>'
        toolbar = (f'<figcaption class="code-toolbar"><span class="code-title">'
                   f'<span class="code-label">{label}</span>{note}</span>'
                   f'<span class="code-actions">{run}{copy}</span></figcaption>')
        return match["figure"] + toolbar + block

    html = CODE_BLOCK.sub(replace, html)
    if 'class="code-toolbar"' in html:
        css = posixpath.relpath("assets/code-toolbar.css", folder)
        script = posixpath.relpath("assets/code-toolbar.js", folder)
        include = f'  <link rel="stylesheet" href="{css}">\n  <script src="{script}" defer></script>\n'
        if include not in html:
            html = html.replace("</head>", include + "</head>", 1)
    return html
