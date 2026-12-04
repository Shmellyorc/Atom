"""Editorial introductions and short examples for the website stand beside the specification."""

NOTES = {
    "source-and-blocks": """Atom reads UTF-8 source from files ending in '.atom'. A block is the part of a function, loop, or branch that runs together.

## Source files and identifiers

Start with a file such as 'hello.atom'. Names can use ASCII letters, digits, and underscores, starting with a letter or underscore.

## Comments

Use '// ' for a line comment, or put a longer comment between '/*' and '*/'. Block comments can nest.

## Indentation

After a colon, use spaces to indent the block. Align statements that belong to the same block.
""",
    "numbers-and-truthiness": """Choose numbers for calculation and booleans for decisions. A missing value is represented by 'null'.

## Null

A missing dictionary key yields 'null'. Use 'value ?? fallback' when you want a fallback only for a missing value.

## Booleans

'true' and 'false' are literal values. In a condition, only 'false' and 'null' are false. Zero and empty collections are true.

## Integers

Integer literals can be decimal, hexadecimal, or binary. Atom starts with signed 64-bit integers. Use a type descriptor and 'convert' when an external format needs a specific width.

## Floating-point numbers

A decimal point or exponent makes a floating-point literal. Floating-point values use binary64 by default. Division and exponentiation produce binary64 results.
""",
    "characters-and-string-literals": """A character is one Unicode scalar. A single-quoted literal containing exactly one scalar produces a 'char'. Empty and longer single-quoted literals are strings. Triple single quotes can make a string that holds just one scalar.

~~~atom
letter = 'é'
word = 'éclair'
print(type(letter) == char)
print(word[0] == letter)
~~~

**Output**

~~~text
true
true
~~~

Characters compare by their text. A character and a string containing that same scalar compare equal. Use 'convert(char, value)' to convert one scalar of text or a signed integer Unicode scalar, and 'convert(string, value)' when you need a string representation.

A combining mark takes its own position. For example, text made from 'e' and a combining acute accent has two scalars. Use 'text.normalize' when canonically equivalent spellings should compare equal.

See [Strings](#interpolation-and-unicode), [type](#type), and [convert](#convert).
""",
    "interpolation-and-unicode": """Strings hold text. Use an expression in braces to insert a value. Integer indices count Unicode scalars, and a range index returns a slice.

~~~atom
name = 'Ada'
greeting = 'Hello, {name}!'
print(greeting[0..5])
~~~

**Output**

~~~text
Hello
~~~
""",
    "arrays-dictionaries-and-hybrid-tables": """Start with an array for a sequence, a dictionary for named or keyed values, and a hybrid table when you need both kinds of access.

## Arrays

Arrays are zero-indexed. Use '[]' and access an item by position.

~~~atom
scores = [8, 12]
print(scores[0])
~~~

**Output**

~~~text
8
~~~

## Dictionaries

Use braces and named keys to describe a record.

~~~atom
player = {
    name = 'Ada'
    health = 100
}
~~~

Read a field with dot syntax.

~~~atom
print(player.name)
~~~

**Output**

~~~text
Ada
~~~

Assign to a field to update it.

~~~atom
player.health -= 10
print(player.health)
~~~

**Output**

~~~text
90
~~~

## Hybrid collections

An Atom table can include positional and keyed entries. Iteration visits the dense sequence first, then keyed entries in insertion order.
""",
    "indexing-slicing-and-iteration": """## Indexing

Array indices start at zero. A dictionary lookup uses a key, and a missing dictionary key returns 'null'.

## Slicing

A range index selects a half-open part of a sequence. A regular collection slice is shallow.

## Iteration

Use 'for item in values:' for values, or 'for key, value in values:' when you also need the index or key.
""",
    "branches-and-loops": """## If and else

Use 'if', 'elif', and 'else' to choose which block runs.

## While loops

Use 'while' when the decision to stop depends on a condition checked on each iteration.

## For loops

Use 'for' when a range, collection, or another iterable supplies the values.

## Break and continue

'break' ends the nearest loop. 'continue' skips the rest of the current iteration.
""",
    "function-signatures": """## Named functions

Use 'func' and a name when other statements will call the function by that name.

## Anonymous functions

A function without a name is a value. Assign it to a binding or pass it as an argument.
""",
    "arguments-and-return-values": """## Parameters and defaults

Arguments fill parameters by position. A trailing default supplies a value when that argument is omitted.

## Variadic arguments

A final '...rest' parameter gathers the remaining arguments.

## Return values and recursion

Use 'return value' to send a result back to the caller. A named function can call itself by its own name.
""",
    "type-descriptors-and-packed-data": """## Type descriptors

Use 'type(value)' to inspect a runtime value and 'convert' to request a checked conversion. Descriptors also tell 'create' which representation to use.

## Packed arrays and binary buffers

Use 'create(u8, length)' for a contiguous byte buffer. Change the element descriptor for another fixed-width representation.

## Layouts and packed records

A layout describes the fields of a record. Use 'binary.layout' to reuse a layout or declare a nested record.

## Alignment and memory views

A packed record uses the target C layout unless you specify a packing cap. Packed element and slice views share storage. Use 'copy' to get independent storage.
""",
    "exceptions": """## Try and catch

Put operations that may raise in a 'try' block. A 'catch' receives the thrown value or a runtime error message.

## Throw

Use 'throw value' to report a failure. The value may be a dictionary with details useful to the caller.

## Finally and resource cleanup

Put deterministic cleanup in 'finally'. Use the resource's own close function when there is one.
""",
    "modules-and-projects": """## Imports and exports

Use 'use' to import a built-in or local module. Export the declarations that callers should see.

## Module resolution and project configuration

Start a local path with './' to resolve it next to the importer. A project file can add shared module directories.
""",
    "garbage-collection-and-native-ownership": """## Garbage collection and weak references

Atom collects unreachable managed objects. A weak reference lets you check whether an object is still available without keeping it alive.

## Heap limits and native ownership

A host can limit managed allocations. Close external resources explicitly, and keep any host roots and native pins live for as long as C needs them.
""",
    "coroutines-and-workers": """## Coroutines

Use a coroutine to pause a computation and resume it on the same VM.

## Workers and channels

Workers run in separate VMs on native threads. Use channels to communicate by sending copied messages.

## Timers and background I/O

Use the 'task' module to schedule work, wait for a timer, or submit file operations.

## Cancellation

Cancellation behavior depends on the kind of task. Cancelling a suspended coroutine runs its suspended 'finally' blocks.
""",
    "describe-the-c-abi": """## Loading and binding functions

Load a shared library, then bind a symbol to its C signature. Match the argument and return types to the target ABI.

## Native types and structures

Use Atom’s native descriptors for scalar C values. When passing a structure, match its field order, alignment, and representation.

## Pointers, callbacks, and variadics

Use the C signature to choose pointer descriptors and fixed arguments. Pay attention to ownership before passing a pointer or keeping a native callback.
""",
}

