"""Render the shared code toolbar and link verified Atom programs to the playground."""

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
ACTION = re.compile(r'<a class="[^"]*\bplayground-example\b[^"]*" href="([^"]+)"')
TAGS = re.compile(r"<[^>]+>")
APPROVED = json.loads(Path(__file__).with_name("playground_examples.json").read_text(encoding="utf-8"))


def block_label(block):
    caption = block["caption"].strip()
    match = CAPTION_LABEL.match(caption)
    return match[1] if match else caption


def is_atom(block):
    label = block_label(block)
    return label == "Atom" or label.endswith(".atom") or 'data-language="atom"' in block["attributes"]


def atom_context(html, block):
    if block_label(block) == "Excerpt":
        disclosure = EXCERPT_DISCLOSURE.match(html, block.end())
        full_source = CODE_BLOCK.match(html, disclosure.end()) if disclosure else None
        if full_source is None:
            raise ValueError("Expected the full source immediately after an excerpt")
        return full_source if is_atom(full_source) else None
    return block if is_atom(block) else None


def code_text(block):
    return unescape(TAGS.sub("", block["code"]))


def qualification_key(source, context):
    text = source if context is None else source + "\x00" + context
    return sha256(text.encode("utf-8")).hexdigest()


def article_inventory(path):
    html = Path(path).read_text(encoding="utf-8")
    blocks = []
    for block in CODE_BLOCK.finditer(html):
        context = atom_context(html, block)
        if context is None:
            continue
        blocks.append({
            "label": block_label(block),
            "source": code_text(block),
            "context": code_text(context) if context is not block else None,
            "links": ACTION.findall(block["caption"]),
        })
    return {"path": path, "blocks": blocks, "linkCount": len(ACTION.findall(html))}


def add_code_toolbars(path, html):
    folder = posixpath.dirname(path) or "."
    target = posixpath.relpath(PLAYGROUND, folder)

    def replace(match):
        label = block_label(match)
        if label == "Output" or 'class="manual-example code-output"' in match["figure"]:
            return match["figure"] + f"<figcaption><span>{label}</span></figcaption>" + match["block"]
        context = atom_context(html, match)
        run = ""
        note = ""
        if context is not None:
            source = code_text(match)
            key = qualification_key(source, code_text(context) if context is not match else None)
            if key in APPROVED:
                href = escape(target + "#" + urlencode({"source": source}), quote=True)
                run = f'<a class="button code-action playground-example" href="{href}">Run in Playground</a>'
                if APPROVED[key] == "":
                    note = '<small class="code-note">No console output</small>'
        copy = '<button class="button code-action" type="button" data-copy-code hidden>Copy code</button>'
        toolbar = (f'<figcaption class="code-toolbar"><span class="code-title">'
                   f'<span class="code-label">{label}</span>{note}</span>'
                   f'<span class="code-actions">{run}{copy}</span></figcaption>')
        return match["figure"] + toolbar + match["block"]

    html = CODE_BLOCK.sub(replace, html)
    if 'class="code-toolbar"' in html:
        css = posixpath.relpath("assets/code-toolbar.css", folder)
        script = posixpath.relpath("assets/code-toolbar.js", folder)
        include = f'  <link rel="stylesheet" href="{css}">\n  <script src="{script}" defer></script>\n'
        if include not in html:
            html = html.replace("</head>", include + "</head>", 1)
    return html


if __name__ == "__main__":
    import sys

    print(json.dumps([article_inventory(path) for path in sys.argv[1:]]))
