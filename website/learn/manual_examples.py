"""Presentation rules for the examples in the Learn manual."""

from html import escape
import re

from pygments import highlight
from pygments.formatters import HtmlFormatter
from pygments.lexer import RegexLexer, inherit
from pygments.lexers import BashLexer, get_lexer_by_name
from pygments.token import Comment, Keyword, Name, Number, Operator, Punctuation, String, Text


class AtomLexer(RegexLexer):
    # Preserve Atom quoting and indentation in the highlighted, copyable text.
    tokens = {
        "root": [
            (r"\s+", Text),
            (r"//[^\n]*", Comment.Single),
            (r"/\*", Comment.Multiline, "comment"),
            (r"'''(?:\\[\s\S]|(?!''')[\s\S])*'''", String),
            (r"'(?:\\.|[^'\\\n])*'", String),
            (r"\b(?:use|as|export|const|func|if|elif|else|for|in|while|return|yield|break|continue|pass|try|catch|finally|throw)\b", Keyword),
            (r"\b(?:true|false|null)\b", Keyword.Constant),
            (r"\b(?:i8|i16|i32|i64|u8|u16|u32|u64|f32|f64|bool|char|string|ptr|cstring|void)\b", Keyword.Type),
            (r"\b(?:and|or|not)\b", Operator.Word),
            (r"\b(?:print|assert|create|convert|type|count|get|add|remove|copy|read|write)(?=\s*\()", Name.Builtin),
            (r"\b(?:0[xX][0-9a-fA-F]+|0[bB][01]+|\d+(?:\.\d+)?(?:[eE][+-]?\d+)?)\b", Number),
            (r"[A-Za-z_]\w*", Name),
            (r"[+\-*/%=!<>?&|^~]+", Operator),
            (r"[()[\]{},.:]", Punctuation),
            (r".", Text),
        ],
        "comment": [
            (r"/\*", Comment.Multiline, "#push"),
            (r"\*/", Comment.Multiline, "#pop"),
            (r"[^*/]+|[*/]", Comment.Multiline),
        ],
    }


class DocsShellLexer(BashLexer):
    tokens = {"root": [(r"^(?:atom(?:c|ls)?(?:\.exe)?|cmake|cc)(?=[ \t]|$)", Name.Builtin), inherit]}


# Each excerpt starts and ends at source lines, keeping the full program available.
# The note tells the reader why this piece of the program matters.
WALKTHROUGHS = {
    "command-line-calculator": [
        ("try:", "    if op == '+'", "Read the three arguments",
         "The shell passes 12, *, and 7 as separate arguments. Convert the two operands to numbers before choosing an operation. The example command prints 84."),
    ],
    "interactive-text-application": [
        ("        line = create", "        if command == 'quit':", "Read one line before decoding it",
         "The inner loop collects bytes until it reaches a newline. Decode the whole line at once so a UTF-8 character can span several bytes."),
    ],
    "dictionary-based-inventory": [
        ("player = inventory", None, "Use the inventory from a script",
         "Save player.deposit as a callback and it keeps its receiver. After withdrawing one torch, the inventory contains two torches and one rope."),
    ],
    "tcp-client-and-server": [
        ("        write(client,", "        assert(binary.text", "Send a request and read until EOF",
         "The client finishes its write side to tell the server the request is complete. It keeps reading because a single read can return only part of the reply."),
    ],
    "multithreaded-worker-application": [
        ("queue = task.channel", "    results = task.parallel", "Start a producer and a consumer",
         "Both workers share a channel with room for two messages at a time. The caller waits for the consumer’s sum, which is 15."),
    ],
    "packed-particle-simulation": [
        ("dt = 1.0", "assert(particles", "Advance the particles by one time step",
         "Each p is a view into the packed array. Updating its coordinates or lifetime changes the particle in place."),
    ],
    "native-c-library-binding": [
        ("EXPORT int32_t twice", "EXPORT Vec2 make_vec", "Export one C function",
         "Start with twice. Its fixed-width signed parameter and return type map directly to i32 in Atom."),
        ("    twice = ffi.bind", "    make_vec = ffi.bind", "Declare the same signature in Atom",
         "The list describes the arguments in order. The last i32 describes the return value. The complete script calls twice(12) and checks for 24."),
    ],
    "embedded-atom-application": [
        ('    AtomStatus status = atom_register', "    atom_program_free(program);", "Load the exported Atom function",
         "The host registers a C function, runs the script, and looks up its answer export. It roots that function so it can still call it after freeing the program handle."),
    ],
    "raylib-graphical-application": [
        ("export const Color", "export func color", "Match raylib’s record layouts",
         "The fields follow the order and widths of the C records. The rest of the module wraps the library’s drawing and window functions."),
        ("while not ray.WindowShouldClose", "\n    finally:\n        ray.CloseWindow()", "Draw one frame at a time",
         "Put the drawing calls between BeginDrawing and EndDrawing. After the loop, close the window before unloading raylib."),
    ],
    "small-complete-game": [
        ("func advance", "ray = gfx.open_graphics", "Handle a catch or a miss",
         "Each update moves the square down. A collision adds one catch. A square that falls past the screen adds one miss. Either event starts a new drop."),
    ],
}