# Expected outputs for examples that print simple deterministic values.
OUTPUTS = {
    "math.abs": None,
    "hello-world": "Hello, world!",
}

NOTES.update({
    "get": """Use 'get' to read from a collection or packed value. Supply a fallback when an absent key should have a useful default.

## Arrays and dictionaries

Use a zero-based index for an array and a key for a dictionary. A missing key uses the third argument when supplied. An explicitly stored null is still a value.

~~~atom
print(get({name = 'Ada'}, 'name'))
print(get([8], 4, 0))
~~~

**Output**

~~~text
Ada
0
~~~

## Text and packed data

A text index selects a character and a range selects a slice. An indexed packed record or slice can be a view into existing storage. Use [copy](#copy) to make independent storage.

A native library key retrieves a bound function or an exported member. See [set](#set) to write a value instead.
""",
    "set": """Use 'set' when you have a collection, a key or index, and a replacement value.

## Arrays and dictionaries

An array index must already exist. A dictionary key may be new. A hybrid table can extend its dense sequence at the next index or store a sparse key.

## Packed data

Atom converts a compatible scalar to the field’s representation before writing it. The return value is the value passed to 'set', even when the stored representation changes. Text is immutable.

See [get](#get) to read a value and [add](#add) to append or insert.
""",
    "add": """Use 'add' to build a collection one item at a time. The two-argument collection form appends. The three-argument form accepts a position or key.

## Arrays and dictionaries

An array insertion shifts the later items. Use an index equal to the length to insert at the end. To store a value in a dictionary, supply the key explicitly.

~~~atom
scores = [8, 12]
add(scores, 1, 10)
print(scores[1])
~~~

**Output**

~~~text
10
~~~

## Text and packed data

With two text values, 'add' returns a new string. A growable packed array can accept a compatible item. Fixed-size or pinned storage can reject growth.

See [set](#set) to replace an existing array item and [remove](#remove) to delete one.
""",
    "create": """Use 'create' to choose a storage representation. A collection descriptor gives you an empty collection; a packed descriptor or layout creates zero-initialized storage.

## Collections

Use 'create(array)', 'create(dict)', or 'create(table)' for empty mutable collections.

## Packed storage

Pass an element descriptor or record layout and a nonnegative count to allocate a packed array. Omit the count for a single scalar or record value.

~~~atom
pixels = create(u8, 3)
pixels[0] = 255
print(pixels[0])
~~~

**Output**

~~~text
255
~~~

## Coroutines

Use 'create(coroutine, entry, ...arguments)' to prepare a coroutine. Its entry starts when you resume it.

See [Packed data](#type-descriptors-and-packed-data) and [Coroutines](#coroutines-and-workers).
""",
})

