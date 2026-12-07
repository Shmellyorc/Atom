"""Render the authoritative Bible and editorial examples into linked static articles."""

from collections import Counter, defaultdict
from dataclasses import dataclass, field
from html import escape, unescape
import json
import posixpath
from pathlib import Path
import re

from markdown_it import MarkdownIt

from lessons import LESSONS, LIBRARY_LESSONS, TOPICS
from manual_examples import highlight_source, prepare_examples, render_example
from playground_links import PLAYGROUND, add_code_toolbars
from seo import add_search_metadata
from topics import MODULE_EXAMPLES, MODULE_PURPOSE, MODULE_SETUP, NOTES, OVERVIEWS

SITE = Path(__file__).resolve().parents[1]
BIBLE = SITE.parent / "docs" / "ATOM.md"
MARKER = "<!-- Generated from docs/ATOM.md by render_manual.py. -->"
MARKDOWN = MarkdownIt("commonmark", {"html": True}).enable("table")
MARKDOWN.renderer.rules["fence"] = render_example
MARKDOWN.renderer.rules["table_open"] = lambda *_: '<div class="manual-table" tabindex="0"><table>\n'
MARKDOWN.renderer.rules["table_close"] = lambda *_: "</table></div>\n"
HEADING = re.compile(r'(?:(?:<p>)?<a id="([^"]+)"></a>(?:</p>)?\s*)?<h([1-4]) id="([^"]+)">(.*?)</h\2>', re.S)
ID = re.compile(r'<[a-z][^<>]* id="([^"]+)"')
LINK = re.compile(r'href="([^"]+)"')
TAG = re.compile(r"<[^>]+>")
MASTHEAD = re.compile(r'<header class="masthead\b[^"]*">.*?</header>', re.S)


@dataclass
class Part:
    id: str
    level: int
    title: str
    html: str
    content: str
    alias: str | None


@dataclass
class Page:
    path: str
    title: str
    group: str
    body: str = ""
    anchor: str = ""
    aliases: list = field(default_factory=list)
    related: tuple = ()
    keywords: tuple = ()
    old_fragment: str = ""


def slug(text):
    return re.sub(r"[^\w -]", "", text.lower()).replace(" ", "-")


def plain(html):
    return " ".join(unescape(TAG.sub("", html)).split())


def render(markdown):
    tokens = MARKDOWN.parse(markdown)
    used = set(re.findall(r'<a id="([^"]+)"></a>', markdown))
    counter = Counter()

    def unique(title):
        base = slug(title)
        value = base
        while value in used:
            counter[base] += 1
            value = f"{base}-{counter[base]}"
        used.add(value)
        return value

    current = ""
    for index, token in enumerate(tokens):
        if token.type == "heading_open":
            current = "".join(
                child.content for child in tokens[index + 1].children
                if child.type in {"text", "code_inline"}
            )
            token.attrSet("id", unique(current))
    prepare_examples(tokens)
    current = ""
    application = False
    for index, token in enumerate(tokens):
        if token.type == "heading_open":
            current = plain(tokens[index + 1].content)
            if token.tag == "h2":
                application = current == "Complete application examples"
        if token.type == "fence" and not application:
            token.meta["show_full_example"] = True
        if "walkthrough" in token.meta:
            _, title, _ = token.meta["walkthrough"]
            if current == title:
                token.meta["titled_by_heading"] = True
            else:
                token.meta["example_anchor"] = unique(title)
    return MARKDOWN.renderer.render(tokens, MARKDOWN.options, {})


def split_parts():
    html = render(BIBLE.read_text(encoding="utf-8"))
    matches = list(HEADING.finditer(html))
    parts = {}
    for index, match in enumerate(matches):
        alias, level, id, title = match.groups()
        end = matches[index + 1].start() if index + 1 < len(matches) else len(html)
        parts[id] = Part(id, int(level), plain(title), html[match.start():end], html[match.end():end], alias)
    return parts


def relative(source, target):
    path, marker, fragment = target.partition("#")
    if path == source and marker:
        return "#" + fragment
    return posixpath.relpath(path, posixpath.dirname(source) or ".") + marker + fragment


def anchor(source, target, label, current=False):
    active = ' aria-current="page"' if current else ""
    return f'<a{active} href="{escape(relative(source, target), quote=True)}">{escape(label)}</a>'


def link_list(source, entries, css="doc-links"):
    return f'<ul class="{css}">' + "".join(
        f"<li>{anchor(source, target, label)}</li>" for label, target in entries
    ) + "</ul>"


def favicon(source):
    href = relative(source, "assets/favicon.png")
    return f'<link rel="icon" type="image/png" sizes="32x32" href="{href}">'


def is_example_page(source):
    return source.startswith(("examples/", "manual/examples/"))