LANGUAGES = {
    "atom": "Atom",
    "c": "C",
    "cmake": "CMakeLists.txt",
    "ini": "Project configuration",
    "lua": "Lua",
    "sh": "Terminal",
    "vim": "Vim",
    "text": "Output",
}
FILENAME = re.compile(
    r"\b[Ss]ave\b[^.]*?\bas\s+[\x60]([^/\x60]+\.(?:atom|c|txt|log))[\x60]"
)
FORMATTER = HtmlFormatter(nowrap=True)


def highlight_source(source, language):
    options = {"stripnl": False, "ensurenl": False}
    if language == "atom":
        lexer = AtomLexer(**options)
    elif language == "sh":
        lexer = DocsShellLexer(**options)
    else:
        lexer = get_lexer_by_name(language, **options)
    return highlight(source, lexer, FORMATTER)


def prepare_examples(tokens):
    """Attach file labels and editorial excerpts to the corresponding fences."""
    section = ""
    context = ""
    for index, token in enumerate(tokens):
        if token.type == "heading_open":
            section = token.attrGet("id")
            context = ""
        elif token.type == "inline" and tokens[index - 1].type == "paragraph_open":
            if token.content != "**Example**":
                context = token.content
        elif token.type == "fence":
            language = token.info.strip()
            filename = FILENAME.search(context)
            token.meta["label"] = filename[1] if filename else LANGUAGES.get(language, "Code")
            context = ""

            for start, end, title, note in WALKTHROUGHS.get(section, []):
                if start not in token.content:
                    continue
                excerpt = token.content[token.content.index(start):]
                if end:
                    excerpt = excerpt[:excerpt.index(end)]
                token.meta["walkthrough"] = (excerpt.rstrip() + "\n", title, note)
                break


def render_example(tokens, index, _options, _env):
    token = tokens[index]
    language = token.info.strip()
    label = escape(token.meta["label"])
    source = highlight_source(token.content, language)
    block = f'''<figure class="manual-example">
<figcaption><span>{label}</span><button type="button" data-copy-code hidden>Copy code</button></figcaption>
<pre tabindex="0"><code>{source}</code></pre>
</figure>
'''
    walkthrough = token.meta.get("walkthrough")
    if not walkthrough:
        if language == "text":
            return block.replace('class="manual-example"', 'class="manual-example code-output"', 1)
        return block
    if token.meta.get("show_full_example"):
        return f'<p>{escape(walkthrough[2])}</p>\n' + block

    excerpt, title, note = walkthrough
    preview = highlight_source(excerpt, language)
    anchor = token.meta.get("example_anchor")
    target = f' id="{anchor}"' if anchor else ""
    label = "" if token.meta.get("titled_by_heading") else f'<h4 class="example-focus">{escape(title)}</h4>'
    return f'''<div class="manual-walkthrough"{target}>
{label}
<p>{escape(note)}</p>
<figure class="manual-example">
<figcaption><span>Excerpt</span><button type="button" data-copy-code hidden>Copy code</button></figcaption>
<pre tabindex="0"><code>{preview}</code></pre>
</figure>
<details class="example-source">
<summary>Show full source <span>{len(token.content.splitlines())} lines</span></summary>
{block}</details>
</div>
'''