MODULE_PURPOSE = {
    "math": "Calculate angles, powers, roots, rounding, and numeric limits.",
    "text": "Transform, split, search, and normalize Unicode text.",
    "collection": "Sort, map, reduce, and combine arrays, dictionaries, and tables.",
    "binary": "Work with byte buffers, packed layouts, byte order, and encodings.",
    "json": "Read JSON into Atom values and serialize Atom values as JSON.",
    "random": "Generate reproducible random values, pick items, or shuffle collections.",
    "time": "Measure time and convert between timestamps and text.",
    "fs": "Open files, inspect filesystem entries, and manage paths on disk.",
    "path": "Join, split, and normalize filesystem paths.",
    "os": "Read program arguments and environment variables or interact with the OS.",
    "task": "Resume coroutines, start background work, and communicate over channels.",
    "net": "Use TCP, UDP, and supported TLS sockets for lower-level network I/O.",
    "http": "Make HTTP requests or serve requests through a listener.",
    "crypto": "Hash data, authenticate messages, derive keys, and encrypt or decrypt bytes.",
    "runtime": "Inspect runtime details, memory, and VM limits.",
    "ffi": "Call functions in C libraries and pass native values across the boundary.",
    "archive": "Compress data and create, inspect, or extract ZIP archives.",
    "sqlite": "Open a SQLite database, run SQL, and manage transactions.",
    "resource": "Read assets packaged into an executable or registered by an embedder.",
}

MODULE_EXAMPLES = {
    "math": ("print(math.abs(-3))", "3"),
    "text": ("print(text.upper('Atom'))", "ATOM"),
    "collection": ("print(collection.contains({name = 'Ada'}, 'name'))", "true"),
    "binary": ("print(binary.hex('A'))", "41"),
    "json": ("print(json.decode('42'))", "42"),
    "path": ("print(path.extension('main.atom'))", "atom"),
    "runtime": ("print(type(runtime.version) == string)", "true"),
}

MODULE_EXAMPLES.update({
    "random": ("print(random.int(7, 8))", "7"),
    "time": ("print(time.format(0))", "1970-01-01T00:00:00Z"),
    "fs": ("print(fs.exists('.'))", "true"),
    "os": ("print(count(os.args))", "0"),
    "task": ("func job():\n    yield 'ready'\n\nhandle = create(coroutine, job)\nprint(task.resume(handle))", "ready"),
    "net": ("print(count(net.resolve('127.0.0.1', 80)) > 0)", "true"),
    "http": (
        "response = http.request({url = 'http://127.0.0.1:18080/'})\nprint(response.status)",
        "200",
    ),
    "crypto": ("print(count(crypto.hash('sha256', 'Atom')))", "32"),
    "ffi": (
        "lib = ffi.load('libc.so.6')\ntry:\n    abs = ffi.bind(lib, 'abs', [i32], i32)\n    print(abs(-7))\nfinally:\n    ffi.close(lib)",
        "7",
    ),
    "archive": ("use binary\nbytes = archive.compress('Atom')\nprint(binary.text(archive.decompress(bytes)))", "Atom"),
    "sqlite": (
        "db = sqlite.open()\ntry:\n    print(sqlite.query(db, 'SELECT 42 AS value')[0].value)\nfinally:\n    sqlite.close(db)",
        "42",
    ),
    "resource": ("use binary\nprint(binary.text(resource.read('title')))", "Atom"),
})