def masthead(source):
    links = [
        ("Home", "index.html"),
        ("Why Atom?", "why/index.html"),
        ("Examples", EXAMPLES),
        ("Manual", "learn/index.html"),
        ("Standard Library", "reference/standard-library.html"),
        ("Playground", PLAYGROUND),
    ]
    route = source.split("/", 1)[0]
    active = {
        "why": "Why Atom?", "learn": "Manual", "manual": "Manual",
        "reference": "Standard Library", "playground": "Playground",
    }.get(route)
    if source == "index.html":
        active = "Home"
    if is_example_page(source):
        active = "Examples"
    nav = "".join(anchor(source, path, label, active == label) for label, path in links)
    install = relative(source, "install/index.html")
    installed = ' aria-current="page"' if route in {"install", "download"} else ""
    return f'''<header class="masthead frame">
  <a class="wordmark" href="{relative(source, 'index.html')}" aria-label="Atom home"><span class="mark" aria-hidden="true"></span>Atom</a>
  <nav class="primary-nav" aria-label="Main navigation">{nav}
    <a href="https://github.com/Shmellyorc/Atom">Source</a>
    <a class="button nav-install" href="{install}"{installed}>Install</a>
  </nav>
</header>'''


def footer(source):
    release_link = '' if is_example_page(source) else '\n    <a href="https://github.com/Shmellyorc/Atom/releases">Releases</a>'
    return f'''<footer class="site-footer frame">
  <a class="footer-name" href="{relative(source, 'index.html')}">Atom</a>
  <nav aria-label="Footer">{anchor(source, MANUAL, 'Manual')}{anchor(source, LIBRARY, 'Standard Library')}{anchor(source, 'install/index.html', 'Install')}{release_link}
  </nav>
</footer>'''


MANUAL = "learn/index.html"
LIBRARY = "reference/standard-library.html"
EXAMPLES = "examples/index.html"
LOG_COUNT = "examples/log-count.html"
SEARCH = "reference/search.html"
MARKER = "<!-- Generated by the Atom documentation builder. -->"

# Explicit group order. Keeping article membership here makes navigation changes
# independent of the technical text and gives every original topic a stable URL.
GROUPS = {
    "Getting started": ["start-here", "install-the-toolchain", "run-your-first-program", "choose-an-execution-mode"],
    "Language basics": ["language-syntax", "source-and-blocks", "bindings", "scope-and-assignment", "constants-and-reassignment"],
    "Data types": ["values-and-strings", "numbers-and-truthiness", "characters-and-string-literals", "interpolation-and-unicode", "built-in-type-descriptor-table"],
    "Collections": ["collections", "arrays-dictionaries-and-hybrid-tables", "indexing-slicing-and-iteration", "spreading-and-destructuring", "rest-bindings-and-missing-entries"],
    "Operators": ["operators", "operator-precedence", "arithmetic-and-bitwise-operations", "comparison-and-ranges", "short-circuiting-and-null-access", "evaluation-rules"],
    "Control flow": ["branches-and-loops", "loop-evaluation"],
    "Functions": ["functions-receivers-and-control-flow", "function-signatures", "arguments-and-return-values", "closures-and-captured-bindings", "methods-and-receivers", "a-counter-that-remembers-its-value"],
    "Core functions": ["core-functions", "get", "set", "add", "remove", "find", "count", "copy", "clear", "create", "convert", "type", "read", "write", "print", "assert"],
    "Packed data": ["type-descriptors-and-packed-data"],
    "Error handling": ["exceptions"],
    "Modules": ["modules-and-projects"],
    "Memory management": ["garbage-collection-and-native-ownership"],
    "Concurrency": ["coroutines-and-workers"],
    "Native interoperability": ["foreign-function-interface", "describe-the-c-abi", "ownership-and-call-boundaries", "native-extension-modules"],
    "Embedding": ["embedding-atom", "managed-allocation-limits", "configuration-and-abi-types", "public-embedding-functions", "native-companion-headers"],
    "Toolchain": ["compilation-and-distribution", "cli-command-reference", "embedded-assets", "repl-formatting-and-profiling"],
    "Editor support": ["editor-and-development-tooling", "atomls", "vs-code-and-vscodium", "neovim-and-vim", "diagnostics-and-debugging"],
    "Troubleshooting and lookup": ["common-runtime-errors", "common-programming-mistakes", "performance-guide", "platform-specific-differences-and-known-limitations", "glossary", "appendices", "complete-keyword-table", "complete-operator-table", "core-function-index"],
}

