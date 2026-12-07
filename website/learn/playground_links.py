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
APPROVED = json.loads(Path(__file__).with_name("playground_examples.json").read_text(encoding="utf-8"))


def add_code_toolbars(path, html):
    folder = posixpath.dirname(path) or "."
    target = posixpath.relpath(PLAYGROUND, folder)

    def replace(match):
        caption = match["caption"].strip().removeprefix('<span class="code-title">')
        label_match = re.match(r'<span(?: class="code-label")?>([^<]+)</span>', caption)
        label = label_match[1] if label_match else caption
        if label == "Output" or 'class="manual-example code-output"' in match["figure"]:
            return match["figure"] + f"<figcaption><span>{label}</span></figcaption>" + match["block"]
        source = unescape(re.sub(r"<[^>]+>", "", match["code"]))
        atom = label == "Atom" or label.endswith(".atom") or 'data-language="atom"' in match["attributes"]
        run = ""
        note = ""
        digest = sha256(source.encode("utf-8")).hexdigest()
        if atom and digest in APPROVED:
            href = escape(target + "#" + urlencode({"source": source}), quote=True)
            run = f'<a class="button code-action playground-example" href="{href}">Run in Playground</a>'
            if APPROVED[digest] == "":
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
