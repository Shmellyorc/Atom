"""Build one static Reference page per Standard library function."""

from bisect import bisect_right
from dataclasses import dataclass
from html import escape
import re

from playground_links import add_code_toolbars


GENERATED = "<!-- Generated from docs/ATOM.md by render_manual.py. -->"
FUNCTION_HEADING = re.compile(
    r'<p><a id="(?P<anchor>[^"]+)"></a></p>\s*'
    r'<h4 id="(?P<heading>[^"]+)"><code>(?P<name>[^<]+)</code></h4>'
)
SECTION_BOUNDARY = re.compile(
    r'<p><a id="stdlib-[^"]+"></a></p>|<h3 id="standard-library-index">'
)


@dataclass(frozen=True)
class LibraryFunction:
    anchor: str
    heading: str
    name: str
    body: str

    @property
    def module(self):
        return self.name.split(".", 1)[0]

    @property
    def filename(self):
        return self.anchor + ".html"


def split_functions(library):
    """Leave module introductions and indexes intact and extract each entry."""
    headings = list(FUNCTION_HEADING.finditer(library))
    boundaries = sorted(
        [heading.start() for heading in headings]
        + [boundary.start() for boundary in SECTION_BOUNDARY.finditer(library)]
        + [len(library)]
    )
    index_chunks = []
    functions = []
    cursor = 0

    for heading in headings:
        end = boundaries[bisect_right(boundaries, heading.start())]
        index_chunks.append(library[cursor:heading.start()])
        functions.append(LibraryFunction(**heading.groupdict(), body=library[heading.end():end]))
        cursor = end

    index_chunks.append(library[cursor:])
    return "".join(index_chunks), functions


def route_fragments(fragment, routes):
    """Replace same-page links whose target lives on another page."""
    def replace(match):
        target = routes.get(match[1])
        return f'href="{escape(target, quote=True)}"' if target else match[0]

    return re.sub(r'href="#([^"]+)"', replace, fragment)


def up_one_level(html):
    return re.sub(r'href="(?!#|https?://)([^"]+)"', r'href="../\1"', html)


def write_function_pages(directory, functions, library_ids, manual_ids, masthead, footer):
    directory.mkdir(exist_ok=True)
    masthead = up_one_level(masthead)
    footer = up_one_level(footer)
    routes = {id: f"../../learn/manual.html#{id}" for id in manual_ids}
    routes.update({id: f"../standard-library.html#{id}" for id in library_ids})
    for function in functions:
        routes[function.anchor] = function.filename
        routes[function.heading] = function.filename

    modules = {}
    for function in functions:
        modules.setdefault(function.module, []).append(function)

    for function in functions:
        name = escape(function.name)
        module = escape(function.module)
        navigation = "\n".join(
            f'<a href="{item.filename}"'
            + (' aria-current="page"' if item == function else "")
            + f'><code>{escape(item.name)}</code></a>'
            for item in modules[function.module]
        )
        contents = route_fragments(function.body, routes)
        document = f'''<!doctype html>
<html lang="en">
<head>
  <meta charset="utf-8">
  <meta name="viewport" content="width=device-width, initial-scale=1">
  <meta name="theme-color" content="#fbecd4">
  <title>{name} | Atom Standard Library</title>
  <link rel="stylesheet" href="../../assets/site.css">
  <link rel="stylesheet" href="../../learn/manual.css">
  <script src="../../learn/manual.js" defer></script>
</head>
<body>
  {GENERATED}
  <a class="skip-link" href="#main">Skip to content</a>
{masthead}

  <div class="frame guide manual-guide">
    <aside class="chapter-rail">
      <p class="rail-title">Reference</p>
      <nav aria-label="{module} function list">
        <a href="../index.html">Reference index</a>
        <a href="../standard-library.html">Standard library</a>
        <a href="../standard-library.html#stdlib-{module}"><code>{module}</code> module</a>
{navigation}
      </nav>
    </aside>

    <main id="main" class="manual-content">
      <h1 class="function-title" id="{function.anchor}"><code>{name}</code></h1>
      <a id="{function.heading}"></a>
{contents}    </main>
  </div>

{footer}
</body>
</html>
'''
        path = f"reference/functions/{function.filename}"
        (directory / function.filename).write_text(add_code_toolbars(path, document), encoding="utf-8")

    filenames = {function.filename for function in functions}
    for page in directory.glob("*.html"):
        if page.name not in filenames and GENERATED in page.read_text(encoding="utf-8"):
            page.unlink()