GROUP_EXTRA = {
    "Data types": [("Null", "numbers-and-truthiness", "null"), ("Booleans", "numbers-and-truthiness", "booleans"),
                   ("Integers", "numbers-and-truthiness", "integers"), ("Floating-point numbers", "numbers-and-truthiness", "floating-point-numbers")],
    "Language basics": [("Comments", "source-and-blocks", "comments"), ("Indentation", "source-and-blocks", "indentation")],
    "Collections": [("Arrays", "arrays-dictionaries-and-hybrid-tables", "arrays"),
                    ("Dictionaries", "arrays-dictionaries-and-hybrid-tables", "dictionaries"),
                    ("Hybrid collections", "arrays-dictionaries-and-hybrid-tables", "hybrid-collections"),
                    ("Indexing", "indexing-slicing-and-iteration", "indexing"),
                    ("Slicing", "indexing-slicing-and-iteration", "slicing"),
                    ("Iteration", "indexing-slicing-and-iteration", "iteration")],
    "Control flow": [("If and else", "branches-and-loops", "if-and-else"), ("While loops", "branches-and-loops", "while-loops"),
                     ("For loops", "branches-and-loops", "for-loops"), ("Break and continue", "branches-and-loops", "break-and-continue")],
    "Functions": [("Named functions", "function-signatures", "named-functions"), ("Anonymous functions", "function-signatures", "anonymous-functions"),
                  ("Parameters and defaults", "arguments-and-return-values", "parameters-and-defaults"),
                  ("Variadic arguments", "arguments-and-return-values", "variadic-arguments")],
    "Packed data": [("Packed arrays and buffers", "type-descriptors-and-packed-data", "packed-arrays-and-binary-buffers"),
                    ("Layouts and records", "type-descriptors-and-packed-data", "layouts-and-packed-records"),
                    ("Alignment and views", "type-descriptors-and-packed-data", "alignment-and-memory-views")],
    "Error handling": [("Try and catch", "exceptions", "try-and-catch"), ("Throw", "exceptions", "throw"), ("Finally", "exceptions", "finally-and-resource-cleanup")],
    "Modules": [("Imports and exports", "modules-and-projects", "imports-and-exports"),
                ("Resolution and project configuration", "modules-and-projects", "module-resolution-and-project-configuration")],
    "Memory management": [("Garbage collection and weak references", "garbage-collection-and-native-ownership", "garbage-collection-and-weak-references"),
                          ("Heap limits and native ownership", "garbage-collection-and-native-ownership", "heap-limits-and-native-ownership")],
    "Concurrency": [("Coroutines", "coroutines-and-workers", "coroutines"), ("Workers and channels", "coroutines-and-workers", "workers-and-channels"),
                    ("Timers and background I/O", "coroutines-and-workers", "timers-and-background-io"),
                    ("Cancellation", "coroutines-and-workers", "cancellation")],
    "Native interoperability": [("Loading and binding", "describe-the-c-abi", "loading-and-binding-functions"),
                                 ("Native types and structures", "describe-the-c-abi", "native-types-and-structures"),
                                 ("Pointers, callbacks, and variadics", "describe-the-c-abi", "pointers-callbacks-and-variadics")],
}

NAMES = {
    "characters-and-string-literals": ("characters", "Characters"),
    "interpolation-and-unicode": ("strings", "Strings"),
    "arrays-dictionaries-and-hybrid-tables": ("collection-types", "Arrays, dictionaries, and hybrid tables"),
    "scope-and-assignment": ("scope", "Variables and scope"),
    "closures-and-captured-bindings": ("closures", "Closures"),
    "constants-and-reassignment": ("constants", "Constants and reassignment"),
}


def shorten_article(html):
    """Keep the Bible's content, with reference labels as real subsections."""
    description = re.search(r'<p><strong>Description</strong></p>\s*<p>(.*?)</p>', html, re.S)
    if description:
        html = html[:description.start()] + html[description.end():]
        html = f'<p class="doc-lead">{description[1]}</p>\n' + html
    return re.sub(
        r'<p><strong>(Signature|Parameters|Returns|Behavior|Errors|Example)</strong></p>',
        lambda match: f'<h2 id="{match[1].lower()}">{match[1]}</h2>',
        html,
    )


def part_page(part, group, title, path, overview_titles):
    prefix = NOTES.get(part.id, "")
    intro = render(prefix) if prefix else ""
    if part.id in OVERVIEWS:
        description, destinations = OVERVIEWS[part.id]
        intro += f'<p class="doc-lead">{escape(description)}</p><ul class="doc-links">'
        intro += "".join(f'<li><a href="#{id}">{escape(overview_titles[id])}</a></li>' for id in destinations)
        intro += "</ul>"
    body = shorten_article(part.content) if group == "Core functions" and part.level == 4 else part.content
    if part.id == "hello-world":
        intro += render("Save this as 'hello.atom' and run 'atom run hello.atom'.\n\n~~~atom\nprint('Hello, world!')\n~~~\n\n**Output**\n\n~~~text\nHello, world!\n~~~\n")
    return Page(path, title, group, intro + body, part.id, [part.alias] if part.alias else [])


def render_lessons(examples):
    return render("\n".join(example.markdown() for example in examples))