MODULE_SETUP = {
    "os": "Run the example without command-line arguments to get the output shown.",
    "http": "Start the [local example server](#http-server) on port 18080 in another terminal before running this example.",
    "ffi": "This example uses glibc on Linux. Use an appropriate shared library for your target.",
    "resource": "Save this as 'asset.atom'. Create 'title.txt' containing 'Atom', then run 'atom build asset.atom -o asset-app --resource title=title.txt' and launch the result.",
}

OVERVIEWS = {
    "start-here": ("Install Atom, run a source file, and choose how to execute or distribute it.",
                   ("install-the-toolchain", "run-your-first-program", "choose-an-execution-mode", "compilation-and-distribution")),
    "language-syntax": ("Learn how Atom reads source, handles values, and evaluates expressions before you move on to functions or modules.",
                        ("source-and-blocks", "bindings", "values-and-strings", "operators", "collections", "functions-receivers-and-control-flow")),
    "bindings": ("A binding gives a value a name. Scope determines where you can use that name, and whether a function can update it.",
                 ("scope-and-assignment", "closures-and-captured-bindings", "constants-and-reassignment")),
    "values-and-strings": ("Atom values carry their type at runtime. Learn the common types and choose a storage representation when binary layout matters.",
                           ("numbers-and-truthiness", "characters-and-string-literals", "interpolation-and-unicode", "built-in-type-descriptor-table")),
    "operators": ("Operators calculate, compare, and combine values. Precedence and evaluation order explain how Atom reads an expression.",
                  ("operator-precedence", "arithmetic-and-bitwise-operations", "comparison-and-ranges", "short-circuiting-and-null-access", "evaluation-rules")),
    "collections": ("Use an array for ordered items, a dictionary for keyed values, or a hybrid table for both. The following topics cover reading, updating, and unpacking those values.",
                    ("arrays-dictionaries-and-hybrid-tables", "indexing-slicing-and-iteration", "spreading-and-destructuring", "rest-bindings-and-missing-entries")),
    "functions-receivers-and-control-flow": ("Functions package reusable work. Control flow chooses when it runs, and receivers let a function act as a collection’s method.",
                                              ("function-signatures", "arguments-and-return-values", "closures-and-captured-bindings", "methods-and-receivers",
                                               "branches-and-loops", "loop-evaluation", "a-counter-that-remembers-its-value")),
    "foreign-function-interface": ("The foreign function interface lets an Atom program use an existing C library. Start with its C signatures, then account for the lifetime of any handles and buffers it returns.",
                                     ("describe-the-c-abi", "ownership-and-call-boundaries", "native-extension-modules", "native-c-library-binding")),
    "editor-and-development-tooling": ("AtomLS provides language features to editors that speak the Language Server Protocol. Choose the setup for your editor.",
                                       ("atomls", "vs-code-and-vscodium", "neovim-and-vim", "diagnostics-and-debugging")),
    "complete-application-examples": ("Use the examples to see several features working together. Each article shows what to save, what to run, and which dependencies it needs.",
                                      ("hello-world", "dictionary-based-inventory", "multi-file-application", "file-processing-application",
                                       "http-client", "multithreaded-worker-application", "native-c-library-binding", "small-complete-game")),
    "appendices": ("Look up definitions, tool options, and platform notes here.",
                   ("complete-keyword-table", "complete-operator-table", "built-in-type-descriptor-table", "core-function-index",
                    "standard-library-index", "cli-command-reference", "common-runtime-errors", "platform-specific-differences-and-known-limitations", "glossary")),
}
