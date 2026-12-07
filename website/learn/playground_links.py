"""Link complete, verified Atom programs to the playground."""

from hashlib import sha256
from html import escape, unescape
import json
from pathlib import Path
import posixpath
import re
from urllib.parse import urlencode

PLAYGROUND = "playground/index.html"
COPY_CODE = '<button type="button" data-copy-code hidden>Copy code</button>'
CODE_BLOCK = re.compile(
    r'(?P<caption><figure class="manual-example">\n<figcaption><span>(?P<label>[^<]+)</span>)'
    r'(?P<actions>[^\n]+)(?P<block></figcaption>\n<pre tabindex="0"><code>'
    r'(?P<code>.*?)</code></pre>\n</figure>)',
    re.S,
)
APPROVED = json.loads(Path(__file__).with_name("playground_examples.json").read_text(encoding="utf-8"))


def add_playground_links(path, text):
    target = posixpath.relpath(PLAYGROUND, posixpath.dirname(path) or ".")

    def replace(match):
        label = match["label"]
        if label != "Atom" and not label.endswith(".atom"):
            return match[0]
        source = unescape(re.sub(r"<[^>]+>", "", match["code"]))
        if sha256(source.encode("utf-8")).hexdigest() not in APPROVED:
            actions = COPY_CODE
        else:
            href = escape(target + "#" + urlencode({"source": source}), quote=True)
            link = f'<a class="playground-example" href="{href}">Open in Playground</a>'
            actions = f'<span class="example-actions">{link}{COPY_CODE}</span>'
        return match["caption"] + actions + match["block"]

    return CODE_BLOCK.sub(replace, text)