def add_learning_articles(pages, entries):
    original = {page.anchor: page.path for page in pages.values()}
    topics = {topic.path: f"manual/{topic.path}.html" for topic in TOPICS}

    for page in pages.values():
        examples = LESSONS.get(page.anchor, ())
        if examples:
            page.body = render_lessons(examples) + page.body
        if page.path.startswith("reference/functions/"):
            examples = LIBRARY_LESSONS.get(page.title.removesuffix("()"), ())
            if examples:
                page.body += render_lessons(examples)

    by_group = defaultdict(list)
    for topic in TOPICS:
        path = topics[topic.path]
        assert path not in pages, path
        related = tuple(topics.get(id, original.get(id)) for id in topic.related)
        assert all(related), topic.path
        body = render(topic.introduction + "\n\n" + "\n".join(example.markdown() for example in topic.examples))
        pages[path] = Page(path, topic.title, topic.group, body, f"topic-{topic.path}", related=related)
        by_group[topic.group].append((topic.title, path))

    # Keep older specification pages reachable, and give the sidebar direct
    # links to the learning articles rather than duplicate grouped entries.
    covered = {
        "Data types": {"numbers-and-truthiness"},
        "Collections": {"arrays-dictionaries-and-hybrid-tables", "indexing-slicing-and-iteration", "spreading-and-destructuring"},
        "Operators": {"arithmetic-and-bitwise-operations", "comparison-and-ranges", "short-circuiting-and-null-access"},
    }
    whole = {"Collections", "Control flow"}
    for group, new_items in by_group.items():
        overview = entries[group][0]
        more = [
            (label, target) for label, target in entries[group][1:]
            if "#" not in target and Path(target).stem not in covered.get(group, ()) and group not in whole
        ]
        entries[group] = [overview, *new_items, *more]
        pages[overview[1]].body += '<h2 id="learn-topics">Learn each topic</h2>' + link_list(overview[1], new_items)


def build_pages(parts):
    pages = {}
    entries = defaultdict(list)
    used = {"contents"}
    overview_titles = {id: NAMES.get(id, (id, part.title))[1] for id, part in parts.items()}
    front = parts["atom-language-bible"].content
    used.add("atom-language-bible")
    pages[MANUAL] = Page(MANUAL, "Atom Manual", "", front, "manual-overview", ["atom-language-bible", "contents", "main"])
    for group, ids in GROUPS.items():
        for id in ids:
            part = parts[id]
            pathname, title = NAMES.get(id, (id, part.title))
            if group == "Core functions" and part.level == 4:
                pathname, title = f"core-{id}", f"{part.title}()"
            path = f"manual/{pathname}.html"
            pages[path] = part_page(part, group, title, path, overview_titles)
            entries[group].append((title, path))
            used.add(id)
        if group == "Core functions":
            overview = "manual/core-functions.html"
            for label, target in entries[group]:
                if target != overview:
                    pages[target].related = (overview, "manual/collections.html", "manual/type-descriptors-and-packed-data.html")
        for label, id, fragment in GROUP_EXTRA.get(group, []):
            pathname = NAMES.get(id, (id, ""))[0]
            entries[group].append((label, f"manual/{pathname}.html#{fragment}"))

    for id, functions in {
        "collections-and-indexing": ("get", "set", "add", "remove", "find", "count", "copy", "clear"),
        "types-and-storage": ("create", "convert", "type"),
        "io-and-checks": ("read", "write", "print", "assert"),
    }.items():
        part = parts[id]
        pages["manual/core-functions.html"].body += part.html + link_list(
            "manual/core-functions.html", [(name + "()", f"manual/core-{name}.html") for name in functions]
        )
        used.add(id)

    example_keys = list(parts)
    first, end = example_keys.index("complete-application-examples"), example_keys.index("appendices")
    for id in example_keys[first:end]:
        part = parts[id]
        path = f"manual/examples/{id}.html"
        pages[path] = part_page(part, "Examples", part.title, path, overview_titles)
        entries["Examples"].append((part.title, path))
        used.add(id)

    part = parts["standard-library"]
    pages[LIBRARY] = Page(LIBRARY, "Standard Library", "", part.content, "standard-library")
    used.add("standard-library")
    library_entries = defaultdict(list)
    first, end = example_keys.index("standard-library") + 1, example_keys.index("foreign-function-interface")
    for id in example_keys[first:end]:
        part = parts[id]
        if part.level == 3:
            module = part.title
            label = module + " module"
            path = f"reference/modules/{module}.html"
            header = f"{MODULE_PURPOSE[module]}\n\nImport it with 'use {module}'.\n"
            if module in MODULE_EXAMPLES:
                line, output = MODULE_EXAMPLES[module]
                setup = MODULE_SETUP.get(module, "")
                header += f"\n{setup}\n\n~~~atom\nuse {module}\n{line}\n~~~\n\n~~~text\n{output}\n~~~\n"
            page = part_page(part, module, label, path, overview_titles)
            page.body = render(header) + page.body
            pages[path] = page
            library_entries[module].append(("Overview", path))
        else:
            assert part.alias and part.title.startswith(module + "."), id
            path = f"reference/functions/{part.alias}.html"
            pages[path] = Page(path, part.title + "()", module, shorten_article(part.content),
                               part.alias, [id], related=(f"reference/modules/{module}.html",))
            library_entries[module].append((part.title.split(".", 1)[1] + "()", path))
        used.add(id)

    for id, filename in [("standard-library-index", "function-index"), ("standard-library-constant-index", "constants")]:
        part = parts[id]
        path = f"reference/{filename}.html"
        pages[path] = part_page(part, "Library lookup", part.title, path, overview_titles)
        library_entries["Library lookup"].append((part.title, path))
        used.add(id)

    remaining = [(id, part.title) for id, part in parts.items() if id not in used]
    if remaining:
        raise ValueError(f"Unassigned documentation headings: {remaining}")
    lookup = entries.pop("Troubleshooting and lookup")
    entries["Troubleshooting and lookup"] = lookup
    return pages, entries, library_entries


def add_examples(pages, entries):
    featured = [
        ("command-line-calculator", "Read arguments and do the math."),
        ("dictionary-based-inventory", "Keep track of items with a dictionary."),
        ("packed-particle-simulation", "Update a buffer of particles in place."),
    ]
    rows = []
    for slug, description in featured:
        path = f"manual/examples/{slug}.html"
        rows.append(f'<li>{anchor(EXAMPLES, path, pages[path].title)}<p>{escape(description)}</p></li>')
    listing = render('''Small programs you can run, change, and build.

[Try Atom in your browser](../playground/).

## Count log messages

See how many warnings and errors are in a log file. Run the script, then build it into an executable you can share.
''')
    listing += f'<p>{anchor(EXAMPLES, LOG_COUNT, "Read the full example")}</p>'
    listing += '<h2 id="more-examples">More examples</h2><ul class="doc-links">' + "".join(rows) + "</ul>"
    pages[EXAMPLES] = Page(EXAMPLES, "Examples", "", listing, "examples-overview")
    source = (SITE / "learn/log-count.md").read_text(encoding="utf-8")
    pages[LOG_COUNT] = Page(LOG_COUNT, "Count log messages", "Examples", render(source), "count-log-messages")

    ordered = [LOG_COUNT, *(f"manual/examples/{slug}.html" for slug, _ in featured)]
    previous_index = "manual/examples/complete-application-examples.html"
    others = [path for _, path in entries["Examples"] if path not in ordered and path != previous_index]
    items = [(pages[path].title, path) for path in ordered + others]
    entries["Examples"] = [("Examples", EXAMPLES), *items]
    pages[previous_index].body += link_list(previous_index, items)


def sidebar(page, entries, root, label):
    source = page.path
    if root == EXAMPLES:
        scopes = anchor(source, EXAMPLES, "Examples")
    else:
        scopes = anchor(source, MANUAL, "Manual", root == MANUAL) + anchor(source, LIBRARY, "Standard Library", root == LIBRARY)
    nav = [f'<a class="doc-overview" href="{relative(source, root)}"' + (' aria-current="page"' if source == root else "") + '>Overview</a>']
    if root == EXAMPLES:
        nav.append('<ul>' + "".join(
            f'<li>{anchor(source, path, title, path == source)}</li>'
            for title, path in entries["Examples"][1:]
        ) + '</ul>')
        entries = {}
    for group, items in entries.items():
        _, overview = items[0]
        category = anchor(source, overview, group, overview == source)
        children = [(title, path) for title, path in items if path != overview]
        if not children:
            nav.append(f'<div class="doc-nav-category">{category}</div>')
            continue
        opened = " open" if group == page.group else ""
        branch = [
            f'<details data-nav-group="{escape(group, quote=True)}"{opened}><summary>{category}</summary><ul>'
        ]
        for title, path in children:
            branch.append(f'<li>{anchor(source, path, title, path == source)}</li>')
        branch.append("</ul></details>")
        nav.append("".join(branch))
    return f'''<aside class="doc-sidebar" id="doc-sidebar">
  <div class="doc-scopes">{scopes}</div>
  <form class="doc-search-form" action="{relative(source, SEARCH)}" role="search">
    <label class="sr-only" for="docs-query">Search documentation</label>
    <input id="docs-query" type="search" name="q" placeholder="Search docs" required>
    <button type="submit">Search</button>
  </form>
  <nav data-doc-tree="{label}" aria-label="{label} navigation">{"".join(nav)}</nav>
</aside>'''


def rewrite_body(page, routes):
    def replace(match):
        href = unescape(match[1])
        if not href.startswith("#"):
            return match[0]
        target = routes.get(href[1:])
        if not target:
            raise ValueError(f"{page.path}: unknown anchor {href}")
        return f'href="{escape(relative(page.path, target), quote=True)}"'
    return LINK.sub(replace, page.body)


def article_headings(html):
    return [
        (match[2], plain(match[3]))
        for match in re.finditer(r'<h([2-4]) id="([^"]+)">(.*?)</h\1>', html, re.S)
    ]


def render_page(page, pages, all_groups, library_groups, routes):
    source = page.path
    library = source.startswith("reference/")
    examples = is_example_page(source)
    if examples:
        root, area = EXAMPLES, "Examples"
    elif library:
        root, area = LIBRARY, "Standard Library"
    else:
        root, area = MANUAL, "Manual"
    current_groups = library_groups if library else all_groups
    index = relative(source, "assets/docs-index.json")
    ancestors = [anchor(source, "index.html", "Home"), anchor(source, root, area)]
    if page.group:
        group_target = current_groups[page.group][0][1]
        if group_target not in {source, root}:
            ancestors.append(anchor(source, group_target, page.group))
    if source != root:
        ancestors.append(f'<span aria-current="page">{escape(page.title)}</span>')
    alias_anchors = "".join(f'<a id="{escape(item, quote=True)}"></a>' for item in page.aliases if item and item != "main")
    headings = article_headings(page.body)
    contents = ""
    if len(headings) > 1 and source != EXAMPLES:
        contents = '<nav class="article-contents" aria-label="On this page"><details><summary>On this page</summary>' + link_list(source, [(label, source + "#" + id) for id, label in headings]) + "</details></nav>"

    ordered = [target for _, target in current_groups.get(page.group, []) if "#" not in target]
    adjacent = []
    if source in ordered:
        position = ordered.index(source)
        if position:
            previous = ordered[position - 1]
            adjacent.append(anchor(source, previous, "Previous · " + pages[previous].title))
        if position + 1 < len(ordered):
            following = ordered[position + 1]
            adjacent.append(anchor(source, following, "Next · " + pages[following].title))
    related = "".join(anchor(source, path, pages[path].title) for path in page.related)
    bottom = ('<nav class="doc-adjacent" aria-label="Previous and next articles">' + "".join(adjacent) + "</nav>") if adjacent else ""
    if related:
        bottom = '<nav class="doc-related" aria-label="Related documentation"><h2>Related documentation</h2>' + related + "</nav>" + bottom

    body = rewrite_body(page, routes)
    assets = relative(source, "assets/site.css")
    docs_css = relative(source, "assets/docs.css")
    manual_css = relative(source, "learn/manual.css")
    script = relative(source, "assets/docs.js")
    title = escape(page.title)
    function_style = " doc-function" if page.title.endswith("()") else ""
    drawer_label = "Browse examples" if examples else "Browse documentation"
    body_without_code = re.sub(r"<pre.*?</pre>", "", page.body, flags=re.S)
    paragraph = re.search(r"<p>(.*?)</p>", body_without_code, flags=re.S)
    summary = plain(paragraph[1]) if paragraph else plain(body_without_code)
    if len(summary) > 176:
        summary = summary[:176].rsplit(" ", 1)[0].rstrip(",;:") + "…"
    description = escape(summary or f"{page.title} in the Atom documentation.", quote=True)
    return add_code_toolbars(source, f'''<!doctype html>
<html lang="en">
<head>
  <meta charset="utf-8">
  <meta name="viewport" content="width=device-width, initial-scale=1">
  <meta name="theme-color" content="#fbecd4">
  <meta name="description" content="{description}">
  <title>{title} | Atom Documentation</title>
  {favicon(source)}
  <link rel="stylesheet" href="{assets}">
  <link rel="stylesheet" href="{manual_css}">
  <link rel="stylesheet" href="{docs_css}">
  <script src="{script}" defer></script>
</head>
<body class="docs-page">
  {MARKER}
  <a class="skip-link" href="#main">Skip to content</a>
{masthead(source)}
  <div class="frame docs-layout">
    <button type="button" class="doc-drawer-toggle" aria-controls="doc-sidebar" aria-expanded="false">{drawer_label}</button>
{sidebar(page, current_groups, root, area)}
    <main id="main" class="manual-content doc-article{function_style}" data-doc-index="{index}">
      <nav class="doc-breadcrumbs" aria-label="Breadcrumb">{"".join(ancestors)}</nav>
{"      " + alias_anchors if alias_anchors else ""}
      <h1 id="{escape(page.anchor or "article-title", quote=True)}">{title}</h1>
{"      " + contents if contents else ""}
      <div class="doc-prose">{body}</div>
{"      " + bottom if bottom else ""}
    </main>
  </div>
{footer(source)}
</body>
</html>
''')


def home_body(page, group_entries, pages):
    return '<div class="doc-directory">' + "".join(
        f'<section><h2>{escape(group)}</h2>'
        + link_list(page.path, [(label, target) for label, target in entries if "#" not in target][:3])
        + (f'<p>{escape(MODULE_PURPOSE[group])}</p>' if group in MODULE_PURPOSE else "")
        + "</section>"
        for group, entries in group_entries.items()
    ) + "</div>"


def update_marketing(routes):
    for path in ("index.html", "why/index.html", "install/index.html"):
        file = SITE / path
        text = file.read_text(encoding="utf-8")
        text = re.sub(r'<footer class="site-footer.*?</footer>', footer(path), text, count=1, flags=re.S)
        if path == "index.html":
            start = '<a class="text-link hero-link" href="learn/index.html">Read the quickstart</a>'
            calls = '''<div class="home-doc-links">
          <a class="button" href="manual/run-your-first-program.html">Get started</a>
          <a class="text-link" href="learn/index.html">Read the Manual</a>
          <a class="text-link" href="reference/standard-library.html">Browse the Standard Library</a>
        </div>'''
            text = text.replace(start, calls)
            if 'id="hello-title"' not in text:
                block = '''    <section class="why-teaser frame" aria-labelledby="hello-title">
      <div>
        <h2 id="hello-title">Hello, Atom.</h2>
        <p>Write small scripts with arrays, dictionaries, and automatic memory management. Run them as bytecode, use JIT on supported builds, or compile a native executable.</p>
      </div>
      <div>
        <figure class="code-sample"><figcaption>hello.atom</figcaption><pre><code class="syntax-highlight" data-language="atom">names = ['Ada', 'Lin']
for name in names:
    print('Hello, {name}!')</code></pre></figure>
        <p>Use the standard library for common tasks, or call a native library when you need to work with existing C code. Atom supports Linux, macOS, and Windows.</p>
      </div>
    </section>

'''
                text = text.replace('    <section class="why-teaser frame" aria-labelledby="why-title">', block + '    <section class="why-teaser frame" aria-labelledby="why-title">', 1)
        if path == "install/index.html":
            text = text.replace('href="../learn/index.html">Run your first program', 'href="../manual/run-your-first-program.html">Run your first program')
            text = text.replace('https://github.com/Shmellyorc/Atom/blob/main/docs/local-validation.md', '../manual/install-the-toolchain.html')
        if 'href="' + relative(path, "assets/docs.css") + '"' not in text:
            text = text.replace("</head>", f'<link rel="stylesheet" href="{relative(path, "assets/docs.css")}">\n</head>', 1)
        file.write_text(text, encoding="utf-8")


def site_html_files():
    return sorted(file for file in SITE.rglob("*.html") if "node_modules" not in file.relative_to(SITE).parts)


def replace_masthead(path, text):
    updated, count = MASTHEAD.subn(lambda _: masthead(path), text)
    if count != 1:
        raise ValueError(f"Expected one masthead in {path}, found {count}")
    return updated


def refresh_site_links():
    for file in site_html_files():
        original = file.read_text(encoding="utf-8")
        path = file.relative_to(SITE).as_posix()
        text = add_code_toolbars(path, replace_masthead(path, original))
        if text != original:
            file.write_text(text, encoding="utf-8")


def update_static_pages(generated):
    for file in site_html_files():
        path = file.relative_to(SITE).as_posix()
        if path in generated:
            continue
        original = file.read_text(encoding="utf-8")
        text = re.sub(
            r'(<code\b[^>]*\bdata-language="([\w-]+)"[^>]*>)(.*?)(</code>)',
            lambda match: match[1] + highlight_source(unescape(TAG.sub("", match[3])), match[2]).rstrip("\n") + match[4],
            replace_masthead(path, original),
            flags=re.S,
        )
        text = add_code_toolbars(path, text)
        for attributes in re.findall(r'<pre\b[^>]*>\s*<code\b([^>]*)>', text):
            if 'class="syntax-highlight"' not in attributes and 'data-language="text"' not in attributes:
                raise ValueError(f"Add a language and the syntax-highlight class to the code block in {path}")
        if 'class="syntax-highlight"' in text:
            stylesheet = relative(path, "learn/manual.css")
            if f'href="{stylesheet}"' not in text and f'href="{stylesheet}?' not in text:
                text = text.replace("</head>", f'  <link rel="stylesheet" href="{stylesheet}?v=2">\n</head>', 1)
        icon = favicon(path)
        if icon not in text:
            text = text.replace("</head>", f"  {icon}\n</head>", 1)
        if text != original:
            file.write_text(text, encoding="utf-8")


def write_index(pages, extras):
    aliases = {
        "manual/dictionaries.html": ["dictionary"],
        "manual/coroutines.html": ["coroutine"],
        "manual/characters.html": ["character"],
    }
    results = []
    for page in pages.values():
        description = plain(re.sub(r"<pre.*?</pre>", "", page.body, flags=re.S))[:240]
        results.append({"title": page.title, "url": page.path, "group": page.group, "description": description})
        for id, title in article_headings(page.body):
            if title in {"Signature", "Parameters", "Returns", "Behavior", "Errors", "Example"}:
                continue
            results.append({"title": title, "url": f"{page.path}#{id}", "group": page.title,
                            "description": description})
    for result in results:
        if result["url"] in aliases:
            result["aliases"] = aliases[result["url"]]
    data = {"pages": sorted([*pages, *extras, "index.html", "why/index.html", "install/index.html"]), "results": results}
    (SITE / "assets/docs-index.json").write_text(json.dumps(data, ensure_ascii=False, separators=(",", ":")), encoding="utf-8")


def build(site_url):
    parts = split_parts()
    pages, groups, library_groups = build_pages(parts)
    add_learning_articles(pages, groups)
    add_examples(pages, groups)
    pages[MANUAL].body += render("Start with [your first program](#run-your-first-program) if you are new to Atom. Use the sidebar or search when you have a language feature in mind.")
    pages[MANUAL].body += home_body(pages[MANUAL], groups, pages)
    pages[LIBRARY].body += home_body(pages[LIBRARY], library_groups, pages)
    for module, items in library_groups.items():
        if module == "Library lookup":
            continue
        overview = pages[items[0][1]]
        constants = []
        if module == "math":
            constants = ["pi", "tau", "e", "inf", "nan"]
        elif module == "os":
            constants = ["args", "platform", "arch"]
        elif module == "runtime":
            constants = ["version", "platform", "architecture"]
        if constants:
            overview.body += '<h2 id="constants">Constants</h2><p>' + ", ".join(f"<code>{name}</code>" for name in constants) + '. See the <a href="#standard-library-constant-index">constant index</a> for details.</p>'
            items.append(("Constants", overview.path + "#constants"))
        overview.body += '<h2 id="functions">Functions</h2>' + link_list(overview.path, items[1:])
    pages[SEARCH] = Page(SEARCH, "Search documentation", "", '''<form class="doc-results-form" action="search.html" role="search">
  <label for="search-query">Search the Manual and Standard Library</label>
  <div><input type="search" id="search-query" name="q" required><button type="submit">Search</button></div>
</form><p id="search-status" role="status"></p><ol id="search-results"></ol>
<noscript><p>Browse the Manual or Standard Library from the sidebar.</p></noscript>''')

    legacy = {
        "learn/manual.html": ("Complete Manual", MANUAL),
        "learn/language.html": ("Language", "manual/language-syntax.html"),
        "learn/runtime.html": ("Runtime and library", "manual/coroutines-and-workers.html"),
        "learn/toolchain.html": ("Toolchain", "manual/cli-command-reference.html"),
        "reference/index.html": ("Reference", LIBRARY),
        "reference/packed-data.html": ("Packed data layouts", "manual/type-descriptors-and-packed-data.html"),
        "reference/ffi.html": ("Foreign function interface", "manual/foreign-function-interface.html"),
        "reference/embedding.html": ("Embedding Atom", "manual/embedding-atom.html"),
        "reference/editors.html": ("Editor setup", "manual/editor-and-development-tooling.html"),
    }
    routes = {}
    for page in pages.values():
        local_ids = ["main"]
        if page.anchor:
            local_ids.append(page.anchor)
        local_ids.extend(page.aliases)
        local_ids.extend(ID.findall(page.body))
        for id in local_ids:
            if id and id != "main":
                routes.setdefault(id, page.path + "#" + id)
    # References in editorial explanations deliberately use these shorter names.
    routes["universal-core-api"] = routes["core-functions"]
    for path, (title, destination) in legacy.items():
        archived = dict(routes) if path == "learn/manual.html" else {}
        redirect = f'<script id="doc-legacy-links" type="application/json">{json.dumps({key: relative(path, value) for key, value in archived.items()})}</script>'
        body = '<p>' + anchor(path, destination, "Open " + pages[destination].title) + '</p>' + redirect
        pages[path] = Page(path, title, "", body)
    if (SITE / "reference/functions").exists():
        for path in (SITE / "reference/functions").glob("*.html"):
            if path.relative_to(SITE).as_posix() not in pages:
                raise RuntimeError(f"Review obsolete function page {path}")
    for page in pages.values():
        path = SITE / page.path
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(render_page(page, pages, groups, library_groups, routes), encoding="utf-8")
    update_marketing(routes)
    update_static_pages(pages)
    write_index(pages, [])
    add_search_metadata(SITE, site_url,
                        {*pages, "index.html", "install/index.html", "playground/index.html", "why/index.html"},
                        {SEARCH, *legacy})
    print(f"Rendered {len(pages)} documentation pages from {BIBLE.name}.")
