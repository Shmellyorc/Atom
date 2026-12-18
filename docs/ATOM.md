# Atom Language Bible

Atom is an indentation-based, dynamically typed programming language with a C17 runtime. Use ordinary collections and functions to model application state. Use packed storage when data needs a predictable layout, such as an audio buffer or a structure passed to C. A variable can hold any runtime value, including a function or a resource handle. The garbage collector manages Atom objects. Operations that acquire external resources have their own lifetime rules.

## Contents

- [Start here](#start-here)
  - [Install the toolchain](#install-the-toolchain)
  - [Choose an execution mode](#choose-an-execution-mode)
  - [Run your first program](#run-your-first-program)
  - [REPL, formatting and profiling](#repl-formatting-and-profiling)
- [Language syntax](#language-syntax)
  - [Source and blocks](#source-and-blocks)
  - [Bindings](#bindings)
  - [Values and strings](#values-and-strings)
  - [Operators](#operators)
  - [Collections](#collections)
  - [Functions, receivers and control flow](#functions-receivers-and-control-flow)
    - [A counter that remembers its value](#a-counter-that-remembers-its-value)
- [Type descriptors and packed data](#type-descriptors-and-packed-data)
- [Exceptions](#exceptions)
- [Modules and projects](#modules-and-projects)
- [Garbage collection and native ownership](#garbage-collection-and-native-ownership)
- [Coroutines and workers](#coroutines-and-workers)
- [Core functions](#core-functions)
  - [Collections and indexing](#collections-and-indexing)
  - [Types and storage](#types-and-storage)
  - [I/O and checks](#io-and-checks)
- [Standard library](#standard-library)
  - [`math`](#stdlib-math)
  - [`text`](#stdlib-text)
  - [`collection`](#stdlib-collection)
  - [`binary`](#stdlib-binary)
  - [`json`](#stdlib-json)
  - [`random`](#stdlib-random)
  - [`time`](#stdlib-time)
  - [`fs`](#stdlib-fs)
  - [`path`](#stdlib-path)
  - [`os`](#stdlib-os)
  - [`task`](#stdlib-task)
  - [`net`](#stdlib-net)
  - [`http`](#stdlib-http)
  - [`crypto`](#stdlib-crypto)
  - [`runtime`](#stdlib-runtime)
  - [`ffi`](#stdlib-ffi)
  - [`archive`](#stdlib-archive)
  - [`sqlite`](#stdlib-sqlite)
  - [`resource`](#stdlib-resource)
- [Foreign function interface](#foreign-function-interface)
  - [Describe the C ABI](#describe-the-c-abi)
  - [Ownership and call boundaries](#ownership-and-call-boundaries)
  - [Native extension modules](#native-extension-modules)
- [Embedding Atom](#embedding-atom)
  - [Configuration and ABI types](#configuration-and-abi-types)
  - [Public embedding functions](#public-embedding-functions)
  - [Native companion headers](#native-companion-headers)
- [Compilation and distribution](#compilation-and-distribution)
  - [Embedded assets](#embedded-assets)
- [Performance guide](#performance-guide)
- [Editor and development tooling](#editor-and-development-tooling)
  - [AtomLS](#atomls)
  - [VS Code and VSCodium](#vs-code-and-vscodium)
  - [Neovim and Vim](#neovim-and-vim)
  - [Diagnostics and debugging](#diagnostics-and-debugging)
- [Complete application examples](#complete-application-examples)
  - [Hello World](#hello-world)
  - [Command-line calculator](#command-line-calculator)
  - [Interactive text application](#interactive-text-application)
  - [Dictionary-based inventory](#dictionary-based-inventory)
  - [Multi-file application](#multi-file-application)
  - [JSON configuration loader](#json-configuration-loader)
  - [File processing application](#file-processing-application)
  - [Binary file reader and writer](#binary-file-reader-and-writer)
  - [HTTP client](#http-client)
  - [HTTP server](#http-server)
  - [TCP client and server](#tcp-client-and-server)
  - [UDP communication](#udp-communication)
  - [Cryptographic hashing](#cryptographic-hashing)
  - [SQLite database application](#sqlite-database-application)
  - [ZIP archive handling](#zip-archive-handling)
  - [Coroutine-based game behavior](#coroutine-based-game-behavior)
  - [Multithreaded worker application](#multithreaded-worker-application)
  - [Packed particle simulation](#packed-particle-simulation)
  - [Native C library binding](#native-c-library-binding)
  - [Embedded Atom application](#embedded-atom-application)
  - [Raylib graphical application](#raylib-graphical-application)
  - [Small complete game](#small-complete-game)
- [Appendices](#appendices)
  - [Complete keyword table](#complete-keyword-table)
  - [Complete operator table](#complete-operator-table)
  - [Built-in type descriptor table](#built-in-type-descriptor-table)
  - [Core function index](#core-function-index)
  - [Standard library index](#standard-library-index)
  - [Standard library constant index](#standard-library-constant-index)
  - [CLI command reference](#cli-command-reference)
  - [Common runtime errors](#common-runtime-errors)
  - [Common programming mistakes](#common-programming-mistakes)
  - [Platform-specific differences and known limitations](#platform-specific-differences-and-known-limitations)
  - [Glossary](#glossary)

## Start here

### Install the toolchain

Install a matching Atom release SDK or build from the versioned source tree. The SDK installs the available tools (`atom`, `atomc` and optionally `atomls`) under `bin`, the C headers under `include`, the libraries and CMake package under the configured library directory, and license notices under `share/atom`. Add the installation's `bin` directory to `PATH` or invoke a tool by its full path. Windows tools have an `.exe` suffix.

Build from the root of the Atom source tree with CMake 3.25 or newer and a C17 compiler. CMake fetches pinned dependency archives. The full dependency configuration also uses GNU Make, a POSIX shell and Perl.

| Platform | Toolchain |
| --- | --- |
| Linux x86-64/ARM64 | GCC or Clang, CMake, a build generator, Make and Perl for bundled libraries. Enable MIR explicitly for JIT. |
| Windows x86-64/ARM64 | Use MSYS2 CLANG64 or CLANGARM64, respectively. Use the matching Clang, CMake and Ninja with MSYS Make and Perl. Use a MinGW-compatible compiler for the full library set and native builds. |
| macOS x86-64/ARM64 | Apple Command Line Tools or another supported Clang toolchain, CMake, Make and Perl. Build for the same architecture as the program and its native libraries. |

~~~sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DATOM_WITH_SQLITE=ON
cmake --build build --parallel
cmake --install build --prefix "$PWD/atom-sdk"
~~~

In MSYS2 add `-G Ninja -DCMAKE_C_COMPILER=clang` on the first configure. `--config Release` is needed at build and install time for multi-configuration generators. Treat platform availability and test coverage separately. The CI matrix targets both architectures on Linux, Windows and macOS. This reference's executable examples were exercised on Linux x86-64, subject to the dependencies called out in the examples.

| CMake option | Effect and default |
| --- | --- |
| `ATOM_BUILD_CLI` | Build `atom` and `atomc`. On. |
| `ATOM_BUILD_SHARED` | Build the shared embedding library in addition to the static library. On. |
| `ATOM_BUILD_LSP` | Builds the `atomls` language server. Defaults to the CLI setting. |
| `ATOM_WITH_JSON` | yyjson-backed `json`. On. |
| `ATOM_WITH_REGEX` | PCRE2-backed `text.match`. On. |
| `ATOM_WITH_RANDOM` | PCG-backed `random`. On. |
| `ATOM_WITH_UV` | libuv-backed filesystem, paths, processes, clocks, sockets, workers and channels. On. |
| `ATOM_WITH_FFI` | libffi-backed native calls and extensions. Defaults on for native Unix and MinGW builds. |
| `ATOM_WITH_TLS` | OpenSSL-backed TLS, `crypto`, and Base64. Defaults on for native Unix and MinGW builds. |
| `ATOM_WITH_HTTP` | libcurl/llhttp-backed HTTP. Defaults on when TLS and libuv are enabled and requires both. |
| `ATOM_WITH_ARCHIVE` | miniz-backed `archive`. On. |
| `ATOM_WITH_SQLITE` | `sqlite`. Off. |
| `ATOM_WITH_JIT` | Linux x86-64 and ARM64 MIR backend. Off. |

Cross builds use a target CMake toolchain file. Enable target FFI, TLS and HTTP explicitly when needed. `ATOM_OPENSSL_DIR` configures the target OpenSSL directory, with `/etc/ssl` on Unix and `C:/ProgramData/Atom/ssl` on Windows as defaults.

### Choose an execution mode

| Mode | What executes | Typical use |
| --- | --- | --- |
| Source / VM | Atom compiles source to register bytecode and the VM executes it. | Development and scripts. |
| Bytecode / VM | The VM validates and executes an `.atomb` artifact. | Skip parsing and compiling the entry source at startup. |
| JIT | The VM can compile hot functions and loops to machine code using MIR. | Repeated hot computations on a compatible Linux build. Execution starts in the VM. |
| Native AOT | Generated C implements native control flow and guarded arithmetic and calls the runtime for dynamic operations. The host C compiler builds the executable ahead of time. | Native app builds and toolchain-controlled packaging. |
| Published VM executable | A copy of the CLI runtime carries bytecode and an application package. | Standalone VM distribution on Linux and Windows without a C compiler at publish time. |
| Embedded VM | A C application creates one or more VMs and chooses their capabilities and loaders. | Application scripting, plugin code and data processing inside a native program. |

### Run your first program

Save the following as `hello.atom`.

~~~atom
print('Hello, world!')
~~~

~~~sh
atom run hello.atom
atom check hello.atom
atomc hello.atom -o hello.atomb
atom run hello.atomb --vm
atom disassemble hello.atomb
atom build hello.atom -o hello-native
atom publish hello.atom -o hello-vm
~~~

On Windows use output names ending in `.exe` for the last two commands. On macOS use `build` or `emit-c` for distributing an executable. `atom compile` and `atomc` produce `hello.atomb` by default beside the input. Source and bytecode run the same way. The CLI selects the bytecode decoder by the `.atomb` suffix. `check` checks the input program without initializing its imports or executing its top-level statements.

Pass script arguments after `--`, for example `atom run app.atom -- 'one argument' two`. Import `os` to read the resulting array in `os.args`. A built or published executable takes its program arguments directly. See [modules and projects](#modules-and-projects) for import search paths.

### REPL, formatting and profiling

Run `atom repl`. The session retains top-level bindings and functions and displays a non-null statement result. End an indented suite with a blank line. Enter `.quit` at a fresh prompt or send EOF to leave. The REPL also accepts redirected standard input. Use ordinary source files when writing functions to run as workers.

`atom fmt app.atom` writes the formatted source to standard output. To save it, redirect to a different file, inspect the result and replace the original if desired. Run `atom run app.atom --profile` to print instruction counts, JIT compilations, JIT/AOT entries, native instructions and runtime steps to standard error. Use `--jit` on an enabled build and `--vm` to select VM-only execution.

## Language syntax

### Source and blocks

Atom source uses UTF-8 and the .atom extension. Identifiers contain ASCII letters, digits and underscores, with a letter or underscore first. Blocks begin after a colon and use a consistent increase in space indentation. Tabs inside lines are permitted as horizontal whitespace. Lines can contain comments starting with //, and /* */ comments can nest.

Collection items and call arguments accept commas or line breaks. Function parameter declarations use commas. Closing delimiters can return to an earlier indentation level.

A suite begins on the line after its colon. Sibling statements have the same indentation. A dedent must match an earlier level. Blank and comment-only lines do not create suites. There is no statement separator for putting two statements on one line. In a delimited list, a final comma is allowed. Lines outside a list or multiline literal end the current statement. Keywords are case-sensitive. The [keyword table](#complete-keyword-table) lists every reserved word. Name-like keywords are accepted after a dot, while a computed literal key can express any text key.

~~~atom
// A one-line comment
/* A block comment
   /* with a nested comment */
*/
values = [
    2
    4
    6
]
if count(values) == 3:
    print(values[1])
~~~

### Bindings

#### Scope and assignment

A module or function introduces a lexical scope. Control-flow blocks share the enclosing scope. Parameters, constants, function declarations and import aliases declare bindings. A plain assignment to a name declares a local if the name has no local or enclosing function binding. The scope of a binding covers its entire function or module, and a read before initialization raises an error.

#### Closures and captured bindings

A function can read its enclosing module's bindings and update captured bindings owned by enclosing functions. Assignment inside a function creates a local when the only outer binding is at module scope. A closure shares captured cells with its enclosing function and sibling closures. A compound assignment requires an initialized writable binding.

#### Constants and reassignment

Named function declarations and import aliases are immutable bindings. A const binding prevents reassignment, and a collection held through a const binding can still be mutated.

Names in different modules are independent. An outer module's scalar binding can be read from a function. To share mutable state with such a function, put state in a collection or use an enclosing function's captured variable. Name lookup can fall through to predeclared functions and type descriptors. Assignments are statements. A compound assignment reads its target before computing the new value. An indexed/member assignment evaluates the receiver and key before the right side and evaluates each component once.

~~~atom
const settings = {enabled = true}
settings.enabled = false

rate = 2
func charge(quantity):
    return quantity * rate
assert(charge(3) == 6)

value = 42
assert(type(value) == i64)
value = convert(u16, value)
assert(type(value) == u16)
value = 'ready'
assert(type(value) == string)
~~~

### Values and strings

#### Numbers and truthiness

Decimal, hexadecimal and binary integer literals fit in signed 64 bits. Floating-point literals use binary64 and a locale-independent decimal separator. The decimal form supports an exponent and requires digits after the decimal point. Null and false are false in conditions. All other values are true.

#### Characters and string literals

A single-quoted literal that decodes to exactly one Unicode scalar becomes a char. A zero-length or longer literal becomes a string. Triple single quotes produce a string containing the exact decoded contents, including line breaks and indentation. Escape sequences include \n, \r, \t, \0, \\, \', \{, \}, and \u{hex}. Surrogates and scalars above U+10FFFF are invalid.

#### Interpolation and Unicode

Unescaped braces in text delimit an interpolation expression. Interpolation evaluates expressions left to right and produces a string. Use \{ to include a literal opening brace. String indexing returns a char. A range index produces a string slice. Indices, lengths and slice bounds count Unicode scalars. Use the binary module to work in bytes.

Chars and strings compare by their UTF-8 text. A char and a string containing the same scalar are equal and refer to the same dictionary key. Concatenating any two text values produces a string.

| Literal | Type | Value |
| --- | --- | --- |
| `'A'` | `char` | One Unicode scalar. |
| `'Atom'` | `string` | Four Unicode scalars. |
| `''` | `string` | Empty. |
| `'''A'''` | `string` | One Unicode scalar, explicitly a string. |

| Escape | Result |
| --- | --- |
| `\n` | Line feed. |
| `\r` | Carriage return. |
| `\t` | Tab. |
| `\0` | U+0000, counted as a scalar inside Atom text. |
| `\\` | Literal backslash. |
| `\'` | Literal apostrophe. |
| `\{` `\}` | Literal braces. Only the opening brace needs escaping outside an interpolation. |
| `\u{hex}` | Scalar from one to six hexadecimal digits. |

A plain single-quoted literal occupies one line. Triple single quotes preserve whitespace including a leading or trailing newline. Both support escapes and interpolation. Interpolation formats each expression as Atom display text and concatenates the parts. Text is immutable. Indexing or slicing operates on scalar values rather than grapheme clusters. Emoji sequences and a base letter with a combining mark can have several indices. Use `text.normalize` when canonically equivalent sequences should compare equal. Use `binary.utf8` when byte lengths or byte offsets matter.

~~~atom
use binary
use text

a = 'A'
b = 'Atom'
c = ''
assert(type(a) == char and type(b) == string and type(c) == string)
caption = 'é🐈'
assert(caption[1] == '\u{1F408}')
assert(caption[0..1] == 'é')
assert(count(caption) == 2 and binary.size(binary.utf8(caption)) == 6)
assert(type(convert(string, a)) == string and a == convert(string, a))
assert(text.normalize('e\u{301}') == caption[0])
note = '''First line
    indented second line'''
print('{note} ({count(note)} scalars)')
~~~

### Operators

#### Operator precedence

This table lists precedence from lowest to highest. Postfix expressions bind most tightly.

| Precedence | Operators | Associativity |
| --- | --- | --- |
| 1 | ?? | Right |
| 2 | or | Left |
| 3 | and | Left |
| 3½ | Prefix `not` | Prefix, operand starts at level 4 |
| 4 | `==` `!=` | Left |
| 5 | < <= > >= | Left |
| 6 | \| | Left |
| 7 | ^ | Left |
| 8 | & | Left |
| 9 | << >> | Left |
| 10 | .. | Left |
| 11 | + - | Left |
| 12 | * / % | Left |
| 13 | Unary + - ~ | Prefix |
| 14 | ** | Right |
| 15 | Calls, indexing, member access, optional member access | Left |

#### Short-circuiting and null access

Prefix `not` takes an operand that includes equality and comparison. The `and` and `or` operators short-circuit and return the selected operand. Null fallback evaluates its right operand only when the left operand is null. Optional member access returns null for a null receiver.

#### Arithmetic and bitwise operations

Integer addition, subtraction and multiplication check overflow. Arithmetic with an unsigned integer and a negative signed integer raises an error unless the operation promotes to floating point. Division and exponentiation return binary64. Remainder is division toward zero for integers and uses the C floating remainder for floating-point operands. Division and remainder by zero raise errors. Bitwise operations work on 64-bit integers. Shifts accept counts from 0 through 63, with arithmetic right shift for signed values.

#### Comparison and ranges

Comparisons between numeric kinds preserve integer precision. NaN is unequal to every value, and all ordered comparisons involving NaN are false. Ordering between text values follows Unicode scalar order. Other types support equality by value or reference identity as appropriate.

Ranges require signed integer endpoints and a half-open upper bound. A range with an end at or below its start iterates zero times. Exact endpoints still matter for equality. Slice bounds must be ordered, nonnegative and within the source.

#### Evaluation rules

Integer literals have no unsigned suffix or digit separators. Use `0x` or `0X` for hexadecimal and `0b` or `0B` for binary. The minimum i64 literal is written with a leading minus. Floating literals start with a digit, have a decimal point followed by digits or an exponent, and must be finite. Use `math.inf` and `math.nan` to obtain special values. Only false and null are falsey, so zero, empty text, and empty collections are truthy.

A binary expression evaluates its left operand before its right. Calls evaluate the target and then the arguments from left to right. Use parentheses for a comparison chain's intended grouping, or combine separate comparisons with `and`. `a < b < c` groups as `(a < b) < c`, which compares a boolean to `c` and raises a type error. Prefix `not` consumes an expression starting at precedence 4 and binds more tightly than `and`. Eager binary arithmetic does not convert numeric text automatically. `+` concatenates text only when both operands are text. `??` selects its right side only for null. A later access after `?.` needs its own optional operator when its receiver may be null.

Bitwise results use u64 when either operand of AND/OR/XOR is unsigned. Shifts use the type of the left operand and truncate shifted-out bits. Unary plus leaves the numeric representation unchanged. Unary minus on an unsigned value produces a signed result when representable. Negating the minimum i64 value as an operation overflows. Range equality compares both endpoints. Numeric and text ordering have separate operand categories. Apart from primitive/value equality, objects compare by identity. Ordered comparisons involving NaN on numeric operands are false.

~~~atom
assert(0xff == 255 and 0b10 == 2)
assert(2 ** 3 ** 2 == 512 and -2 ** 2 == -4)
assert(not 3 > 4 and 2 < 3)
assert((false ?? 'fallback') == false)
empty = null
assert((empty?.settings?.theme ?? 'light') == 'light')
~~~

### Collections

#### Arrays, dictionaries, and hybrid tables

Arrays, dictionaries and hybrid tables share a runtime representation with a dense sequence and an ordered associative part. Square brackets construct arrays. Braces containing only named or computed keys construct dictionaries. Braces with positional entries or a spread construct hybrid tables. Identifier field keys become strings. A computed key uses [key] followed by =.

Arrays index from zero. Assignment replaces an existing array element. Add appends an item or inserts one at an explicit index, and removal shifts subsequent items. Dictionary lookup returns null for a missing key. The collection.contains operation distinguishes a missing key from a stored null.

Hybrid tables assign sequential positions from zero. Setting the next dense index extends the sequence. Higher integer indices are associative. If an append reaches an existing associative index, the append replaces that entry. Iteration visits the dense sequence first, then the associative entries in insertion order. Replacing a key preserves its position. Count includes both parts. Collection equality uses reference identity.

#### Spreading and destructuring

Array and call spreading supplies values in iteration order. Spreading into a hybrid table appends dense values and copies associative entries by key when the source is a table or dictionary. Duplicate keys take the last value.

Positional destructuring assigns the named bindings from successive indices. A rest binding `...name` collects a suffix into an array. Dictionary destructuring with {name, other} reads the corresponding named entries. Assignment targets and arguments evaluate from left to right. Compound member and index assignment evaluates each target component once.

#### Indexing, slicing, and iteration

Ordinary array indexing accepts nonnegative integral numeric indices within the dense sequence. For array insertion via `add(array, index, value)` use a signed integer. A dictionary can use text, numbers, null, or references as keys, subject to Atom equality. NaN is rejected. Hybrid tables treat negative integers, fractional numbers and higher sparse positions as associative keys. Dense sequence slice syntax returns a shallow array. It excludes the associative part. Dictionary iteration follows insertion order. Removing and reinserting a key moves it to the end. Iterators visit the live collection. In particular, deleting a dense item may shift and skip the next item. Iterate over a copy or extracted keys when performing structural changes.

#### Rest bindings and missing entries

Positional destructuring can use comma-separated names or `[first, second, ...rest]`. A rest binding requires an array or hybrid dense part. In comma-separated destructuring the rest binding goes last. In the bracketed form, a rest binding collects the suffix starting at its position, and an ordinary name still reads its own positional index. Named destructuring selects fields by the names on the left. Destructuring does not require the source to have exactly as many entries as the pattern. Missing dictionary keys become null. Index-based destructuring can fail when the input index is out of bounds. Bindings are assigned successively after evaluating the source.

~~~atom
use collection

seed = {region = 'north', difficulty = 2}
settings = {...seed, difficulty = 3}
entities = [{name = 'scout', hp = 8}, {name = 'guard', hp = 12}]
state = {entities = entities, settings = settings}
state.entities[0].hp -= 2

[first, ...others] = state.entities
{region, difficulty} = state.settings
assert(first.hp == 6 and count(others) == 1)
assert(region == 'north' and difficulty == 3)

hybrid = {'a', [5] = 'later', label = null}
assert(hybrid[5] == 'later' and hybrid[4] == null)
assert(collection.contains(hybrid, 'label'))
assert(not collection.contains(hybrid, 'missing'))
~~~

### Functions, receivers and control flow

#### Function signatures

Functions are first-class. A function signature can have trailing defaults and a final variadic parameter written as ...name. Call frames initialize arguments before evaluating defaults in declaration order. A variadic parameter receives an array. A function that reaches the end returns null.

#### Methods and receivers

Dictionary and hybrid member access binds a receiver when a script function declares self as its first required parameter. A method extracted with dot access keeps that receiver. Indexing returns the stored function directly, so the caller supplies the receiver when invoking it. Module access also returns the stored function directly.

#### Branches and loops

Use if, elif and else for conditions, while for condition-controlled loops and for name in sequence for iteration. A two-binding loop receives the key or index followed by the value. Break exits the nearest loop, continue begins its next iteration, and pass provides an empty statement. A top-level return supplies the host's execution result. The CLI still reports normal completion with exit status zero. Otherwise the result is the module's exports.

#### Arguments and return values

Call arguments are positional. Defaults are evaluated only for omitted arguments, and can refer to earlier parameters. Missing required arguments and extra arguments on fixed-arity functions raise errors. A return takes zero or one value. Use an array or dictionary for multiple results. Named declarations form immutable lexical bindings. Recursion works through the declared function name. Anonymous functions use `func(parameters):` with an indented suite and can be assigned or passed to other functions. The word `self` is an ordinary identifier with receiver behavior when it is the first required parameter. Prefer factories that return a configured dictionary of values and methods, or a closure with private captured state.

#### Loop evaluation

A `for` source expression is evaluated once per loop entry. Iterables include ordinary collections and modules, text, packed sequences and ranges. One binding gets the value. Two bindings get index/key and value. Range values can start at a negative integer. Range iteration keys always start at zero. `while` re-evaluates its condition at each iteration. An `if`/`elif` chain selects its first truthy branch. `break` and `continue` require an enclosing loop in the same function.

#### A counter that remembers its value

The function returned by `counter` remembers its own `start` value. A call can use the default step of one or pass a different step.

~~~atom
func counter(start):
    return func(delta = 1):
        start += delta
        return start

next_value = counter(10)
print(next_value())
print(next_value(3))
~~~

~~~text
11
14
~~~

The second call starts at 11 because the first call updated the same captured variable.

## Type descriptors and packed data

The numeric descriptors are i8, i16, i32, i64, u8, u16, u32, u64, f32 and f64. Other descriptors include bool, char, string, array, dict, table, function, range, packed, module, ptr, cstring and void. Type returns a descriptor. Convert applies the selected representation, with checked bounds for narrowing and no fractional loss on an integer conversion. Arithmetic returns results at the default width of the promoted kind.

Create accepts a packed scalar descriptor and an element count, or a dictionary layout and an optional count. A dictionary defines fields in insertion order. Layout dictionaries can contain nested layouts and scalar descriptors. Layouts use the host C ABI's scalar alignment and trailing padding. Each layout is frozen when storage is created.

Use `binary.layout(fields[, packing])` to reuse a frozen record descriptor and optionally cap field alignment. The cap is a power of two. `binary.fixed(element, count)` describes an inline, fixed-length array and can appear as a record field or an element of another layout. Its count is positive and its storage has no per-element object overhead. Fixed arrays allow element updates and reject resizing.

An owning packed array can grow. A record selected from it is a view of the selected element. Nested record access and packed slicing also create views. A view keeps the allocation alive and follows buffer relocation during growth. Removal invalidates existing views. Native pointers obtained through ffi.address pin the buffer until the pointer is released. A borrowed C pointer from atom_packed_bytes is valid until the host performs an operation that relocates or invalidates storage.

The [complete descriptor table](#built-in-type-descriptor-table) lists storage widths, resource tags and conversion options. `type(value)` returns a built-in descriptor, while a frozen layout produced by `binary.layout` or `binary.fixed` describes a particular structure. These are first-class values. Atom remains dynamically typed. For example, a packed `f32` slot always stores `f32`, while the variable holding the record can later hold a string.

Integer conversion accepts numeric values and base-10 numeric text. Integer targets reject fractions and out-of-range values. Floating conversion can round integers and f64 values to the target precision. Casting finite values to f32 checks the maximum finite magnitude. Infinity and NaN can come from runtime arithmetic or the math module. Conversion from text to floating point requires a finite parse. Character conversion accepts a signed integer scalar value or one scalar of text. `convert(bool, value)` applies truthiness. `convert(string, value)` uses Atom's display formatting. For other built-in descriptors, conversion is supported when the input already has the destination descriptor.

Packable scalar fields use the corresponding native C integer/float width and alignment, one byte for bool and a 32-bit scalar for char. Record fields are laid out in declaration order. Each starts at the next aligned offset, and the record size is rounded up to its maximum alignment. The resulting size is the stride of records in an owning array. A packing cap limits field alignment for its record level. Nested fields retain their defined internal layouts. Empty and cyclic layouts raise errors. Field names are text. Layouts can only contain packable scalar descriptors, record layouts or fixed arrays.

A packed scalar creation with no count gives a zero scalar. A packed array count is the initial length and is zero-initialized. A record created without a count is one record with all byte fields initialized to zero. Set fields by assignment. Assigning a compound field or array element requires matching packed layout bytes, including the correct fixed-array length. Text field assignment can convert only into supported scalar types. Indexed access checks bounds. Plain dictionary field initialization does not implicitly create packed subrecords.

Element and nested views share and keep the owning storage alive. Taking a view does not pin the memory. Adding elements can relocate the buffer. Existing views follow relocation. Removal shifts storage and invalidates old views. Direct native borrowing is limited to a synchronous call, or to the documented lifetime of the host C pointer. An explicit FFI pin blocks removal and growth that would move storage while pinned. `copy(packed)` creates independent storage. When serializing portable file formats, choose explicit endianness and field order rather than depending on host padding.

Use a nested layout when a field contains several values that belong together. The rectangle below stores its origin as a pair of coordinates.

~~~atom
use binary

vec2 = binary.layout({x = f32, y = f32})
rect = binary.layout({origin = vec2, width = f32, height = f32})
area = create(rect)
area.origin.x = 10.5
print(area.origin.x)
~~~

~~~text
10.5
~~~

Use an array of records when each item needs the same fields. This pixel layout stores four unsigned bytes per pixel. Assigning through `pixel` also updates `pixels[3]` because both refer to the same storage.

~~~atom
use binary

color = binary.layout({r = u8, g = u8, b = u8, a = u8})
pixels = create(color, 8 * 8)
pixel = pixels[3]
pixel.a = 255
print(binary.stride(color))
print(pixels[3].a)
~~~

~~~text
4
255
~~~

Use a flat packed array when each entry holds a single value. Multiply the row by the number of columns, then add the column to get an index.

~~~atom
tile_columns = 12
tiles = create(u16, tile_columns * 8)
tiles[2 * tile_columns + 4] = 7
print(tiles[28])
~~~

~~~text
7
~~~

Use a fixed array as a field when the item count is part of the layout. Each frame here has exactly two signed 16-bit samples.

~~~atom
use binary

frame = binary.layout({channels = binary.fixed(i16, 2)})
audio = create(frame, 480)
audio[0].channels[0] = 1200
audio[0].channels[1] = -1200
print(audio[0].channels[1])
~~~

~~~text
-1200
~~~

## Exceptions

Throw accepts any Atom value. A catch binds the thrown value or the message of a runtime exception. Try can have catch, finally, or both. Finally runs after a successful try, after a catchable error, and as control leaves through return, break or continue. Execution limits, interruption and other hard failures such as allocation failure can bypass script handlers. `catch` handles thrown values and runtime exceptions. Runtime diagnostics include source locations and a stack trace.

A catch receives the thrown Atom value as-is, including a dictionary or null. Runtime-generated exceptions carry text. Use a `finally` block for closing a file, socket, process, database or native library that was successfully opened. An error in a called function or a module's initialization can propagate to an enclosing handler. A failed import is removed from the initialization cache. Syntax or compilation failure while loading a module ends execution with the corresponding compiler status. Coroutine errors propagate from `task.resume`. A failed worker becomes a runtime error from `task.wait` using the worker diagnostic message and trace. FFI errors from a synchronous Atom callback are reported after the C call returns. An invalid native signature can crash or corrupt the process outside Atom's error mechanism.

~~~atom
use fs
filename = fs.temporary_file()
try:
    handle = fs.open(filename, 'w+')
    try:
        write(handle, 'café')
        fs.seek(handle, 0)
        assert(read(handle) == 'café')
    finally:
        fs.close(handle)
finally:
    fs.remove(filename)
~~~

## Modules and projects

`use math` loads a registered module and binds it as `math`. `use math as m` binds the same module as `m`. A quoted import requires an alias. Explicit relative paths begin with `./` or `../` and resolve from the importing file. An unqualified quoted path first looks next to the importer, then searches the module directories in order. Absolute paths are resolved directly. Supply explicit file extensions in paths.

Put reusable code in its own file when several parts of your program need it. Save this as `greeting.atom`.

~~~atom
export func hello(name):
    return 'Hello, {name}!'
~~~

In the same directory, save this as `app.atom`.

~~~atom
use './greeting.atom' as greeting
print(greeting.hello('Ada'))
~~~

Run `atom run app.atom`.

~~~text
Hello, Ada!
~~~

The `export` keyword makes `hello` available to the other file. The importer calls it through the module name after `as`.

`export func`, `export const` and `export name = expression` publish top-level bindings. Export captures the value at the point the declaration or assignment runs. Rebinding a mutable name later does not replace that export automatically. Mutating a collection exported by reference is visible through the namespace. Other bindings are private. A module's exports are read-only from Atom. A file module is cached by canonical filename per VM after initialization. Circular imports during initialization raise an error. A return inside an imported module ends initialization and the importer receives the exports.

Use repeated `--module-path DIRECTORY` flags and optionally `--project FILE` with `run`, `build`, `emit-c` and `publish`. CLI directories precede project directories. Explicit CLI paths are relative to the working directory. Project entries are relative to the configuration file. The file consists of blank lines, whole-line `#` comments and `module_path = DIRECTORY` entries. Directory values are unquoted. For a `project.conf` alongside an `app.atom`, this makes `lib/report.atom` available as `use 'report.atom' as report`.

~~~ini
# Project-relative lookup
module_path = lib
~~~

See [Multi-file application](#multi-file-application) for a runnable example. The packagers walk the bytecode import declarations, recursively include file modules and embed named resources supplied by `--resource NAME=FILE`. An embedded application retrieves them through `resource.read`. Dynamic libraries loaded with `ffi.load` or `ffi.extension` have platform loader rules and are distributed as separate dependencies. An embedding host supplies its own source and resource loaders.

## Garbage collection and native ownership

Atom uses the conservative Boehm-Demers-Weiser collector. Heap objects include strings, collections, closures, modules, packed storage and the managed parts of handles. Cycles are collectible once unreachable. Conservative scanning can retain objects through apparent references on a native stack. A weak accessor can therefore still return its target after explicit collection. `runtime.memory()` reports process-wide collector statistics and `runtime.collect()` requests collection.

A C host roots managed values it holds in native heap memory or across calls with `atom_root_new`. Release each root when finished. Atom-managed packed memory needs a live value or root as long as C accesses it. Hold a pinned FFI address for a native API that stores a pointer to packed storage. Use the acquisition and release functions documented for files, sockets, processes, database connections, native allocations, callbacks and libraries. Any collector finalizer is a fallback without deterministic release timing. A foreign pointer returned by a C function is generally borrowed and has the lifetime defined by that API.

An embedding host can set a process-wide collector heap limit with `atom_set_heap_limit` and a separate managed allocation budget for each VM with `AtomConfig.heap_limit`. Zero disables the corresponding limit. Per-VM accounting includes headers and charges a shared allocation to its original VM, covering managed allocations rather than all process memory. Workers inherit the limit and are charged independently. Atom attempts collection before rejecting an allocation over the per-VM limit.

~~~atom
use runtime
first = {}
first.loop = first
probe = runtime.weak(first)
assert(probe() == first)
first = null
runtime.collect()
print(runtime.memory().collections)
~~~

## Coroutines and workers

A coroutine runs cooperatively in its caller's VM. Create it with `create(coroutine, function, ...arguments)`. Each `task.resume` runs to the next `yield` or the final return and returns that value. A bare yield passes null. A nested Atom function can yield, subject to native call and module initialization boundaries. An unhandled error makes the coroutine failed. Resume only ready or suspended coroutines. Cancellation unwinds suspended `finally` blocks, skips catches and skips normal statements after the suspension. A running coroutine cannot be cancelled through its own handle.

A worker runs on a native thread in an isolated VM. Mutable arguments, transferable captures and results cross as copies, with cycles and aliases preserved within each copied graph. Built-in modules can be resolved in the worker when configured. Native functions, live FFI resources, files, sockets and other VM-owned handles cannot be transferred. A channel is a shared FIFO queue with copied message values. A worker may open its own permitted resources. File/network permissions and limits are inherited. Process control and FFI are restricted to the original VM. Cancel requests cooperative interruption. The VM cancels and joins outstanding workers on teardown.

`task.wait` waits for workers and timer/I/O tasks. Its optional timeout uses seconds. Timeout can be handled while leaving the task available for a later wait. `task.after` creates a timer that returns null. `task.read` and `task.write` perform file work in background VMs. `task.parallel` and `task.group` collect results in input order. For a bounded producer and consumer, close the channel to signal end of input, and drain queued messages before treating it as finished. See the [task API](#stdlib-task) and [worker example](#multithreaded-worker-application).

## Core functions

<a id="universal-core-api"></a>

These functions are available in every Atom program without an import. Square brackets in a signature mark optional arguments. An ellipsis marks extra positional arguments.

| Jump to a group | Jump to a function |
| --- | --- |
| [Collections and indexing](#collections-and-indexing) | [`get`](#get), [`set`](#set), [`add`](#add), [`remove`](#remove), [`find`](#find), [`count`](#count), [`copy`](#copy), [`clear`](#clear) |
| [Types and storage](#types-and-storage) | [`create`](#create), [`convert`](#convert), [`type`](#type) |
| [I/O and checks](#io-and-checks) | [`read`](#read), [`write`](#write), [`print`](#print), [`assert`](#assert) |

### Collections and indexing

#### `get`

**Signature**

`get(value, key[, fallback])`

**Description**

Reads an element or field using indexed access.

**Parameters**

A table-backed value and key, packed value and index/field, text and signed scalar index or range, or a native library and bound/exported member name. The fallback form requires array, dict, table or module.

**Returns**

The selected value, a slice, or the fallback for an absent key. A stored null is returned as null.

**Behavior**

Leaves the source unchanged. Indexing a dictionary function leaves it unbound. Packed record and slice access can return a live view.

**Errors**

Bad receiver or index, bounds violations without a table fallback, invalid packed view, or closed library or unresolved library member.

**Example**

~~~atom
assert(get({price = null}, 'price', 5) == null)
assert(get([1], 9, 0) == 0)
~~~

#### `set`

**Signature**

`set(collection, key, value)`

**Description**

Sets an element or field.

**Parameters**

Mutable ordinary collection or packed value, an appropriate key, and a replacement value.

**Returns**

The input replacement, even when storage coerces a packed scalar.

**Behavior**

Mutates the receiver. An array key selects an existing index. A hybrid can extend or store a sparse key. Packed assignment writes converted bytes.

**Errors**

Out-of-bounds array/packed index, invalid key or layout, failed scalar conversion, or read-only receiver.

**Example**

~~~atom
a = [0]
assert(set(a, 0, 9) == 9 and a[0] == 9)
~~~

#### `add`

**Signature**

`add(target, value)` or `add(target, key, value)`

**Description**

Appends, inserts, stores or concatenates.

**Parameters**

Two arguments accept text plus text, or an array, hybrid or growable packed array plus a value. Three arguments accept a mutable collection, key and value. An array insertion index is signed and can equal its length.

**Returns**

The mutated collection or the new concatenated string.

**Behavior**

Array insertion shifts later elements. Other three-argument forms use indexed assignment. Two-argument text addition is immutable.

**Errors**

Invalid receiver or operands, out-of-range insertion, packed conversion failure or inability to grow pinned or fixed storage.

**Example**

~~~atom
a = [1, 3]
add(a, 1, 2)
add(a, 4)
assert(a[1] == 2 and add('a', 'b') == 'ab')
~~~

#### `remove`

**Signature**

`remove(collection, key)`

**Description**

Deletes an entry or removes a positional element.

**Parameters**

Mutable array, dictionary, hybrid or growable owning packed array, and a key or index.

**Returns**

The old value. Missing associative keys return null. A removed packed compound element has independent storage.

**Behavior**

Later dense elements shift down. Packed removal invalidates existing views.

**Errors**

Out-of-bounds positional index, unsupported receiver, or pinned/fixed/borrowed packed sequence.

**Example**

~~~atom
a = [1, 2]
assert(remove(a, 0) == 1 and a[0] == 2)
~~~

#### `find`

**Signature**

`find(iterable, value)`

**Description**

Finds the first matching value by Atom equality.

**Parameters**

Any iterable and any value to search for.

**Returns**

Matching key or index, or null.

**Behavior**

Uses ordinary iteration order and performs no writes. A matching dictionary key can itself be null.

**Errors**

Noniterable input or invalid packed view.

**Example**

~~~atom
assert(find({first = 2, last = 2}, 2) == 'first')
~~~

#### `count`

**Signature**

`count(value)`

**Description**

Counts the elements of a value.

**Parameters**

Ordinary collections or modules, text, range, or packed value.

**Returns**

Integer count, using u64 when the count exceeds i64. Text counts scalars, records count fields, and packed arrays count elements.

**Behavior**

Reads the value without mutation.

**Errors**

Unsupported value or invalid packed view.

**Example**

~~~atom
assert(count('é🐈') == 2 and count(2..5) == 3)
~~~

#### `copy`

**Signature**

`copy(value[, deep])`

**Description**

Copies an ordinary collection or packed value.

**Parameters**

Any value, and optional boolean deep flag, default false.

**Returns**

A new collection or packed storage, or the original value for other types including modules and functions.

**Behavior**

Shallow ordinary copies retain nested references. Deep copies recurse through keys and values and preserve cycles and aliases. A packed copy owns its bytes.

**Errors**

Excessive nesting, invalid packed view or allocation failure.

**Example**

~~~atom
a = {}
a.link = a
b = copy(a, true)
assert(b != a and b.link == b)
~~~

#### `clear`

**Signature**

`clear(value)`

**Description**

Empties an ordinary collection, zeroes packed storage or produces empty text.

**Parameters**

Mutable ordinary collection, packed value, char or string.

**Returns**

The same collection or packed value, or an empty string.

**Behavior**

Packed values keep their shape and number of entries. Clearing a view updates its owner's selected region. Text is immutable.

**Errors**

Read-only or unsupported value, or invalid packed view.

**Example**

~~~atom
a = [1]
assert(clear(a) == a and count(a) == 0)
~~~

### Types and storage

#### `create`

**Signature**

`create(descriptor[, count])` or `create(coroutine, entry, ...arguments)`

**Description**

Creates zero-initialized packed data, a mutable collection, or a coroutine.

**Parameters**

Use array, dict or table alone, a packable scalar or layout with optional nonnegative signed count, or coroutine plus a script function and positional arguments.

**Returns**

An empty collection, zero scalar, record/fixed value, packed array, or ready coroutine.

**Behavior**

Each storage creation owns its allocation. A supplied layout dictionary is resolved at creation. Coroutine code starts on resume.

**Errors**

Unsupported descriptor, invalid size/layout, or unsupported coroutine entry.

**Example**

~~~atom
p = create({x = f32}, 2)
assert(p[1].x == 0 and count(create(array)) == 0)
~~~

#### `convert`

**Signature**

`convert(descriptor, value)`

**Description**

Converts or checks a runtime representation.

**Parameters**

A built-in descriptor and a value. See the type descriptor table for accepted conversions.

**Returns**

The converted value, or the original for an identity conversion.

**Behavior**

Numeric conversion checks range and integer exactness. Converting to string uses Atom's display representation.

**Errors**

Invalid numeric text, incompatible descriptor, out-of-range value or fractional integer conversion.

**Example**

~~~atom
assert(type(convert(u16, '255')) == u16)
~~~

#### `type`

**Signature**

`type(value)`

**Description**

Reports the runtime type descriptor.

**Parameters**

Any value.

**Returns**

A built-in descriptor value, including the stored width for a numeric value.

**Behavior**

Reads the value. Use type(type(value)) for the descriptor's own type.

**Errors**

Incorrect arity.

**Example**

~~~atom
assert(type('A') == char and type('Atom') == string)
~~~

### I/O and checks

#### `read`

**Signature**

`read(source[, option])`

**Description**

Reads a path, handle, socket or channel.

**Parameters**

Path plus optional 'r', 'rb' or nonnegative signed byte limit. Open file plus optional nonnegative signed byte limit. Socket plus optional positive signed byte limit, using the socket timeout. Channel plus optional timeout. Requires the libuv build.

**Returns**

File text or packed bytes, TCP bytes, UDP packet dictionary, or a channel message. Closed, drained channel reads return null.

**Behavior**

Blocks as applicable and advances a file, consumes socket data or dequeues one message. A path read opens and closes its file internally. File reads without a byte limit read to EOF. At EOF an open file returns the empty value for its text or binary mode.

**Errors**

Host permission, invalid handle or limit, decode failure, I/O error or timeout.

**Example**

~~~atom
use fs
p = fs.temporary_file()
try:
    write(p, 'Atom')
    assert(read(p) == 'Atom')
finally:
    fs.remove(p)
~~~

#### `write`

**Signature**

`write(destination, value[, timeout])`

**Description**

Writes to a path, file, socket or channel.

**Parameters**

Text path, live writable file, connected socket, or channel. Use text for a text-mode file. Binary file handles, paths and sockets accept text or a packed value's bytes. Channel value must be transferable. Optional timeout is supported for channels. Sockets use their configured timeout. Requires libuv.

**Returns**

Unsigned byte count for byte destinations, or true after channel send.

**Behavior**

A path write replaces the file and closes it. A handle keeps its open mode and advances. A socket sends bytes. A channel enqueues a copy.

**Errors**

Permission, closed or incompatible handle, I/O failure, timeout, or nontransferable message.

**Example**

~~~atom
use task
q = task.channel()
assert(write(q, 7) and read(q) == 7)
task.close(q)
~~~

#### `print`

**Signature**

`print(...values)`

**Description**

Writes a line to the host console.

**Parameters**

Zero or more Atom values.

**Returns**

Null.

**Behavior**

Formats values left to right, with spaces between them and a trailing newline.

**Errors**

Host output disabled, write callback failure or allocation failure.

**Example**

~~~atom
print('Atom', 17)
~~~

#### `assert`

**Signature**

`assert(condition[, error])`

**Description**

Checks a value's truthiness.

**Parameters**

Any condition value, and an optional thrown value. Default error text is 'assertion failed'.

**Returns**

The same condition value when truthy.

**Behavior**

The arguments are evaluated normally before the call.

**Errors**

Throws the supplied value or the default error when condition is false or null.

**Example**

~~~atom
assert(count([1]) == 1, 'expected one item')
~~~


## Standard library

Import modules by name with `use`. A module's examples are complete programs unless the example identifies a file, executable or other resource to prepare first. Durations are in seconds unless a signature states another unit. A `bytes` parameter means a packed `u8` array unless its entry explicitly also accepts text. A `text` parameter accepts characters and strings unless a narrower representation is stated. Functions return null on success if specified in the reference. Error descriptions supplement the usual arity, type and allocation checks. Native resource handles belong to the VM that acquired them.

<a id="stdlib-math"></a>

### `math`

Numbers accept signed, unsigned and floating representations. Transcendental functions use binary64 and angles are in radians. The read-only `f64` constants are `pi` (π), `tau` (2π), `e` (Euler's number), `inf` (positive infinity) and `nan` (quiet NaN). Use `-math.inf` for negative infinity and `math.isnan` to detect NaN.

~~~atom
use math
assert(math.tau == 2 * math.pi and math.abs(math.e - math.exp(1)) < 0.000001)
assert(math.isinf(math.inf) and math.isnan(math.nan))
~~~

<a id="math-abs"></a>

#### `math.abs`

**Signature**

`math.abs(x)`

**Description**

Computes the magnitude.

**Parameters**

One number.

**Returns**

f64.

**Behavior**

Converts x to binary64. Large integers can round.

**Errors**

Requires a number.

**Example**

~~~atom
use math
assert(math.abs(-3) == 3.0)
~~~

<a id="math-floor"></a>

#### `math.floor`

**Signature**

`math.floor(x)`

**Description**

Rounds toward negative infinity.

**Parameters**

One number.

**Returns**

Integral-valued f64 for finite input.

**Behavior**

Uses the C math operation.

**Errors**

Requires a number.

**Example**

~~~atom
use math
assert(math.floor(-1.2) == -2.0)
~~~

<a id="math-ceil"></a>

#### `math.ceil`

**Signature**

`math.ceil(x)`

**Description**

Rounds toward positive infinity.

**Parameters**

One number.

**Returns**

Integral-valued f64 for finite input.

**Behavior**

Uses the C math operation.

**Errors**

Requires a number.

**Example**

~~~atom
use math
assert(math.ceil(-1.2) == -1.0)
~~~

<a id="math-round"></a>

#### `math.round`

**Signature**

`math.round(x)`

**Description**

Rounds to the nearest integer, with halfway cases away from zero.

**Parameters**

One number.

**Returns**

Integral-valued f64 for finite input.

**Behavior**

Uses the C math operation.

**Errors**

Requires a number.

**Example**

~~~atom
use math
assert(math.round(-1.5) == -2.0)
~~~

<a id="math-trunc"></a>

#### `math.trunc`

**Signature**

`math.trunc(x)`

**Description**

Drops the fractional part toward zero.

**Parameters**

One number.

**Returns**

Integral-valued f64 for finite input.

**Behavior**

Uses the C math operation.

**Errors**

Requires a number.

**Example**

~~~atom
use math
assert(math.trunc(-1.8) == -1.0)
~~~

<a id="math-sqrt"></a>

#### `math.sqrt`

**Signature**

`math.sqrt(x)`

**Description**

Computes a square root.

**Parameters**

One number.

**Returns**

f64. Negative finite inputs yield NaN.

**Behavior**

Uses the C math operation.

**Errors**

Requires a number.

**Example**

~~~atom
use math
assert(math.sqrt(9) == 3.0)
~~~

<a id="math-cbrt"></a>

#### `math.cbrt`

**Signature**

`math.cbrt(x)`

**Description**

Computes the real cube root.

**Parameters**

One number.

**Returns**

f64.

**Behavior**

Accepts negative input.

**Errors**

Requires a number.

**Example**

~~~atom
use math
assert(math.abs(math.cbrt(-8) + 2) < 0.000001)
~~~

<a id="math-sin"></a>

#### `math.sin`

**Signature**

`math.sin(x)`

**Description**

Computes sine.

**Parameters**

One angle in radians.

**Returns**

f64.

**Behavior**

Uses the C math operation.

**Errors**

Requires a number.

**Example**

~~~atom
use math
assert(math.sin(0) == 0)
~~~

<a id="math-cos"></a>

#### `math.cos`

**Signature**

`math.cos(x)`

**Description**

Computes cosine.

**Parameters**

One angle in radians.

**Returns**

f64.

**Behavior**

Uses the C math operation.

**Errors**

Requires a number.

**Example**

~~~atom
use math
assert(math.cos(0) == 1)
~~~

<a id="math-tan"></a>

#### `math.tan`

**Signature**

`math.tan(x)`

**Description**

Computes tangent.

**Parameters**

One angle in radians.

**Returns**

f64.

**Behavior**

Uses the C math operation.

**Errors**

Requires a number.

**Example**

~~~atom
use math
assert(math.tan(0) == 0)
~~~

<a id="math-asin"></a>

#### `math.asin`

**Signature**

`math.asin(x)`

**Description**

Computes inverse sine.

**Parameters**

One number, with real domain from -1 through 1.

**Returns**

f64 radians, or NaN outside the domain.

**Behavior**

Uses the C math operation.

**Errors**

Requires a number.

**Example**

~~~atom
use math
assert(math.asin(0) == 0)
~~~

<a id="math-acos"></a>

#### `math.acos`

**Signature**

`math.acos(x)`

**Description**

Computes inverse cosine.

**Parameters**

One number, with real domain from -1 through 1.

**Returns**

f64 radians, or NaN outside the domain.

**Behavior**

Uses the C math operation.

**Errors**

Requires a number.

**Example**

~~~atom
use math
assert(math.acos(1) == 0)
~~~

<a id="math-atan"></a>

#### `math.atan`

**Signature**

`math.atan(x)`

**Description**

Computes inverse tangent.

**Parameters**

One number.

**Returns**

Principal f64 angle in radians.

**Behavior**

Uses the C math operation.

**Errors**

Requires a number.

**Example**

~~~atom
use math
assert(math.atan(0) == 0)
~~~

<a id="math-atan2"></a>

#### `math.atan2`

**Signature**

`math.atan2(y, x)`

**Description**

Computes the angle of a vector using both coordinates.

**Parameters**

Numeric y followed by numeric x.

**Returns**

f64 radians.

**Behavior**

Retains quadrant information.

**Errors**

Requires two numbers.

**Example**

~~~atom
use math
assert(math.atan2(0, 1) == 0)
~~~

<a id="math-sinh"></a>

#### `math.sinh`

**Signature**

`math.sinh(x)`

**Description**

Computes hyperbolic sine.

**Parameters**

One number.

**Returns**

f64.

**Behavior**

May overflow to infinity.

**Errors**

Requires a number.

**Example**

~~~atom
use math
assert(math.sinh(0) == 0)
~~~

<a id="math-cosh"></a>

#### `math.cosh`

**Signature**

`math.cosh(x)`

**Description**

Computes hyperbolic cosine.

**Parameters**

One number.

**Returns**

f64.

**Behavior**

May overflow to infinity.

**Errors**

Requires a number.

**Example**

~~~atom
use math
assert(math.cosh(0) == 1)
~~~

<a id="math-tanh"></a>

#### `math.tanh`

**Signature**

`math.tanh(x)`

**Description**

Computes hyperbolic tangent.

**Parameters**

One number.

**Returns**

f64.

**Behavior**

Uses the C math operation.

**Errors**

Requires a number.

**Example**

~~~atom
use math
assert(math.tanh(0) == 0)
~~~

<a id="math-log"></a>

#### `math.log`

**Signature**

`math.log(x)`

**Description**

Computes the natural logarithm.

**Parameters**

One number.

**Returns**

f64, with negative infinity at zero and NaN for negative inputs.

**Behavior**

Uses the C math operation.

**Errors**

Requires a number.

**Example**

~~~atom
use math
assert(math.log(1) == 0)
~~~

<a id="math-log2"></a>

#### `math.log2`

**Signature**

`math.log2(x)`

**Description**

Computes the base-two logarithm.

**Parameters**

One number.

**Returns**

f64, with negative infinity at zero and NaN for negative inputs.

**Behavior**

Uses the C math operation.

**Errors**

Requires a number.

**Example**

~~~atom
use math
assert(math.log2(8) == 3)
~~~

<a id="math-log10"></a>

#### `math.log10`

**Signature**

`math.log10(x)`

**Description**

Computes the base-ten logarithm.

**Parameters**

One number.

**Returns**

f64, with negative infinity at zero and NaN for negative inputs.

**Behavior**

Uses the C math operation.

**Errors**

Requires a number.

**Example**

~~~atom
use math
assert(math.log10(100) == 2)
~~~

<a id="math-exp"></a>

#### `math.exp`

**Signature**

`math.exp(x)`

**Description**

Computes e raised to x.

**Parameters**

One number.

**Returns**

f64.

**Behavior**

May overflow to infinity or underflow toward zero.

**Errors**

Requires a number.

**Example**

~~~atom
use math
assert(math.exp(0) == 1)
~~~

<a id="math-min"></a>

#### `math.min`

**Signature**

`math.min(first, ...rest)`

**Description**

Selects the smallest number.

**Parameters**

At least one number.

**Returns**

Selected original value, first on ties.

**Behavior**

Uses exact cross-representation numeric comparison. A single NaN passes through.

**Errors**

Compared values must be ordered numbers.

**Example**

~~~atom
use math
assert(type(math.min(convert(u8, 1), 2)) == u8)
~~~

<a id="math-max"></a>

#### `math.max`

**Signature**

`math.max(first, ...rest)`

**Description**

Selects the largest number.

**Parameters**

At least one number.

**Returns**

Selected original value, first on ties.

**Behavior**

Uses exact cross-representation numeric comparison. A single NaN passes through.

**Errors**

Compared values must be ordered numbers.

**Example**

~~~atom
use math
assert(math.max(1, 3, 2) == 3)
~~~

<a id="math-clamp"></a>

#### `math.clamp`

**Signature**

`math.clamp(x, low, high)`

**Description**

Restricts x to an inclusive interval.

**Parameters**

Three ordered numbers with low <= high.

**Returns**

One of the three original values.

**Behavior**

Returns x when already within bounds.

**Errors**

Unordered input or reversed bounds.

**Example**

~~~atom
use math
assert(math.clamp(9, 0, 4) == 4)
~~~

<a id="math-lerp"></a>

#### `math.lerp`

**Signature**

`math.lerp(a, b, t)`

**Description**

Computes a weighted interpolation.

**Parameters**

Three numbers.

**Returns**

f64.

**Behavior**

Uses a * (1 - t) + b * t. Allows extrapolation.

**Errors**

Requires numeric operands.

**Example**

~~~atom
use math
assert(math.lerp(2, 6, 0.25) == 3)
~~~

<a id="math-sign"></a>

#### `math.sign`

**Signature**

`math.sign(x)`

**Description**

Reports the sign.

**Parameters**

One ordered number.

**Returns**

i64 -1, 0 or 1.

**Behavior**

Both signs of zero return 0.

**Errors**

NaN or nonnumeric input.

**Example**

~~~atom
use math
assert(math.sign(-0.5) == -1)
~~~

<a id="math-isnan"></a>

#### `math.isnan`

**Signature**

`math.isnan(x)`

**Description**

Tests for NaN.

**Parameters**

One number.

**Returns**

Boolean.

**Behavior**

Uses floating classification.

**Errors**

Requires a number.

**Example**

~~~atom
use math
assert(math.isnan(math.nan))
~~~

<a id="math-isinf"></a>

#### `math.isinf`

**Signature**

`math.isinf(x)`

**Description**

Tests for positive or negative infinity.

**Parameters**

One number.

**Returns**

Boolean.

**Behavior**

Uses floating classification.

**Errors**

Requires a number.

**Example**

~~~atom
use math
assert(math.isinf(-math.inf))
~~~

<a id="math-isfinite"></a>

#### `math.isfinite`

**Signature**

`math.isfinite(x)`

**Description**

Tests whether a number is finite.

**Parameters**

One number.

**Returns**

Boolean.

**Behavior**

Uses floating classification.

**Errors**

Requires a number.

**Example**

~~~atom
use math
assert(math.isfinite(42))
~~~

<a id="stdlib-text"></a>

### `text`

Unicode operations treat a char as one scalar and a string as a sequence of scalars. Case mappings use simple per-scalar mappings. Literal pattern operations do not normalize text. `match` is conditional on `ATOM_WITH_REGEX`.

<a id="text-upper"></a>

#### `text.upper`

**Signature**

`text.upper(value)`

**Description**

Converts scalars to their simple uppercase mappings.

**Parameters**

Text.

**Returns**

String.

**Behavior**

Allocates text and leaves the input alone.

**Errors**

Invalid argument type.

**Example**

~~~atom
use text
assert(text.upper('café') == 'CAFÉ')
~~~

<a id="text-lower"></a>

#### `text.lower`

**Signature**

`text.lower(value)`

**Description**

Converts scalars to their simple lowercase mappings.

**Parameters**

Text.

**Returns**

String.

**Behavior**

Allocates text and leaves the input alone.

**Errors**

Invalid argument type.

**Example**

~~~atom
use text
assert(text.lower('CAFÉ') == 'café')
~~~

<a id="text-trim"></a>

#### `text.trim`

**Signature**

`text.trim(value)`

**Description**

Removes leading and trailing Unicode whitespace.

**Parameters**

Text.

**Returns**

String.

**Behavior**

Interior whitespace is preserved.

**Errors**

Invalid argument type.

**Example**

~~~atom
use text
assert(text.trim('  café\n') == 'café')
~~~

<a id="text-starts"></a>

#### `text.starts`

**Signature**

`text.starts(value, prefix)`

**Description**

Tests a literal prefix.

**Parameters**

Two text values. The prefix may be empty.

**Returns**

Boolean.

**Behavior**

Compares UTF-8 bytes.

**Errors**

Invalid argument type.

**Example**

~~~atom
use text
assert(text.starts('café', 'ca'))
~~~

<a id="text-ends"></a>

#### `text.ends`

**Signature**

`text.ends(value, suffix)`

**Description**

Tests a literal suffix.

**Parameters**

Two text values. The suffix may be empty.

**Returns**

Boolean.

**Behavior**

Compares UTF-8 bytes.

**Errors**

Invalid argument type.

**Example**

~~~atom
use text
assert(text.ends('café', 'fé'))
~~~

<a id="text-split"></a>

#### `text.split`

**Signature**

`text.split(value, separator)`

**Description**

Splits on nonoverlapping literal separators.

**Parameters**

Text and nonempty separator text.

**Returns**

Array of strings including empty segments.

**Behavior**

Reads its input without mutation.

**Errors**

Empty separator or invalid input type.

**Example**

~~~atom
use text
assert(count(text.split('a,,b,', ',')) == 4)
~~~

<a id="text-replace"></a>

#### `text.replace`

**Signature**

`text.replace(value, search, replacement)`

**Description**

Replaces each nonoverlapping literal match.

**Parameters**

Text, nonempty search text, and replacement text which may be empty.

**Returns**

String.

**Behavior**

New output, original text unchanged.

**Errors**

Empty search or invalid input type.

**Example**

~~~atom
use text
assert(text.replace('a cat', 'cat', 'dog') == 'a dog')
~~~

<a id="text-join"></a>

#### `text.join`

**Signature**

`text.join(iterable, separator)`

**Description**

Joins iterated text values.

**Parameters**

Iterable whose elements are text, and separator text.

**Returns**

String.

**Behavior**

Uses the input's iteration order.

**Errors**

Noniterable input or nontext element.

**Example**

~~~atom
use text
assert(text.join(['a', 'b'], '/') == 'a/b')
~~~

<a id="text-repeat"></a>

#### `text.repeat`

**Signature**

`text.repeat(value, count)`

**Description**

Repeats a value.

**Parameters**

Text and nonnegative signed count.

**Returns**

String.

**Behavior**

Allocates the repeated text.

**Errors**

Negative count or size overflow.

**Example**

~~~atom
use text
assert(text.repeat('é', 3) == 'ééé')
~~~

<a id="text-format"></a>

#### `text.format`

**Signature**

`text.format(template, ...values)`

**Description**

Formats values at positional {} markers.

**Parameters**

Text template, then one Atom value per placeholder.

**Returns**

String.

**Behavior**

Doubling braces emits literal braces. Escape opening brace characters in Atom literals before passing them to this function.

**Errors**

Malformed braces, too few or too many values.

**Example**

~~~atom
use text
assert(text.format('score: \{}', 3) == 'score: 3')
~~~

<a id="text-normalize"></a>

#### `text.normalize`

**Signature**

`text.normalize(value[, form])`

**Description**

Normalizes Unicode text.

**Parameters**

Text and optional form NFC (default), NFD, NFKC or NFKD.

**Returns**

String.

**Behavior**

Uses Unicode canonical or compatibility normalization.

**Errors**

Unrecognized form or normalization failure.

**Example**

~~~atom
use text
assert(text.normalize('e\u{301}') == 'é')
~~~

<a id="text-codepoint"></a>

#### `text.codepoint`

**Signature**

`text.codepoint(value)`

**Description**

Reads one scalar's Unicode code point.

**Parameters**

A char or one-scalar string.

**Returns**

i64 code point.

**Behavior**

Pairs with convert(char, number).

**Errors**

Empty text, more than one scalar, or wrong type.

**Example**

~~~atom
use text
assert(text.codepoint('🐈') == 128008)
~~~

<a id="text-valid-utf8"></a>

#### `text.valid_utf8`

**Signature**

`text.valid_utf8(value)`

**Description**

Tests for well-formed UTF-8.

**Parameters**

Text or a packed byte span.

**Returns**

Boolean.

**Behavior**

Atom text is already validated. Reads the packed span without mutation.

**Errors**

Unsupported type or invalid packed view.

**Example**

~~~atom
use text
use binary
assert(not text.valid_utf8(binary.unhex('eda080')))
~~~

<a id="text-match"></a>

#### `text.match`

**Signature**

`text.match(value, pattern)`

**Description**

Returns the first PCRE2 match and capturing groups.

**Parameters**

Subject text and UTF-8 regex pattern text. Requires regex support.

**Returns**

Array of strings/nulls starting with the full match, or null for no match.

**Behavior**

Unicode properties enabled. An unmatched optional capture is null.

**Errors**

Bad regex or match resource/complexity limit.

**Example**

~~~atom
use text
m = text.match('id=42', '([0-9]+)')
assert(m[1] == '42')
~~~

<a id="stdlib-collection"></a>

### `collection`

An iterable is an array, dictionary, hybrid table, module, text, range or packed sequence. These functions use the traversal rules in [Collections](#collections). Callbacks run in the current VM.

<a id="collection-sort"></a>

#### `collection.sort`

**Signature**

`collection.sort(iterable[, comparator])`

**Description**

Stably sorts iterated values.

**Parameters**

Iterable and optional function comparator(left, right) returning an ordered negative, zero or positive number. Default uses numeric or text ordering.

**Returns**

New array.

**Behavior**

Preserves the order of ties. Sorts a materialized copy of the entries.

**Errors**

Incomparable values, invalid comparator result or callback error.

**Example**

~~~atom
use collection
assert(collection.sort([3, 1, 2])[0] == 1)
~~~

<a id="collection-reverse"></a>

#### `collection.reverse`

**Signature**

`collection.reverse(iterable)`

**Description**

Reverses the iteration order.

**Parameters**

Any iterable.

**Returns**

New array.

**Behavior**

Keeps references to its elements.

**Errors**

Noniterable input or invalid view.

**Example**

~~~atom
use collection
assert(collection.reverse(1..4)[0] == 3)
~~~

<a id="collection-map"></a>

#### `collection.map`

**Signature**

`collection.map(iterable, callback)`

**Description**

Transforms each value.

**Parameters**

Iterable and callback(value).

**Returns**

New array of callback results.

**Behavior**

Calls once per iterated value.

**Errors**

Iteration or callback error.

**Example**

~~~atom
use collection
func square(n):
    return n * n
assert(collection.map(1..4, square)[2] == 9)
~~~

<a id="collection-filter"></a>

#### `collection.filter`

**Signature**

`collection.filter(iterable, callback)`

**Description**

Keeps entries whose callback result is truthy.

**Parameters**

Iterable and callback(value).

**Returns**

New array of the selected values.

**Behavior**

Retains original values and traversal order.

**Errors**

Iteration or callback error.

**Example**

~~~atom
use collection
func positive(n):
    return n > 0
assert(count(collection.filter([-1, 2], positive)) == 1)
~~~

<a id="collection-reduce"></a>

#### `collection.reduce`

**Signature**

`collection.reduce(iterable, callback, initial)`

**Description**

Folds values from left to right.

**Parameters**

Iterable, callback(accumulator, value), and initial accumulator of any type.

**Returns**

Last accumulator, or initial for empty input.

**Behavior**

Each callback return becomes the next accumulator.

**Errors**

Iteration or callback error.

**Example**

~~~atom
use collection
func sum(a, b):
    return a + b
assert(collection.reduce([1, 2, 3], sum, 0) == 6)
~~~

<a id="collection-merge"></a>

#### `collection.merge`

**Signature**

`collection.merge(first, second, ...rest)`

**Description**

Combines ordinary collections in argument order.

**Parameters**

At least two arrays, dictionaries or hybrid tables.

**Returns**

New collection. Homogeneous inputs retain their kind. Mixed input yields a hybrid.

**Behavior**

Appends sequence elements and applies associative keys. Later keys replace earlier values without moving their positions.

**Errors**

Unsupported inputs or invalid associative keys.

**Example**

~~~atom
use collection
assert(collection.merge({x = 1}, {x = 2}).x == 2)
~~~

<a id="collection-keys"></a>

#### `collection.keys`

**Signature**

`collection.keys(iterable)`

**Description**

Materializes the keys in traversal order.

**Parameters**

One iterable.

**Returns**

New array of keys.

**Behavior**

Sequential iteration starts with index zero.

**Errors**

Noniterable input or invalid view.

**Example**

~~~atom
use collection
assert(collection.keys({first = 1})[0] == 'first')
~~~

<a id="collection-values"></a>

#### `collection.values`

**Signature**

`collection.values(iterable)`

**Description**

Materializes values in traversal order.

**Parameters**

One iterable.

**Returns**

New array of values.

**Behavior**

Elements retain their reference identities.

**Errors**

Noniterable input or invalid view.

**Example**

~~~atom
use collection
assert(collection.values({first = 1})[0] == 1)
~~~

<a id="collection-contains"></a>

#### `collection.contains`

**Signature**

`collection.contains(collection, key)`

**Description**

Checks key presence.

**Parameters**

Array, dict, table or module, and a key.

**Returns**

Boolean.

**Behavior**

A stored null still counts as a present key.

**Errors**

Unsupported receiver.

**Example**

~~~atom
use collection
assert(collection.contains({x = null}, 'x'))
~~~

<a id="collection-unique"></a>

#### `collection.unique`

**Signature**

`collection.unique(iterable)`

**Description**

Collects the first occurrence of each value.

**Parameters**

One iterable.

**Returns**

New array.

**Behavior**

Uses Atom equality and preserves traversal order. Each NaN is retained.

**Errors**

Unsupported input, invalid view or allocation failure.

**Example**

~~~atom
use collection
assert(count(collection.unique([1, 1.0, 2])) == 2)
~~~

<a id="stdlib-binary"></a>

### `binary`

Packed spans are contiguous native bytes. `pack` and `unpack` accept the order strings `native` (default), `little` and `big`. Byte order is applied per scalar and preserves the layout's padding positions. When reading raw packed bytes, the span may come from any valid packed representation. Base64 exports require `ATOM_WITH_TLS`.

<a id="binary-size"></a>

#### `binary.size`

**Signature**

`binary.size(value_or_descriptor)`

**Description**

Measures a byte span or layout size.

**Parameters**

Packed value, supported scalar descriptor, layout dictionary or frozen layout.

**Returns**

Byte count as i64 or u64.

**Behavior**

For packed arrays, counts all bytes in the selected span.

**Errors**

Unsupported layout or invalid packed view.

**Example**

~~~atom
use binary
assert(binary.size(create(u16, 3)) == 6)
~~~

<a id="binary-align"></a>

#### `binary.align`

**Signature**

`binary.align(value_or_descriptor)`

**Description**

Reports native alignment.

**Parameters**

Packed value or supported descriptor/layout.

**Returns**

Alignment in bytes.

**Behavior**

Reads the element layout for packed arrays.

**Errors**

Invalid descriptor or record layout.

**Example**

~~~atom
use binary
assert(binary.align(u8) == 1)
~~~

<a id="binary-stride"></a>

#### `binary.stride`

**Signature**

`binary.stride(value_or_descriptor)`

**Description**

Reports element spacing.

**Parameters**

Packed value or supported descriptor/layout.

**Returns**

Stride in bytes including trailing padding.

**Behavior**

Uses one packed array element's layout size.

**Errors**

Invalid descriptor or record layout.

**Example**

~~~atom
use binary
assert(binary.stride(create(f64, 3)) == 8)
~~~

<a id="binary-offset"></a>

#### `binary.offset`

**Signature**

`binary.offset(value_or_descriptor, field)`

**Description**

Reports a record field's byte offset.

**Parameters**

Packed value or record layout, and a field name.

**Returns**

Integer byte offset.

**Behavior**

Uses the layout's alignment and packing cap.

**Errors**

Unknown field or invalid layout.

**Example**

~~~atom
use binary
assert(binary.offset({a = u8, b = u8}, 'b') == 1)
~~~

<a id="binary-view"></a>

#### `binary.view`

**Signature**

`binary.view(sequence, range)`

**Description**

Borrows a packed slice.

**Parameters**

Packed sequence and ordered, in-bounds half-open range.

**Returns**

Packed view.

**Behavior**

Shares storage with the source and follows relocation during growth. Removal invalidates prior views.

**Errors**

Wrong receiver, out-of-bounds range or invalidated view.

**Example**

~~~atom
use binary
a = create(u8, 4)
b = binary.view(a, 1..3)
b[0] = 7
assert(a[1] == 7)
~~~

<a id="binary-layout"></a>

#### `binary.layout`

**Signature**

`binary.layout(fields[, packing])`

**Description**

Freezes a reusable record layout.

**Parameters**

Nonempty dictionary whose text keys name fields and whose values describe their layouts, and optional positive power-of-two signed packing cap. Default uses natural alignment.

**Returns**

Layout value.

**Behavior**

Resolves nested definitions. The cap limits alignment of current fields. Nested layouts keep their own internal offsets.

**Errors**

Cyclic or empty layout, excessive nesting, invalid field types or packing.

**Example**

~~~atom
use binary
row = binary.layout({tag = u8, value = u32}, 1)
assert(binary.offset(row, 'value') == 1)
~~~

<a id="binary-fixed"></a>

#### `binary.fixed`

**Signature**

`binary.fixed(element, count)`

**Description**

Defines an inline fixed-length sequence.

**Parameters**

Packable descriptor/layout and positive signed count.

**Returns**

Layout value.

**Behavior**

Element stride comes from the element layout. Inline storage cannot resize.

**Errors**

Invalid layout, count or size overflow.

**Example**

~~~atom
use binary
record = create({color = binary.fixed(u8, 4)})
record.color[3] = 255
assert(count(record.color) == 4)
~~~

<a id="binary-pack"></a>

#### `binary.pack`

**Signature**

`binary.pack(descriptor, value[, order])`

**Description**

Serializes one scalar, record or fixed array.

**Parameters**

Packable descriptor/layout, convertible scalar or matching packed compound value, and optional byte order.

**Returns**

New packed u8 bytes.

**Behavior**

Recursively writes scalar bytes and zeroes record padding.

**Errors**

Invalid order/layout, failed conversion, mismatched packed shape or invalid view.

**Example**

~~~atom
use binary
assert(binary.hex(binary.pack(u16, 258, 'big')) == '0102')
~~~

<a id="binary-unpack"></a>

#### `binary.unpack`

**Signature**

`binary.unpack(descriptor, bytes[, order])`

**Description**

Reads a scalar or compound value from a packed byte span.

**Parameters**

Packable descriptor, packed span exactly the layout size, optional byte order.

**Returns**

Scalar with target representation or independent packed compound value.

**Behavior**

Uses the descriptor's offsets and byte order. Input is unchanged.

**Errors**

Wrong size, invalid scalar encoding, invalid view or order.

**Example**

~~~atom
use binary
assert(binary.unpack(u16, binary.unhex('0102'), 'big') == 258)
~~~

<a id="binary-swap"></a>

#### `binary.swap`

**Signature**

`binary.swap(sequence)`

**Description**

Reverses byte order within each element.

**Parameters**

Packed scalar sequence.

**Returns**

New packed copy with bytes reversed per element.

**Behavior**

The original representation is preserved, so reading swapped bits can change the numeric value.

**Errors**

Compound elements, nonsequence input or invalid view.

**Example**

~~~atom
use binary
a = create(u16, 1)
a[0] = 258
assert(binary.swap(a)[0] == 513)
~~~

<a id="binary-utf8"></a>

#### `binary.utf8`

**Signature**

`binary.utf8(value)`

**Description**

Encodes text as UTF-8 bytes.

**Parameters**

One char or string.

**Returns**

New packed u8 bytes.

**Behavior**

Copies the UTF-8 representation.

**Errors**

Nontext input.

**Example**

~~~atom
use binary
assert(count(binary.utf8('é')) == 2)
~~~

<a id="binary-text"></a>

#### `binary.text`

**Signature**

`binary.text(packed)`

**Description**

Decodes bytes as UTF-8.

**Parameters**

Any valid packed byte span.

**Returns**

String.

**Behavior**

Copies and validates all bytes.

**Errors**

Invalid UTF-8 or packed view.

**Example**

~~~atom
use binary
assert(binary.text(binary.utf8('🐈')) == '🐈')
~~~

<a id="binary-hex"></a>

#### `binary.hex`

**Signature**

`binary.hex(data)`

**Description**

Encodes bytes as lowercase hexadecimal.

**Parameters**

Packed span or text, with text interpreted as its UTF-8 bytes.

**Returns**

String.

**Behavior**

Emits two digits per byte.

**Errors**

Unsupported input or output size overflow.

**Example**

~~~atom
use binary
assert(binary.hex('A') == '41')
~~~

<a id="binary-unhex"></a>

#### `binary.unhex`

**Signature**

`binary.unhex(data)`

**Description**

Decodes hexadecimal byte pairs.

**Parameters**

Text or packed span containing ASCII digits, with upper or lower case A–F.

**Returns**

Packed u8 bytes.

**Behavior**

Accepts empty input.

**Errors**

Odd length, invalid digit or unsupported input.

**Example**

~~~atom
use binary
assert(binary.text(binary.unhex('41')) == 'A')
~~~

<a id="binary-base64"></a>

#### `binary.base64`

**Signature**

`binary.base64(data)`

**Description**

Encodes bytes as standard Base64.

**Parameters**

Text or packed span. Requires OpenSSL support.

**Returns**

Padded Base64 string.

**Behavior**

Allocates a new result.

**Errors**

Oversized data or encoding failure.

**Example**

~~~atom
use binary
assert(binary.base64('Atom') == 'QXRvbQ==')
~~~

<a id="binary-unbase64"></a>

#### `binary.unbase64`

**Signature**

`binary.unbase64(data)`

**Description**

Decodes standard Base64.

**Parameters**

Text or packed span. Requires OpenSSL support.

**Returns**

Packed u8 bytes.

**Behavior**

Validates length, alphabet, padding and final padding bits.

**Errors**

Malformed Base64 or oversized input.

**Example**

~~~atom
use binary
assert(binary.text(binary.unbase64('QXRvbQ==')) == 'Atom')
~~~

<a id="stdlib-json"></a>

### `json`

Requires `ATOM_WITH_JSON`. JSON values map to Atom null, booleans, signed or unsigned integers, floating numbers, strings, arrays and dictionaries. Object keys must be text. JSON string decoding preserves string representation even for a one-scalar string.

<a id="json-encode"></a>

#### `json.encode`

**Signature**

`json.encode(value[, pretty])`

**Description**

Serializes an Atom value to JSON.

**Parameters**

Supported scalar/collection and optional boolean pretty flag, default false.

**Returns**

String.

**Behavior**

Arrays and dictionaries recurse through their values. A char encodes as a JSON string.

**Errors**

Nonfinite number, cycle, excessive nesting, nontext dictionary key or unsupported value.

**Example**

~~~atom
use json
assert(json.encode({x = 1}) == '\{"x":1}')
~~~

<a id="json-decode"></a>

#### `json.decode`

**Signature**

`json.decode(value)`

**Description**

Parses one JSON value.

**Parameters**

Atom text containing one complete JSON document.

**Returns**

Atom value.

**Behavior**

Object fields follow input order. An object becomes a dictionary.

**Errors**

Malformed JSON with byte offset, duplicate object key or excessive nesting.

**Example**

~~~atom
use json
v = json.decode('\{"title":"Atom"}')
assert(v.title == 'Atom')
~~~

<a id="stdlib-random"></a>

### `random`

Requires `ATOM_WITH_RANDOM`. The module starts with seed 42 and stream 54 in each VM. Operations advance a deterministic PCG generator. Use `crypto.random` for cryptographically secure bytes. A generator dictionary also exposes `seed`, `int`, `float`, `pick` and `shuffle` with the same calling conventions.

<a id="random-seed"></a>

#### `random.seed`

**Signature**

`random.seed(value[, stream])`

**Description**

Resets the PRNG.

**Parameters**

Signed or unsigned integer seed and optional integer stream, default 54. Signed values are interpreted as their 64-bit bit pattern.

**Returns**

Null.

**Behavior**

Mutates the selected PRNG state.

**Errors**

Noninteger inputs.

**Example**

~~~atom
use random
random.seed(42)
x = random.int(0, 20)
random.seed(42)
assert(random.int(0, 20) == x)
~~~

<a id="random-int"></a>

#### `random.int`

**Signature**

`random.int(low, high)`

**Description**

Samples the half-open interval.

**Parameters**

Increasing signed integer bounds.

**Returns**

i64 in [low, high).

**Behavior**

Advances the PRNG as needed for unbiased bounded sampling.

**Errors**

Invalid bounds or types.

**Example**

~~~atom
use random
n = random.int(-2, 2)
assert(n >= -2 and n < 2)
~~~

<a id="random-float"></a>

#### `random.float`

**Signature**

`random.float()`

**Description**

Samples a unit-interval value.

**Parameters**

No parameters.

**Returns**

f64 in [0, 1).

**Behavior**

Advances the generator.

**Errors**

Incorrect arity.

**Example**

~~~atom
use random
n = random.float()
assert(n >= 0 and n < 1)
~~~

<a id="random-pick"></a>

#### `random.pick`

**Signature**

`random.pick(sequence)`

**Description**

Selects one random element.

**Parameters**

Nonempty array, hybrid dense part, or packed sequence.

**Returns**

The selected value or packed element view.

**Behavior**

Advances the PRNG and leaves source elements in place.

**Errors**

Empty or invalid sequence.

**Example**

~~~atom
use random
assert(random.pick(['only']) == 'only')
~~~

<a id="random-shuffle"></a>

#### `random.shuffle`

**Signature**

`random.shuffle(sequence)`

**Description**

Shuffles elements.

**Parameters**

Array, hybrid dense part, or packed sequence.

**Returns**

The same sequence.

**Behavior**

Permutes the elements in place. Hybrid named entries stay in place.

**Errors**

Invalid sequence or view.

**Example**

~~~atom
use random
a = [1, 2, 3]
assert(random.shuffle(a) == a and count(a) == 3)
~~~

<a id="random-generator"></a>

#### `random.generator`

**Signature**

`random.generator(value[, stream])`

**Description**

Creates a separate generator.

**Parameters**

Integer seed and optional integer stream, default 54.

**Returns**

Dictionary of five callable PRNG operations.

**Behavior**

State is independent of the module generator.

**Errors**

Invalid seed or stream.

**Example**

~~~atom
use random
a = random.generator(5)
b = random.generator(5)
assert(a.float() == b.float())
~~~

<a id="stdlib-time"></a>

### `time`

Requires libuv. Epoch time is for timestamps. Monotonic time is for comparing elapsed intervals.

<a id="time-now"></a>

#### `time.now`

**Signature**

`time.now()`

**Description**

Reads the wall clock.

**Parameters**

No parameters.

**Returns**

f64 Unix seconds, with fractional seconds.

**Behavior**

Follows system clock adjustments.

**Errors**

Platform clock failure.

**Example**

~~~atom
use time
print(time.now())
~~~

<a id="time-monotonic"></a>

#### `time.monotonic`

**Signature**

`time.monotonic()`

**Description**

Reads a monotonic clock.

**Parameters**

No parameters.

**Returns**

f64 seconds from an arbitrary reference.

**Behavior**

Use differences inside a process.

**Errors**

Incorrect arity.

**Example**

~~~atom
use time
start = time.monotonic()
assert(time.monotonic() >= start)
~~~

<a id="time-sleep"></a>

#### `time.sleep`

**Signature**

`time.sleep(seconds)`

**Description**

Pauses the running thread.

**Parameters**

Finite nonnegative numeric duration.

**Returns**

Null.

**Behavior**

Blocks the current VM's thread and checks for interruption while waiting.

**Errors**

Invalid duration or VM interruption.

**Example**

~~~atom
use time
time.sleep(0.001)
~~~

<a id="time-format"></a>

#### `time.format`

**Signature**

`time.format(timestamp[, offset_minutes])`

**Description**

Formats ISO 8601 date and time.

**Parameters**

Finite numeric Unix seconds, optional signed offset from -1439 to 1439 minutes, default zero.

**Returns**

String with Z or signed hh:mm offset, plus fractional seconds when needed.

**Behavior**

Rounds to microseconds and uses the platform calendar conversion.

**Errors**

Out of supported year or platform time range.

**Example**

~~~atom
use time
assert(time.format(0) == '1970-01-01T00:00:00Z')
~~~

<a id="time-parse"></a>

#### `time.parse`

**Signature**

`time.parse(timestamp)`

**Description**

Parses ISO 8601 date and time.

**Parameters**

String YYYY-MM-DDThh:mm:ss with optional decimal fraction and required Z or signed hh:mm.

**Returns**

f64 Unix seconds.

**Behavior**

Validates Gregorian date and converts to UTC.

**Errors**

Invalid date, missing zone, leap second or invalid timestamp syntax.

**Example**

~~~atom
use time
assert(time.parse('1970-01-01T01:00:00+01:00') == 0)
~~~

<a id="stdlib-fs"></a>

### `fs`

Requires libuv and filesystem permission. Paths are nonempty text without embedded NUL. Use `open` → [`read`](#read)/[`write`](#write) → `close` for files that stay open across operations. File offsets are byte offsets even in text mode. Temporary paths are real files/directories and must be removed when finished.

<a id="fs-open"></a>

#### `fs.open`

**Signature**

`fs.open(path[, mode])`

**Description**

Opens a file in the requested mode.

**Parameters**

Text path. Mode r (default), w or a. Optional b for binary reads, + for both reading and writing, each at most once.

**Returns**

VM-owned file handle.

**Behavior**

w creates or truncates. a creates or appends. r requires an existing file. The handle has a byte cursor.

**Errors**

Invalid mode/path, missing permission or OS error.

**Example**

~~~atom
use fs
p = fs.temporary_file()
f = fs.open(p, 'r')
fs.close(f)
fs.remove(p)
~~~

<a id="fs-close"></a>

#### `fs.close`

**Signature**

`fs.close(handle)`

**Description**

Closes a file.

**Parameters**

Open file owned by the VM.

**Returns**

Null.

**Behavior**

Releases the OS descriptor. Subsequent operations through any alias fail.

**Errors**

Wrong owner, closed handle or close error.

**Example**

~~~atom
use fs
p = fs.temporary_file()
f = fs.open(p)
fs.close(f)
fs.remove(p)
~~~

<a id="fs-seek"></a>

#### `fs.seek`

**Signature**

`fs.seek(handle, offset[, origin])`

**Description**

Changes a file cursor.

**Parameters**

Open file, signed byte offset and optional start (default), current or end origin.

**Returns**

New signed byte position.

**Behavior**

Supports negative offsets relative to current/end when the resulting position remains nonnegative.

**Errors**

Invalid origin, negative or overflowing result, or stat failure.

**Example**

~~~atom
use fs
p = fs.temporary_file()
f = fs.open(p, 'w+')
write(f, 'Atom')
assert(fs.seek(f, -2, 'end') == 2 and read(f) == 'om')
fs.close(f)
fs.remove(p)
~~~

<a id="fs-flush"></a>

#### `fs.flush`

**Signature**

`fs.flush(handle)`

**Description**

Synchronizes a file with the OS.

**Parameters**

Open file owned by the VM.

**Returns**

Null.

**Behavior**

Blocks until the OS sync operation returns.

**Errors**

Invalid handle or platform sync failure.

**Example**

~~~atom
use fs
p = fs.temporary_file()
f = fs.open(p, 'w')
write(f, 'Atom')
fs.flush(f)
fs.close(f)
fs.remove(p)
~~~

<a id="fs-truncate"></a>

#### `fs.truncate`

**Signature**

`fs.truncate(handle, length)`

**Description**

Sets a file's byte size.

**Parameters**

Writable file and nonnegative signed byte length.

**Returns**

The requested length as i64.

**Behavior**

Changes file size and retains the cursor.

**Errors**

Read-only or closed file, invalid offset or OS failure.

**Example**

~~~atom
use fs
p = fs.temporary_file()
f = fs.open(p, 'w')
write(f, 'Atom')
assert(fs.truncate(f, 2) == 2)
fs.close(f)
assert(read(p) == 'At')
fs.remove(p)
~~~

<a id="fs-exists"></a>

#### `fs.exists`

**Signature**

`fs.exists(path)`

**Description**

Tests whether an entry can be inspected.

**Parameters**

Text path.

**Returns**

Boolean.

**Behavior**

Uses entry metadata, including symbolic links. Lookup failure returns false.

**Errors**

Invalid input or denied filesystem capability.

**Example**

~~~atom
use fs
p = fs.temporary_file()
assert(fs.exists(p))
fs.remove(p)
~~~

<a id="fs-info"></a>

#### `fs.info`

**Signature**

`fs.info(path)`

**Description**

Returns file metadata.

**Parameters**

Text path.

**Returns**

Dictionary with kind (directory, file, link or other), size, mode and modified.

**Behavior**

Uses link metadata for symlinks. Size/mode are unsigned and modified is epoch seconds.

**Errors**

Missing path, invalid input or OS error.

**Example**

~~~atom
use fs
p = fs.temporary_file()
assert(fs.info(p).size == 0)
fs.remove(p)
~~~

<a id="fs-list"></a>

#### `fs.list`

**Signature**

`fs.list(path)`

**Description**

Lists immediate directory entry names.

**Parameters**

Text directory path.

**Returns**

Array of strings.

**Behavior**

Names are relative to the given directory, in scan order.

**Errors**

Unreadable directory or invalid filename encoding.

**Example**

~~~atom
use fs
p = fs.temporary_directory()
assert(count(fs.list(p)) == 0)
fs.remove(p)
~~~

<a id="fs-mkdir"></a>

#### `fs.mkdir`

**Signature**

`fs.mkdir(path[, recursive])`

**Description**

Creates a directory.

**Parameters**

Text path and optional boolean recursive, default false.

**Returns**

Null.

**Behavior**

Recursive mode creates necessary parent directories and accepts existing directories.

**Errors**

Invalid path or OS failure.

**Example**

~~~atom
use fs
use path
p = fs.temporary_directory()
fs.mkdir(path.join(p, 'a', 'b'), true)
assert(fs.exists(path.join(p, 'a', 'b')))
fs.remove(p, true)
~~~

<a id="fs-remove"></a>

#### `fs.remove`

**Signature**

`fs.remove(path[, recursive])`

**Description**

Removes a filesystem entry.

**Parameters**

Text path and optional boolean recursive, default false.

**Returns**

Null.

**Behavior**

Recursive mode enumerates directory children. Links are removed as entries.

**Errors**

Missing entry, nonempty directory without recursion, recursion limit or OS error.

**Example**

~~~atom
use fs
p = fs.temporary_file()
fs.remove(p)
assert(not fs.exists(p))
~~~

<a id="fs-copy"></a>

#### `fs.copy`

**Signature**

`fs.copy(source, destination[, overwrite])`

**Description**

Copies a file.

**Parameters**

Two paths and optional boolean overwrite, default false.

**Returns**

Null.

**Behavior**

Creates or replaces destination subject to the flag.

**Errors**

Existing destination without overwrite, invalid paths or OS failure.

**Example**

~~~atom
use fs
use path
p = fs.temporary_directory()
a = path.join(p, 'a')
b = path.join(p, 'b')
write(a, 'Atom')
fs.copy(a, b)
assert(read(b) == 'Atom')
fs.remove(p, true)
~~~

<a id="fs-move"></a>

#### `fs.move`

**Signature**

`fs.move(source, destination)`

**Description**

Renames a filesystem entry.

**Parameters**

Source and destination paths.

**Returns**

Null.

**Behavior**

Uses the OS rename operation and its replacement rules.

**Errors**

Missing source, incompatible destination, cross-device rename or OS failure.

**Example**

~~~atom
use fs
use path
p = fs.temporary_directory()
a = path.join(p, 'a')
b = path.join(p, 'b')
write(a, 'Atom')
fs.move(a, b)
assert(not fs.exists(a) and fs.exists(b))
fs.remove(p, true)
~~~

<a id="fs-temporary-file"></a>

#### `fs.temporary_file`

**Signature**

`fs.temporary_file([template])`

**Description**

Creates an empty unique temporary file and closes its initial descriptor.

**Parameters**

Optional text template ending in XXXXXX. Default uses the platform temporary directory.

**Returns**

Path string.

**Behavior**

The file remains on disk for later use.

**Errors**

Invalid template or OS failure.

**Example**

~~~atom
use fs
p = fs.temporary_file()
assert(fs.exists(p))
fs.remove(p)
~~~

<a id="fs-temporary-directory"></a>

#### `fs.temporary_directory`

**Signature**

`fs.temporary_directory([template])`

**Description**

Creates a unique temporary directory.

**Parameters**

Optional text template ending in XXXXXX. Default uses the platform temporary directory.

**Returns**

Path string.

**Behavior**

The directory remains until removed.

**Errors**

Invalid template or OS failure.

**Example**

~~~atom
use fs
p = fs.temporary_directory()
assert(fs.exists(p))
fs.remove(p)
~~~

<a id="fs-symlink"></a>

#### `fs.symlink`

**Signature**

`fs.symlink(target, link_path[, directory])`

**Description**

Creates a symbolic link.

**Parameters**

Target text, link path and optional boolean directory, default false.

**Returns**

Null.

**Behavior**

Directory flag helps Windows select the link kind. The target may be relative to the link directory.

**Errors**

Unsupported operation, insufficient privilege or existing link path.

**Example**

~~~atom
use fs
use path
p = fs.temporary_directory()
write(path.join(p, 'data'), 'Atom')
fs.symlink('data', path.join(p, 'link'))
assert(read(path.join(p, 'link')) == 'Atom')
fs.remove(p, true)
~~~

<a id="fs-readlink"></a>

#### `fs.readlink`

**Signature**

`fs.readlink(path)`

**Description**

Reads a symbolic link's stored target.

**Parameters**

Symbolic link path.

**Returns**

Target string.

**Behavior**

Preserves relative link text.

**Errors**

Nonlink input, invalid UTF-8 or OS error.

**Example**

~~~atom
use fs
use path
p = fs.temporary_directory()
write(path.join(p, 'data'), 'Atom')
link = path.join(p, 'link')
fs.symlink('data', link)
assert(fs.readlink(link) == 'data')
fs.remove(p, true)
~~~

<a id="fs-chmod"></a>

#### `fs.chmod`

**Signature**

`fs.chmod(path, mode)`

**Description**

Changes permission bits.

**Parameters**

Text path and signed integer permission bits from 0 through 4095.

**Returns**

Null.

**Behavior**

Mode meanings depend on the OS. 0x180 is owner read/write on Unix.

**Errors**

Unsupported permissions, invalid mode or OS failure.

**Example**

~~~atom
use fs
p = fs.temporary_file()
fs.chmod(p, 0x180)
fs.remove(p)
~~~

<a id="stdlib-path"></a>

### `path`

Requires libuv. Operations resolve path components lexically. They do not follow symlinks. Unless specified, style is the host style. Where accepted, style is the string `unix` or `windows`. Absolute resolution using the working directory requires process permission. Windows paths recognize drives and UNC roots. Text arguments reject embedded NUL.

<a id="path-join"></a>

#### `path.join`

**Signature**

`path.join(first, ...rest)`

**Description**

Joins and normalizes path components.

**Parameters**

One or more text components in host style.

**Returns**

String.

**Behavior**

Skips empty components. A rooted component resets accumulated text.

**Errors**

Malformed path or nontext component.

**Example**

~~~atom
use path
assert(path.name(path.join('reports', 'today.txt')) == 'today.txt')
~~~

<a id="path-name"></a>

#### `path.name`

**Signature**

`path.name(value[, style])`

**Description**

Extracts the final normalized component.

**Parameters**

Text path plus optional style.

**Returns**

String, empty for a root alone.

**Behavior**

Pure lexical operation.

**Errors**

Bad path or style.

**Example**

~~~atom
use path
assert(path.name('/tmp/data.txt', 'unix') == 'data.txt')
~~~

<a id="path-stem"></a>

#### `path.stem`

**Signature**

`path.stem(value[, style])`

**Description**

Extracts a component before its last extension separator.

**Parameters**

Text path plus optional style.

**Returns**

String.

**Behavior**

Ignores a leading single dot as an extension separator.

**Errors**

Bad path or style.

**Example**

~~~atom
use path
assert(path.stem('report.tar.gz') == 'report.tar')
~~~

<a id="path-extension"></a>

#### `path.extension`

**Signature**

`path.extension(value[, style])`

**Description**

Extracts the last extension.

**Parameters**

Text path plus optional style.

**Returns**

String without the dot, or empty.

**Behavior**

Ignores a leading single dot as an extension separator.

**Errors**

Bad path or style.

**Example**

~~~atom
use path
assert(path.extension('report.tar.gz') == 'gz')
~~~

<a id="path-parent"></a>

#### `path.parent`

**Signature**

`path.parent(value[, style])`

**Description**

Drops the final component.

**Parameters**

Text path plus optional style.

**Returns**

Normalized parent string.

**Behavior**

Preserves the root. An empty relative result renders as a dot.

**Errors**

Bad path or style.

**Example**

~~~atom
use path
assert(path.parent('/tmp/data.txt', 'unix') == '/tmp')
~~~

<a id="path-normalize"></a>

#### `path.normalize`

**Signature**

`path.normalize(value[, style])`

**Description**

Normalizes separators and dot segments.

**Parameters**

Text path plus optional style.

**Returns**

String.

**Behavior**

Cancels parent segments where possible and keeps the root semantics.

**Errors**

Malformed path or style.

**Example**

~~~atom
use path
assert(path.normalize('/tmp/a/../b', 'unix') == '/tmp/b')
~~~

<a id="path-absolute"></a>

#### `path.absolute`

**Signature**

`path.absolute(value[, style])`

**Description**

Produces an absolute normalized path.

**Parameters**

Text path and optional style.

**Returns**

String.

**Behavior**

Uses the current directory for a relative path in host style.

**Errors**

No permitted working directory, style mismatch without absolute input, or invalid path.

**Example**

~~~atom
use path
print(path.absolute('.'))
~~~

<a id="path-relative"></a>

#### `path.relative`

**Signature**

`path.relative(target[, base[, style]])`

**Description**

Expresses a target relative to a base directory.

**Parameters**

Text target, optional text base default '.', and optional style.

**Returns**

Relative string or absolute target when roots differ.

**Behavior**

Windows path comparison is ASCII case-insensitive.

**Errors**

Path or style error, or inability to resolve the working directory.

**Example**

~~~atom
use path
assert(path.relative('/work/lib/a', '/work', 'unix') == 'lib/a')
~~~

<a id="stdlib-os"></a>

### `os`

Requires libuv. `os.args` is the program argument array. `os.platform` is linux, windows, macos or unknown. `os.arch` is x86_64, arm64 or unknown. These module fields are read-only bindings. Process functions are registered only when the host enables process controls.

~~~atom
use os
print(os.platform, os.arch, count(os.args))
~~~

For `exec` and `spawn`, the options dictionary accepts `cwd` (text, default inherited), `env` (dictionary of text names and text values, default inherited, supplied entries replace the child environment), `input` (text or packed bytes copied to stdin, default empty), `timeout` (finite nonnegative seconds or null, default unlimited), `binary` (boolean, default false), and `max_output` (nonnegative signed byte cap, default 64 MiB combined across stdout and stderr). Arguments pass directly to the child executable. A successful wait returns `{code, signal, stdout, stderr}`. Output defaults to UTF-8 strings. Binary mode returns packed bytes. Nonzero child exit is returned in the result. Close a spawned handle after use when it remains open.

<a id="os-cwd"></a>

#### `os.cwd`

**Signature**

`os.cwd()`

**Description**

Reads the working directory.

**Parameters**

No parameters.

**Returns**

Path string.

**Behavior**

Reads the process-wide setting.

**Errors**

OS failure or invalid UTF-8.

**Example**

~~~atom
use os
print(os.cwd())
~~~

<a id="os-chdir"></a>

#### `os.chdir`

**Signature**

`os.chdir(path)`

**Description**

Changes the working directory.

**Parameters**

Nonempty text path.

**Returns**

Null.

**Behavior**

Changes the process-wide directory used by relative paths.

**Errors**

Missing or inaccessible directory.

**Example**

~~~atom
use os
original = os.cwd()
os.chdir('.')
assert(os.cwd() == original)
~~~

<a id="os-getenv"></a>

#### `os.getenv`

**Signature**

`os.getenv(name)`

**Description**

Reads an environment variable.

**Parameters**

Nonempty text name without equals signs.

**Returns**

String or null if absent.

**Behavior**

Reads the process environment.

**Errors**

Invalid name, OS error or invalid UTF-8 value.

**Example**

~~~atom
use os
print(os.getenv('PATH'))
~~~

<a id="os-setenv"></a>

#### `os.setenv`

**Signature**

`os.setenv(name, value)`

**Description**

Sets or removes an environment variable.

**Parameters**

Nonempty text name without equals signs, and text value or null to unset.

**Returns**

Null.

**Behavior**

Mutates the process environment.

**Errors**

Invalid name/value or OS failure.

**Example**

~~~atom
use os
name = 'ATOM_REFERENCE_EXAMPLE'
previous = os.getenv(name)
try:
    os.setenv(name, 'yes')
    assert(os.getenv(name) == 'yes')
finally:
    os.setenv(name, previous)
~~~

<a id="os-exit"></a>

#### `os.exit`

**Signature**

`os.exit([code])`

**Description**

Exits the current host process.

**Parameters**

Optional signed code from 0 through 255, default 0.

**Returns**

The call does not return.

**Behavior**

Exits directly from the host. Release resources before calling it.

**Errors**

Out-of-range code or denied process control.

**Example**

~~~atom
use os
os.exit(0)
~~~

<a id="os-info"></a>

#### `os.info`

**Signature**

`os.info()`

**Description**

Reports CPU and memory availability.

**Parameters**

No parameters.

**Returns**

Dictionary of unsigned cpus, total_memory and available_memory, with memory in bytes.

**Behavior**

Reads system-wide information through libuv.

**Errors**

Incorrect arity or denied process control.

**Example**

~~~atom
use os
assert(os.info().cpus > 0)
~~~

<a id="os-exec"></a>

#### `os.exec`

**Signature**

`os.exec(arguments[, options])`

**Description**

Runs a subprocess and waits for it.

**Parameters**

Nonempty array of text containing the executable and its arguments, plus optional process options above.

**Returns**

Process result dictionary.

**Behavior**

Starts a child, sends input and captures streams synchronously.

**Errors**

Spawn, I/O, timeout, output limit or UTF-8 error.

**Example**

~~~atom
use os
if os.platform == 'windows':
    result = os.exec(['cmd.exe', '/c', 'echo Atom'])
else:
    result = os.exec(['echo', 'Atom'])
assert(result.code == 0)
~~~

<a id="os-spawn"></a>

#### `os.spawn`

**Signature**

`os.spawn(arguments[, options])`

**Description**

Starts a subprocess, returning a handle.

**Parameters**

Same arguments and options as exec.

**Returns**

VM-owned process handle.

**Behavior**

Manage it with wait, kill and close. Captured streams are progressed through the process event loop when waiting.

**Errors**

Invalid options, denied permission or spawn error.

**Example**

~~~atom
use os
if os.platform != 'windows':
    p = os.spawn(['echo', 'Atom'])
    assert(os.wait(p).code == 0)
    os.close(p)
~~~

<a id="os-wait"></a>

#### `os.wait`

**Signature**

`os.wait(handle[, timeout])`

**Description**

Waits for a spawned subprocess.

**Parameters**

Open process and optional duration in seconds or null. Default is the process's configured timeout.

**Returns**

Process result dictionary.

**Behavior**

Collects both streams. A timeout, interruption or capture failure during waiting terminates and closes the process.

**Errors**

Invalid handle, timeout, capture failure or invalid UTF-8.

**Example**

~~~atom
use os
if os.platform != 'windows':
    p = os.spawn(['echo', 'Atom'])
    assert(os.wait(p, 2).stdout == 'Atom\n')
    os.close(p)
~~~

<a id="os-kill"></a>

#### `os.kill`

**Signature**

`os.kill(handle[, force])`

**Description**

Sends a termination request.

**Parameters**

Open process and optional boolean force, default false.

**Returns**

True if sent, false if the process already exited.

**Behavior**

Sends SIGTERM by default and SIGKILL when forced, through libuv. Use wait to obtain a result or close to release.

**Errors**

Invalid handle or OS failure.

**Example**

~~~atom
use os
if os.platform != 'windows':
    p = os.spawn(['sleep', '20'])
    os.kill(p, true)
    os.close(p)
~~~

<a id="os-close"></a>

#### `os.close`

**Signature**

`os.close(handle)`

**Description**

Releases a spawned process.

**Parameters**

Open process handle.

**Returns**

Null.

**Behavior**

Terminates a child that is still running and releases its resources.

**Errors**

Wrong owner or closed handle.

**Example**

~~~atom
use os
if os.platform != 'windows':
    p = os.spawn(['echo', 'Atom'])
    os.close(p)
~~~

<a id="stdlib-task"></a>

### `task`

The coroutine operations `resume`, `cancel` and `status` are always present. Worker, timer, I/O and channel operations require libuv. Durations accept finite nonnegative numbers in seconds. Optional wait timeouts treat null as unlimited and zero as an immediate check, subject to platform scheduling.

<a id="task-resume"></a>

#### `task.resume`

**Signature**

`task.resume(handle)`

**Description**

Runs a coroutine to its next suspension or return.

**Parameters**

A ready or suspended coroutine owned by the VM.

**Returns**

Yielded or returned value, possibly null.

**Behavior**

Updates the coroutine state. Run in the owning VM.

**Errors**

Wrong type/state or error from the coroutine.

**Example**

~~~atom
use task
func sample():
    yield 4
    return 9
c = create(coroutine, sample)
assert(task.resume(c) == 4 and task.resume(c) == 9)
~~~

<a id="task-cancel"></a>

#### `task.cancel`

**Signature**

`task.cancel(handle)`

**Description**

Requests cancellation.

**Parameters**

Owned coroutine or task.

**Returns**

Boolean indicating whether cancellation was requested/performed.

**Behavior**

Unwinds suspended coroutine finally blocks. For workers requests interruption. Timer cancellation wakes the wait.

**Errors**

Wrong owner/type or coroutine cleanup error.

**Example**

~~~atom
use task
func pause():
    yield 1
c = create(coroutine, pause)
task.resume(c)
assert(task.cancel(c))
~~~

<a id="task-status"></a>

#### `task.status`

**Signature**

`task.status(handle)`

**Description**

Reports task or coroutine state.

**Parameters**

Owned coroutine or task.

**Returns**

State string ready, suspended, running, returned, failed or cancelled as applicable.

**Behavior**

Observes a snapshot of the current state.

**Errors**

Invalid or foreign handle.

**Example**

~~~atom
use task
func pause():
    yield 1
c = create(coroutine, pause)
assert(task.status(c) == 'ready')
~~~

<a id="task-spawn"></a>

#### `task.spawn`

**Signature**

`task.spawn(entry, ...arguments)`

**Description**

Starts a script function on a worker thread.

**Parameters**

Transferable script function and arguments.

**Returns**

Task handle.

**Behavior**

Uses an isolated VM and captures its console output.

**Errors**

Nontransferable function/capture/argument or thread setup failure.

**Example**

~~~atom
use task
func double(n):
    return n * 2
assert(task.wait(task.spawn(double, 4)) == 8)
~~~

<a id="task-after"></a>

#### `task.after`

**Signature**

`task.after(seconds)`

**Description**

Creates a timer task.

**Parameters**

Finite nonnegative duration. Null is invalid.

**Returns**

Task whose result is null.

**Behavior**

The waiting caller observes completion after the deadline.

**Errors**

Invalid duration or VM interruption on wait.

**Example**

~~~atom
use task
assert(task.wait(task.after(0.001)) == null)
~~~

<a id="task-read"></a>

#### `task.read`

**Signature**

`task.read(path[, mode_or_limit])`

**Description**

Starts a background path read.

**Parameters**

Text path, optional r/rb mode or nonnegative signed byte limit as for core read.

**Returns**

Task returning text or packed bytes.

**Behavior**

The worker opens and closes the file.

**Errors**

Denied permission or invalid arguments. An I/O/read error appears during wait.

**Example**

~~~atom
use task
use fs
p = fs.temporary_file()
try:
    write(p, 'Atom')
    assert(task.wait(task.read(p)) == 'Atom')
finally:
    fs.remove(p)
~~~

<a id="task-write"></a>

#### `task.write`

**Signature**

`task.write(path, value)`

**Description**

Starts a background path write.

**Parameters**

Text path and text or packed value as for core write.

**Returns**

Task returning byte count.

**Behavior**

Copies its input to the worker. Worker replaces file contents.

**Errors**

Denied permission, transfer failure or worker I/O failure on wait.

**Example**

~~~atom
use task
use fs
p = fs.temporary_file()
try:
    assert(task.wait(task.write(p, 'Atom')) == 4)
finally:
    fs.remove(p)
~~~

<a id="task-wait"></a>

#### `task.wait`

**Signature**

`task.wait(handle[, timeout])`

**Description**

Waits for one task result.

**Parameters**

Task, optional timeout in seconds or null, default unlimited.

**Returns**

Copied worker result, read/write result or null for a timer.

**Behavior**

Blocks the caller until ready, interrupted or timed out. Coroutine values are driven by resume.

**Errors**

Timeout, cancellation, foreign handle, worker failure or result transfer failure.

**Example**

~~~atom
use task
assert(task.wait(task.after(0), 1) == null)
~~~

<a id="task-output"></a>

#### `task.output`

**Signature**

`task.output(handle)`

**Description**

Reads the captured console output.

**Parameters**

Finished worker task.

**Returns**

String.

**Behavior**

Buffers output separately from its result.

**Errors**

Worker is still running or handle is invalid.

**Example**

~~~atom
use task
func speak():
    print('worker done')
t = task.spawn(speak)
task.wait(t)
assert(task.output(t) == 'worker done\n')
~~~

<a id="task-channel"></a>

#### `task.channel`

**Signature**

`task.channel([capacity])`

**Description**

Creates a bounded FIFO.

**Parameters**

Optional positive signed capacity, default 1.

**Returns**

Channel shared by VMs through transfer.

**Behavior**

Holds queued copies of messages up to capacity.

**Errors**

Nonpositive or too-large capacity.

**Example**

~~~atom
use task
q = task.channel(2)
task.close(q)
~~~

<a id="task-send"></a>

#### `task.send`

**Signature**

`task.send(channel, value[, timeout])`

**Description**

Enqueues a message.

**Parameters**

Channel, transferable value and optional duration or null, default unlimited.

**Returns**

True.

**Behavior**

Copies before sending. If the queue is full, waits for space.

**Errors**

Closed channel, timeout, interruption or transfer failure.

**Example**

~~~atom
use task
q = task.channel()
assert(task.send(q, null))
assert(task.receive(q).open)
task.close(q)
~~~

<a id="task-receive"></a>

#### `task.receive`

**Signature**

`task.receive(channel[, timeout])`

**Description**

Dequeues a message or observes a closed queue.

**Parameters**

Channel and optional duration or null, default unlimited.

**Returns**

Dictionary with open and value. open is false only when closed and drained.

**Behavior**

Waits when empty and open. A queued null has open = true.

**Errors**

Timeout, interruption or invalid channel.

**Example**

~~~atom
use task
q = task.channel()
task.send(q, null)
task.close(q)
assert(task.receive(q).open and not task.receive(q).open)
~~~

<a id="task-close"></a>

#### `task.close`

**Signature**

`task.close(channel)`

**Description**

Closes a channel to future sends.

**Parameters**

Channel.

**Returns**

Boolean indicating whether it was open.

**Behavior**

Wakes waiters. Queued data can still be received.

**Errors**

Invalid channel.

**Example**

~~~atom
use task
q = task.channel()
task.close(q)
assert(not task.receive(q).open)
~~~

<a id="task-parallel"></a>

#### `task.parallel`

**Signature**

`task.parallel(array, entry[, limit])`

**Description**

Processes array elements on workers.

**Parameters**

Array, script function taking one element, optional positive signed concurrency limit, default available CPU parallelism.

**Returns**

Array of results in input order.

**Behavior**

Runs in groups bounded by the limit. Cancels and drains other started tasks after failure.

**Errors**

Invalid entries, transfer failure, worker error or invalid limit.

**Example**

~~~atom
use task
func square(n):
    return n * n
assert(task.parallel([2, 3], square, 2)[1] == 9)
~~~

<a id="task-group"></a>

#### `task.group`

**Signature**

`task.group(functions[, limit])`

**Description**

Runs a batch of functions concurrently.

**Parameters**

Array of transferable script functions callable with zero arguments, optional positive limit as for parallel.

**Returns**

Array of results in input order.

**Behavior**

Uses isolated workers. Cancels and drains started tasks on failure.

**Errors**

Invalid function, transfer or worker failure.

**Example**

~~~atom
use task
func first():
    return 3
func second():
    return 7
assert(task.group([first, second], 2)[1] == 7)
~~~

<a id="stdlib-net"></a>

### `net`

Requires libuv and network permission. TCP streams and UDP datagrams use the core [`read`](#read) and [`write`](#write) operations. Close owned sockets with `net.close`. Listen or bind to port 0 to allocate an ephemeral port. An address record contains `address` (string) and `port` (i64). UDP receives include `data` and sender address information. TCP reads return packed chunks, with empty bytes at EOF. The default read size is 8192 for TCP and 65536 for UDP. A UDP buffer that is too small can cause an error. A read may split UTF-8 characters or application messages. Accumulate bytes and decode or frame at the application boundary.

| Socket option | Accepted value and default | Effect |
| --- | --- | --- |
| `protocol` | tcp (default) or udp | Selects transport. `bind` forces UDP. |
| `timeout` | Nonnegative seconds or null (default) | Sets the socket deadline for operations. Zero requests an immediate operation and requires numeric host resolution. |
| `nonblocking` | Boolean, default false | Sets subsequent socket operation timeout to zero after setup. |
| `nodelay` | Boolean, default true | Enables TCP_NODELAY on clients and accepted connections. |
| `backlog` | Positive signed integer up to C INT_MAX, default 128 | Pending TCP accept queue. |
| `tls` | Boolean or null, default false | Clients opt into verified TLS over TCP. Requires TLS support. |
| `ca` | Readable CA bundle path | Optional client trust override, requiring filesystem permission. |
| `certificate`, `key` | Readable certificate chain and private key paths | Enable TLS on a TCP listener by supplying the certificate and its key. Requires TLS and filesystem permission. |

TLS verifies server names or IP addresses and uses platform trust defaults when no CA is specified. On Windows the default trust comes from the system root store. Accept and poll allow an explicit timeout. Core socket read and write use the configured timeout. Most immediate would-block and deadline failures raise socket errors. Poll instead reports false. See [TCP client and server](#tcp-client-and-server) and [UDP communication](#udp-communication) for complete exchanges.

<a id="net-connect"></a>

#### `net.connect`

**Signature**

`net.connect(host, port[, options])`

**Description**

Connects a TCP or UDP socket.

**Parameters**

Nonempty hostname/address string, signed port from 0 through 65535, and optional settings above.

**Returns**

Connected socket.

**Behavior**

Resolves the name, connects, and completes any configured TLS handshake before returning.

**Errors**

DNS, connection, TLS or timeout error.

**Example**

~~~atom
use net
s = net.bind('127.0.0.1', 0, {timeout = 2})
c = net.connect('127.0.0.1', net.local(s).port, {protocol = 'udp', timeout = 2})
net.close(c)
net.close(s)
~~~

<a id="net-listen"></a>

#### `net.listen`

**Signature**

`net.listen(host, port[, options])`

**Description**

Listens for TCP connections or binds a UDP endpoint.

**Parameters**

Host, port and optional settings above.

**Returns**

TCP listener or bound UDP socket.

**Behavior**

Accept TCP peers separately. A UDP listener receives datagrams directly.

**Errors**

Invalid settings, denied network access, bind/listen error or incorrect TLS configuration.

**Example**

~~~atom
use net
s = net.listen('127.0.0.1', 0)
assert(net.local(s).port > 0)
net.close(s)
~~~

<a id="net-bind"></a>

#### `net.bind`

**Signature**

`net.bind(host, port[, options])`

**Description**

Binds a UDP socket.

**Parameters**

Host, port, and optional settings above.

**Returns**

UDP socket.

**Behavior**

Forces UDP while retaining other applicable settings.

**Errors**

Address in use, denied permission, DNS or invalid settings.

**Example**

~~~atom
use net
s = net.bind('127.0.0.1', 0)
assert(net.local(s).port > 0)
net.close(s)
~~~

<a id="net-accept"></a>

#### `net.accept`

**Signature**

`net.accept(listener[, timeout])`

**Description**

Accepts a TCP peer.

**Parameters**

Open TCP listener and optional nonnegative duration or null, default listener's timeout.

**Returns**

Connected socket owned by the same VM.

**Behavior**

Blocks until a connection is ready and handles TLS if configured. Close the accepted socket independently.

**Errors**

Wrong socket type, timeout, accept failure or handshake error.

**Example**

~~~atom
use net
listener = net.listen('127.0.0.1', 0, {timeout = 2})
client = net.connect('127.0.0.1', net.local(listener).port, {timeout = 2})
peer = net.accept(listener, 2)
net.close(peer)
net.close(client)
net.close(listener)
~~~

<a id="net-close"></a>

#### `net.close`

**Signature**

`net.close(socket)`

**Description**

Closes a network handle.

**Parameters**

Open socket owned by the VM.

**Returns**

Null.

**Behavior**

Releases the listener, stream or datagram socket. Accepted connections have independent handles.

**Errors**

Wrong owner or closed socket.

**Example**

~~~atom
use net
s = net.bind('127.0.0.1', 0)
net.close(s)
~~~

<a id="net-resolve"></a>

#### `net.resolve`

**Signature**

`net.resolve(host[, port])`

**Description**

Resolves hostname or address.

**Parameters**

Nonempty host string and optional port default zero.

**Returns**

Array of address records.

**Behavior**

Waits for lookup and can return multiple address families.

**Errors**

Invalid host/port, denied permission or resolver failure.

**Example**

~~~atom
use net
assert(count(net.resolve('127.0.0.1', 80)) > 0)
~~~

<a id="net-poll"></a>

#### `net.poll`

**Signature**

`net.poll(socket[, timeout])`

**Description**

Checks accept or read readiness.

**Parameters**

Open socket plus optional duration or null, default zero.

**Returns**

Boolean. EOF on TCP counts as ready.

**Behavior**

Can read and cache data for the next read without exposing it yet.

**Errors**

Unexpected I/O failure or invalid socket. Timeout/would-block returns false.

**Example**

~~~atom
use net
s = net.bind('127.0.0.1', 0)
assert(not net.poll(s))
net.close(s)
~~~

<a id="net-shutdown"></a>

#### `net.shutdown`

**Signature**

`net.shutdown(socket)`

**Description**

Ends writes on a TCP connection.

**Parameters**

Connected TCP socket.

**Returns**

Null.

**Behavior**

Sends TLS close notification when applicable, then shuts down writes. Read and close remain available after success.

**Errors**

Invalid receiver, TLS or OS failure. Timeout/interruption can close the socket.

**Example**

~~~atom
use net
l = net.listen('127.0.0.1', 0, {timeout = 2})
c = net.connect('127.0.0.1', net.local(l).port, {timeout = 2})
p = net.accept(l)
net.shutdown(c)
assert(count(read(p)) == 0)
net.close(p)
net.close(c)
net.close(l)
~~~

<a id="net-local"></a>

#### `net.local`

**Signature**

`net.local(socket)`

**Description**

Reports the local endpoint.

**Parameters**

Open socket.

**Returns**

Address record.

**Behavior**

Does not consume data.

**Errors**

OS address lookup failure or invalid socket.

**Example**

~~~atom
use net
s = net.bind('127.0.0.1', 0)
assert(net.local(s).address == '127.0.0.1')
net.close(s)
~~~

<a id="net-peer"></a>

#### `net.peer`

**Signature**

`net.peer(socket)`

**Description**

Reports the remote endpoint.

**Parameters**

Open connected socket.

**Returns**

Address record.

**Behavior**

Does not consume data.

**Errors**

Unconnected socket or lookup failure.

**Example**

~~~atom
use net
s = net.bind('127.0.0.1', 0)
port = net.local(s).port
c = net.connect('127.0.0.1', port, {protocol = 'udp'})
assert(net.peer(c).port == port)
net.close(c)
net.close(s)
~~~

<a id="net-send"></a>

#### `net.send`

**Signature**

`net.send(socket, host, port, data)`

**Description**

Sends a UDP datagram to an explicit destination.

**Parameters**

Unconnected UDP socket, destination host and port, text or packed bytes.

**Returns**

Unsigned bytes sent.

**Behavior**

Resolves a destination compatible with the socket's address family.

**Errors**

Wrong socket kind, no suitable address, timeout or send error.

**Example**

~~~atom
use net
a = net.bind('127.0.0.1', 0, {timeout = 2})
b = net.bind('127.0.0.1', 0, {timeout = 2})
assert(net.send(a, '127.0.0.1', net.local(b).port, 'hi') == 2)
assert(count(read(b).data) == 2)
net.close(a)
net.close(b)
~~~

<a id="stdlib-http"></a>

### `http`

Requires libuv, OpenSSL and `ATOM_WITH_HTTP`. Client requests are synchronous and restricted to HTTP/HTTPS. The server is a synchronous HTTP/1.1 request loop over TCP, optionally with TLS. HTTPS authenticates the server and checks its name. Close a listener with `net.close`.

| Request option | Type and default | Meaning |
| --- | --- | --- |
| `url` | Required nonempty string | HTTP or HTTPS URL. |
| `method` | HTTP token string, default GET | Exact verb. HEAD omits request and response bodies. |
| `headers` | Dictionary, default empty | Names must be HTTP tokens. Values can be text, packed data or arrays of those values for repeats. Content-Length and Transfer-Encoding are reserved. |
| `query` | Dictionary, default empty | Appends percent-encoded keys and the display representations of values. |
| `body` | Text or packed data, omitted by default | Raw outgoing request body. |
| `timeout` | Positive seconds or null for unlimited, default 30 seconds | Total client timeout, rounded up to milliseconds. |
| `redirects` | Nonnegative signed count, default zero | Maximum followed redirects. |
| `binary` | Boolean, default false | Returns response body as packed bytes even when it is valid UTF-8. |
| `max_body` | Nonnegative signed byte count, default 64 MiB | Caps buffering when on_chunk is absent. |
| `ca` | Nonempty CA bundle path, optional | Overrides default trust and requires file access. Windows uses its root store when omitted. |
| `on_chunk` | Optional function | Called with each packed body chunk. Returning false stops the request with an error. The response's body is null. |

Response headers use lowercase names, with an array for repetitions. Valid UTF-8 field/body data becomes a string unless binary body mode applies. Other bytes become packed data. The [HTTP client](#http-client) and [HTTP server](#http-server) examples connect over loopback.

<a id="http-request"></a>

#### `http.request`

**Signature**

`http.request(options)`

**Description**

Executes one HTTP request.

**Parameters**

Required dictionary of request options above.

**Returns**

Dictionary with status, headers, body and effective url.

**Behavior**

Waits for the transfer, calling any chunk callback synchronously. HTTP error status codes are part of the returned result.

**Errors**

Configuration, transport, certificate, body limit or callback error.

**Example**

Start the [HTTP server](#http-server) on its default loopback port before running this program.

~~~atom
use http
response = http.request({url = 'http://127.0.0.1:18080/greet', timeout = 5})
assert(response.status == 200)
print(response.body)
~~~

<a id="http-listen"></a>

#### `http.listen`

**Signature**

`http.listen(host, port[, options])`

**Description**

Opens an HTTP listener.

**Parameters**

Host, port and optional TCP settings from net, including certificate and key for HTTPS.

**Returns**

TCP listener handle.

**Behavior**

Close with net.close. Run http.serve with a handler to start processing requests.

**Errors**

UDP setting, invalid TLS options, bind failure or denied network access.

**Example**

~~~atom
use http
use net
s = http.listen('127.0.0.1', 0)
assert(net.local(s).port > 0)
net.close(s)
~~~

<a id="http-serve"></a>

#### `http.serve`

**Signature**

`http.serve(listener, handler[, request_limit[, max_body]])`

**Description**

Processes one HTTP request per accepted connection.

**Parameters**

Open TCP listener, handler(request), optional nonnegative signed request count (default unlimited), and optional nonnegative signed body cap (default 8 MiB).

**Returns**

Unsigned number of processed connections on success.

**Behavior**

Handler takes method, target, headers and body. Return null, text, packed data or a dictionary with status (200–599, default 200), headers and body. Response headers accept repeated values via arrays. Connection, Content-Length and Transfer-Encoding are generated/reserved. HEAD, 204 and 304 suppress bodies. The server closes each accepted connection. The caller owns the listener.

**Errors**

Listener or I/O errors, handler failure (attempts a 500 response), invalid response. Malformed requests may receive 400, 413, 417 or 431 and the loop can continue.

**Example**

Run this one-request server on loopback and connect with the [HTTP client](#http-client) using port 18080.

~~~atom
use http
use net

func respond(request):
    return 'Received {request.target}'

listener = http.listen('127.0.0.1', 18080, {timeout = 10})
try:
    assert(http.serve(listener, respond, 1, 4096) == 1)
finally:
    net.close(listener)
~~~

<a id="stdlib-crypto"></a>

### `crypto`

Requires `ATOM_WITH_TLS`. Data and key inputs use UTF-8 bytes for text or the raw bytes of valid packed storage. Return buffers are packed u8. Manage secret lifetimes explicitly in your application.

<a id="crypto-hash"></a>

#### `crypto.hash`

**Signature**

`crypto.hash(algorithm, data)`

**Description**

Computes a cryptographic digest.

**Parameters**

Algorithm sha256 or sha512, and text or packed data.

**Returns**

32 or 64 packed bytes respectively.

**Behavior**

Reads but does not modify its input.

**Errors**

Unknown digest or backend failure.

**Example**

~~~atom
use crypto
use binary
assert(binary.hex(crypto.hash('sha256', 'abc')) == 'ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad')
~~~

<a id="crypto-hmac"></a>

#### `crypto.hmac`

**Signature**

`crypto.hmac(algorithm, key, data)`

**Description**

Computes an HMAC.

**Parameters**

Algorithm sha256 or sha512, key and data, both text/packed.

**Returns**

Packed digest bytes.

**Behavior**

Uses the selected hash and key.

**Errors**

Unsupported algorithm or backend failure.

**Example**

~~~atom
use crypto
assert(count(crypto.hmac('sha256', 'key', 'Atom')) == 32)
~~~

<a id="crypto-random"></a>

#### `crypto.random`

**Signature**

`crypto.random(count)`

**Description**

Gets secure random bytes.

**Parameters**

Nonnegative signed byte count.

**Returns**

Packed u8 buffer.

**Behavior**

Uses the OpenSSL random generator.

**Errors**

Invalid length or generator failure.

**Example**

~~~atom
use crypto
assert(count(crypto.random(16)) == 16)
~~~

<a id="crypto-verify"></a>

#### `crypto.verify`

**Signature**

`crypto.verify(first, second)`

**Description**

Compares byte sequences.

**Parameters**

Two text or packed values.

**Returns**

Boolean.

**Behavior**

Compares equal-length bytes in constant time. Different lengths return false immediately.

**Errors**

Invalid byte input.

**Example**

~~~atom
use crypto
a = crypto.hash('sha256', 'Atom')
assert(crypto.verify(a, copy(a)))
~~~

<a id="crypto-derive"></a>

#### `crypto.derive`

**Signature**

`crypto.derive(password, salt[, iterations[, length]])`

**Description**

Derives a key using PBKDF2-HMAC-SHA-256.

**Parameters**

Password and salt as text/packed, with at least 16 salt bytes. Iterations defaults to 600000, range 1000 through C INT_MAX. Length defaults to 32, range 14 through C INT_MAX.

**Returns**

Packed key.

**Behavior**

Blocking computation, with cost depending on iterations and length.

**Errors**

Bad bounds, oversized password/salt, short salt or backend failure.

**Example**

~~~atom
use crypto
salt = crypto.random(16)
assert(count(crypto.derive('sample password', salt)) == 32)
~~~

<a id="crypto-encrypt"></a>

#### `crypto.encrypt`

**Signature**

`crypto.encrypt(key, data[, associated_data])`

**Description**

Encrypts and authenticates bytes using AES-256-GCM.

**Parameters**

32-byte key, plaintext and optional authenticated data (empty by default). All are text/packed byte values.

**Returns**

Dictionary with nonce (12 bytes), data (ciphertext) and tag (16 bytes).

**Behavior**

Generates a fresh random nonce each time. Associated data is authenticated and left outside ciphertext.

**Errors**

Wrong key size, invalid bytes or backend failure.

**Example**

~~~atom
use crypto
k = crypto.random(32)
sealed = crypto.encrypt(k, 'Atom', 'record-v1')
assert(count(sealed.tag) == 16)
~~~

<a id="crypto-decrypt"></a>

#### `crypto.decrypt`

**Signature**

`crypto.decrypt(key, sealed[, associated_data])`

**Description**

Authenticates and decrypts AES-256-GCM data.

**Parameters**

32-byte key, dictionary with nonce, data and tag, and optional matching associated data (default empty).

**Returns**

Packed plaintext.

**Behavior**

Verifies the tag before giving plaintext to the caller.

**Errors**

Authentication failure, bad key/nonce/tag length or missing/invalid byte fields.

**Example**

~~~atom
use crypto
use binary
k = crypto.random(32)
sealed = crypto.encrypt(k, 'Atom', 'record-v1')
assert(binary.text(crypto.decrypt(k, sealed, 'record-v1')) == 'Atom')
~~~

<a id="stdlib-runtime"></a>

### `runtime`

The read-only string constants are `version` (runtime release), `platform` (linux, windows, macos or unknown) and `architecture` (x86_64, arm64 or unknown).

~~~atom
use runtime
print(runtime.version, runtime.platform, runtime.architecture)
~~~

<a id="runtime-memory"></a>

#### `runtime.memory`

**Signature**

`runtime.memory()`

**Description**

Reads garbage collector statistics.

**Parameters**

No parameters.

**Returns**

Dictionary with unsigned heap, free, unmapped, since_collection, total_allocated and collections values. Memory quantities are bytes.

**Behavior**

Reports process-wide collector state.

**Errors**

Incorrect arity or allocation failure.

**Example**

~~~atom
use runtime
print(runtime.memory().heap)
~~~

<a id="runtime-collect"></a>

#### `runtime.collect`

**Signature**

`runtime.collect()`

**Description**

Requests full garbage collection.

**Parameters**

No parameters.

**Returns**

Null.

**Behavior**

Conservative roots can delay finalization of unreachable objects.

**Errors**

Incorrect arity.

**Example**

~~~atom
use runtime
runtime.collect()
~~~

<a id="runtime-weak"></a>

#### `runtime.weak`

**Signature**

`runtime.weak(target)`

**Description**

Creates a weak accessor.

**Parameters**

Managed object, such as a string, collection, closure or packed value.

**Returns**

Zero-argument function returning the target or null after collection.

**Behavior**

Does not keep the target live. A successful lookup returns an ordinary strong reference.

**Errors**

Immediate values and type descriptors cannot be weak targets.

**Example**

~~~atom
use runtime
a = []
probe = runtime.weak(a)
assert(probe() == a)
~~~

<a id="runtime-profile"></a>

#### `runtime.profile`

**Signature**

`runtime.profile([enabled])`

**Description**

Reports and optionally toggles execution profiling.

**Parameters**

Boolean when supplied, otherwise leaves profiling state as-is.

**Returns**

Dictionary with enabled, instructions, native_entries, jit_compilations, jit_entries, aot_entries, native_instructions, runtime_steps.

**Behavior**

Enabling from disabled resets counters except the cumulative JIT compilation count.

**Errors**

Invalid argument or report allocation failure.

**Example**

~~~atom
use runtime
runtime.profile(true)
for i in 0..5:
    pass
assert(runtime.profile().instructions > 0)
~~~

<a id="runtime-configure"></a>

#### `runtime.configure`

**Signature**

`runtime.configure([settings])`

**Description**

Inspects or tightens execution limits.

**Parameters**

Optional dictionary containing instruction_limit and/or call_limit with positive signed or unsigned integers.

**Returns**

Dictionary with both current limits, as unsigned integers.

**Behavior**

Zero instruction limit in a report means unlimited. Existing nonzero limits can only decrease. Budget already consumed is preserved when reducing a limit.

**Errors**

Unknown setting, invalid value, or attempted increase.

**Example**

~~~atom
use runtime
before = runtime.configure()
assert(before.call_limit > 0)
runtime.configure({instruction_limit = 100000})
~~~

<a id="stdlib-ffi"></a>

### `ffi`

Requires `ATOM_WITH_FFI` and host permission. Libraries and pointers carry native lifetimes. See [Foreign function interface](#foreign-function-interface) for descriptors, ownership, examples and the extension ABI. The fixture described there supplies the `native_fixture` binary used in several entries.

<a id="ffi-load"></a>

#### `ffi.load`

**Signature**

`ffi.load(path)`

**Description**

Opens a native shared library.

**Parameters**

Nonempty string path without embedded NUL.

**Returns**

Library handle.

**Behavior**

Uses the platform dynamic loader. The library remains live through its bindings and associated pointers. Close explicitly when finished.

**Errors**

File missing, loader incompatibility or dependent library failure.

**Example**

Build the [native C fixture](#native-c-library-binding) and pass its shared library path after `--`.

~~~atom
use ffi
use os
lib = ffi.load(os.args[0])
try:
    assert(type(lib) == library)
finally:
    ffi.close(lib)
~~~

<a id="ffi-extension"></a>

#### `ffi.extension`

**Signature**

`ffi.extension(path)`

**Description**

Opens an Atom extension and registers its exports.

**Parameters**

Nonempty string path to a library exporting atom_extension_v1.

**Returns**

Library handle exposing registered values and functions.

**Behavior**

Runs native initialization synchronously. Exported functions depend on the opened handle.

**Errors**

Load, missing entry symbol or extension initialization failure.

**Example**

Build the [C extension](#native-extension-modules) and pass its shared library path after `--`.

~~~atom
use ffi
use os
lib = ffi.extension(os.args[0])
try:
    print(lib.greet())
finally:
    ffi.close(lib)
~~~

<a id="ffi-close"></a>

#### `ffi.close`

**Signature**

`ffi.close(library)`

**Description**

Closes a loaded library.

**Parameters**

Open library handle.

**Returns**

Null.

**Behavior**

Invalidates its bound functions, extensions and associated symbol pointers. Retires library call plans.

**Errors**

Closed/in-use library or OS unload failure.

**Example**

Build the [native C fixture](#native-c-library-binding) and pass its shared library path after `--`.

~~~atom
use ffi
use os
lib = ffi.load(os.args[0])
ffi.close(lib)
~~~

<a id="ffi-symbol"></a>

#### `ffi.symbol`

**Signature**

`ffi.symbol(library, name)`

**Description**

Resolves one native symbol address.

**Parameters**

Open library and nonempty string symbol name.

**Returns**

Borrowed opaque pointer.

**Behavior**

Keeps its library alive. Releasing it is the library's responsibility.

**Errors**

Missing symbol or closed library.

**Example**

Build the [native C fixture](#native-c-library-binding) and pass its shared library path after `--`.

~~~atom
use ffi
use os
lib = ffi.load(os.args[0])
try:
    assert(type(ffi.symbol(lib, 'twice')) == ptr)
finally:
    ffi.close(lib)
~~~

<a id="ffi-bind"></a>

#### `ffi.bind`

**Signature**

`ffi.bind(library, name, parameters, result[, fixed_count])`

**Description**

Builds a callable native signature.

**Parameters**

Open library, string symbol, array of up to 254 descriptors, return descriptor and optional signed number of fixed arguments, from 1 through one fewer than the parameter count.

**Returns**

Atom function.

**Behavior**

Uses the host default ABI and installs the function under that name on the library handle. Calls use the exact descriptor count.

**Errors**

Missing symbol, unsupported ABI shape, invalid variadic signature, bad values or invocation after close.

**Example**

Build the [native C fixture](#native-c-library-binding) and pass its shared library path after `--`.

~~~atom
use ffi
use os
lib = ffi.load(os.args[0])
try:
    twice = ffi.bind(lib, 'twice', [i32], i32)
    assert(twice(7) == 14)
finally:
    ffi.close(lib)
~~~

<a id="ffi-alloc"></a>

#### `ffi.alloc`

**Signature**

`ffi.alloc(count)`

**Description**

Allocates C-compatible native storage.

**Parameters**

Positive signed byte count fitting size_t.

**Returns**

Owned pointer.

**Behavior**

Zero-fills bytes. Uses the host native allocator pair when configured.

**Errors**

Invalid count or allocation failure.

**Example**

~~~atom
use ffi
p = ffi.alloc(32)
assert(type(p) == ptr)
ffi.free(p)
~~~

<a id="ffi-free"></a>

#### `ffi.free`

**Signature**

`ffi.free(pointer)`

**Description**

Releases an owned native allocation, packed address or callback.

**Parameters**

Live pointer from alloc, address or callback.

**Returns**

Null.

**Behavior**

Frees native allocation, unpins storage or releases callback code. All aliases observe invalidation.

**Errors**

Released, borrowed or in-use pointer.

**Example**

~~~atom
use ffi
p = ffi.alloc(16)
ffi.free(p)
~~~

<a id="ffi-address"></a>

#### `ffi.address`

**Signature**

`ffi.address(value)`

**Description**

Gets a pointer into packed storage.

**Parameters**

Valid packed value.

**Returns**

Pinned pointer, or null if its storage has no address.

**Behavior**

Keeps storage alive and guards against growth requiring relocation or removal until released.

**Errors**

Invalid packed view or wrong type.

**Example**

~~~atom
use ffi
buffer = create(u8, 8)
p = ffi.address(buffer)
assert(type(p) == ptr)
ffi.free(p)
~~~

<a id="ffi-callback"></a>

#### `ffi.callback`

**Signature**

`ffi.callback(entry, parameters, result)`

**Description**

Creates an executable callback address.

**Parameters**

Atom function, array of up to 254 native parameter descriptors, native result descriptor. Callback result cstring is unavailable.

**Returns**

Owned pointer to callable machine code.

**Behavior**

Keep the pointer live. Atom reentry is allowed only within an active synchronous FFI call on the right VM and thread. Callback errors propagate out of the enclosing native call.

**Errors**

Unsupported descriptor or executable closure failure. Invocations in another context return zero to C.

**Example**

Build the [native C fixture](#native-c-library-binding) and pass its shared library path after `--`.

~~~atom
use ffi
use os

func increment(value):
    return value + 1

lib = ffi.load(os.args[0])
try:
    apply = ffi.bind(lib, 'apply', [ptr, i32], i32)
    handler = ffi.callback(increment, [i32], i32)
    try:
        assert(apply(handler, 7) == 8)
    finally:
        ffi.free(handler)
finally:
    ffi.close(lib)
~~~

<a id="stdlib-archive"></a>

### `archive`

Requires `ATOM_WITH_ARCHIVE`. Compress/decompress use a zlib stream. ZIP operations are in-memory. Inputs can be raw packed bytes, or text interpreted as UTF-8 bytes. ZIP entries use safe relative names separated by slash. Empty, absolute, backslash-bearing, colon-bearing, dot or parent components are rejected. Directory entries are skipped when reading. Neither ZIP operation writes files to disk.

<a id="archive-compress"></a>

#### `archive.compress`

**Signature**

`archive.compress(data[, level])`

**Description**

Produces a zlib stream.

**Parameters**

Text or packed bytes, optional signed compression level 0 through 9, default miniz's default level.

**Returns**

Packed u8 stream.

**Behavior**

Reads its input without modification.

**Errors**

Oversized input or compression failure.

**Example**

~~~atom
use archive
use binary
assert(binary.text(archive.decompress(archive.compress('Atom'))) == 'Atom')
~~~

<a id="archive-decompress"></a>

#### `archive.decompress`

**Signature**

`archive.decompress(data[, max_output])`

**Description**

Reads a complete zlib stream into memory.

**Parameters**

Bytes/text and optional nonnegative signed byte cap, default 64 MiB.

**Returns**

Packed u8 bytes.

**Behavior**

Checks output size as it decompresses.

**Errors**

Malformed, truncated or trailing data, or output over limit.

**Example**

~~~atom
use archive
use binary
assert(binary.text(archive.decompress(archive.compress('abc'), 3)) == 'abc')
~~~

<a id="archive-zip"></a>

#### `archive.zip`

**Signature**

`archive.zip(entries)`

**Description**

Builds a ZIP archive.

**Parameters**

Dictionary of relative entry-name strings and text/packed entry data.

**Returns**

Packed u8 ZIP bytes.

**Behavior**

Creates entries in dictionary iteration order.

**Errors**

Invalid name, entry data type or ZIP backend error.

**Example**

~~~atom
use archive
z = archive.zip({['note.txt'] = 'Atom'})
assert(count(z) > 0)
~~~

<a id="archive-unzip"></a>

#### `archive.unzip`

**Signature**

`archive.unzip(data[, max_output])`

**Description**

Extracts ZIP file contents to memory.

**Parameters**

Packed ZIP bytes or text byte span, and optional nonnegative signed total extraction cap, default 64 MiB.

**Returns**

Dictionary of names to packed u8 data.

**Behavior**

Skips directory entries and validates each filename.

**Errors**

Invalid archive, duplicate/unsafe name, failed extraction or cap exceeded.

**Example**

~~~atom
use archive
use binary
z = archive.zip({['note.txt'] = 'Atom'})
assert(binary.text(archive.unzip(z)['note.txt']) == 'Atom')
~~~

<a id="archive-list"></a>

#### `archive.list`

**Signature**

`archive.list(data)`

**Description**

Inspects ZIP entries without extracting them.

**Parameters**

Packed ZIP bytes or text byte span.

**Returns**

Dictionary of entry names to unsigned uncompressed sizes.

**Behavior**

Skips directories and validates file entries and names.

**Errors**

Malformed ZIP or duplicate/unsafe name.

**Example**

~~~atom
use archive
assert(archive.list(archive.zip({['note.txt'] = 'Atom'}))['note.txt'] == 4)
~~~

<a id="stdlib-sqlite"></a>

### `sqlite`

Requires `ATOM_WITH_SQLITE`. A database handle belongs to one VM. Use `open` then `exec`, `query` or `transaction`, and `close` when finished. A file-backed database needs filesystem permission. Without it, ATTACH and DETACH are denied even for an in-memory database. SQLite defensive mode is enabled and trusted schema is disabled. Use one SQL statement per call. Bound parameters allow null, booleans (as integer 0/1), signed integers, unsigned integers up to i64 max, floats, char/string as UTF-8 text, or packed data as a copied BLOB.

<a id="sqlite-open"></a>

#### `sqlite.open`

**Signature**

`sqlite.open([filename[, read_only]])`

**Description**

Opens a database.

**Parameters**

Nonempty filename string (default :memory:) and optional boolean read_only (default false).

**Returns**

Database handle.

**Behavior**

Read/write opens or creates. Read-only opens an existing file. Each in-memory open creates a separate DB.

**Errors**

Invalid path, denied file capability or SQLite open failure.

**Example**

~~~atom
use sqlite
db = sqlite.open()
assert(type(db) == database)
sqlite.close(db)
~~~

<a id="sqlite-close"></a>

#### `sqlite.close`

**Signature**

`sqlite.close(connection)`

**Description**

Closes a database.

**Parameters**

Open connection owned by the VM.

**Returns**

Null.

**Behavior**

Releases the connection. Close after completing transactions.

**Errors**

Closed/wrong owner, active managed transaction or SQLite close failure.

**Example**

~~~atom
use sqlite
db = sqlite.open(':memory:')
sqlite.close(db)
~~~

<a id="sqlite-exec"></a>

#### `sqlite.exec`

**Signature**

`sqlite.exec(connection, statement[, parameters])`

**Description**

Executes one prepared SQL statement.

**Parameters**

Connection, nonempty SQL string, optional positional array containing exactly the bound parameter count.

**Returns**

Signed delta in SQLite total changes.

**Behavior**

Steps through and discards returned rows. Finalizes the statement.

**Errors**

SQL, parameter count/type, connection or execution error.

**Example**

~~~atom
use sqlite
db = sqlite.open()
sqlite.exec(db, 'create table notes (body text)')
assert(sqlite.exec(db, 'insert into notes values (?)', ['Atom']) == 1)
sqlite.close(db)
~~~

<a id="sqlite-query"></a>

#### `sqlite.query`

**Signature**

`sqlite.query(connection, statement[, parameters])`

**Description**

Executes a statement and materializes rows.

**Parameters**

Connection, SQL string, optional positional parameter array.

**Returns**

Array of dictionaries keyed by SQL result column name. SQL values map to null, i64, f64, string or packed BLOB.

**Behavior**

Duplicate column names overwrite earlier ones in the row. Use SQL aliases for distinct keys. A query can also mutate the database if its SQL does.

**Errors**

Statement/parameter error, invalid UTF-8 text result or closed connection.

**Example**

~~~atom
use sqlite
db = sqlite.open()
assert(sqlite.query(db, 'select ? as title', ['Atom'])[0].title == 'Atom')
sqlite.close(db)
~~~

<a id="sqlite-transaction"></a>

#### `sqlite.transaction`

**Signature**

`sqlite.transaction(connection, callback)`

**Description**

Runs a callback under a SQLite savepoint.

**Parameters**

Connection and function accepting that connection.

**Returns**

Callback's returned value.

**Behavior**

Releases the savepoint on success. Attempts rollback and release when the callback or commit fails. Nested calls use separate savepoints.

**Errors**

Callback or SQLite error, or invalid connection.

**Example**

~~~atom
use sqlite
func insert(db):
    return sqlite.exec(db, 'insert into notes values (?)', ['Atom'])
db = sqlite.open()
sqlite.exec(db, 'create table notes (body text)')
assert(sqlite.transaction(db, insert) == 1)
sqlite.close(db)
~~~

<a id="stdlib-resource"></a>

### `resource`

Available when a host supplies a named resource loader. Packaged applications install a loader for embedded assets.

<a id="resource-read"></a>

#### `resource.read`

**Signature**

`resource.read(name)`

**Description**

Copies one embedded or host-provided resource.

**Parameters**

Nonempty string resource name without embedded NUL.

**Returns**

Packed u8 bytes.

**Behavior**

Copies into managed storage. The packaged resource remains part of the executable.

**Errors**

Missing resource, invalid name or missing loader/module.

**Example**

Package this source with `--resource title=title.txt` as shown in [Embedded assets](#embedded-assets).

~~~atom
use binary
use resource
print(binary.text(resource.read('title')))
~~~
## Foreign function interface

### Describe the C ABI

FFI uses libffi and the host's default C calling convention. Load an ABI-compatible shared library for the same OS and process architecture. Linux commonly uses `.so` (possibly with a version suffix), macOS uses `.dylib`, and Windows uses `.dll`. Pass an explicit path for a bundled library. A bare name uses the OS loader's search rules. Atom passes the path through to `dlopen` on Unix or `LoadLibraryW` on Windows. Use exported C symbol names. C++ libraries can expose an `extern "C"` wrapper. A caller cannot select a different calling convention through `ffi.bind`. Create a C wrapper for symbols whose ABI the binder cannot represent.

| C representation | Atom FFI descriptor |
| --- | --- |
| `int8_t`, `int16_t`, `int32_t`, `int64_t` | `i8`, `i16`, `i32`, `i64` |
| `uint8_t`, `uint16_t`, `uint32_t`, `uint64_t` | `u8`, `u16`, `u32`, `u64` |
| `float`, `double` | `f32`, `f64` |
| 8-bit boolean ABI | `bool`. Match the C parameter's actual ABI. |
| 32-bit Unicode scalar | `char`. For a C single-byte char use `i8` or `u8` according to the declared type and target. |
| `void *`, opaque handles, typed data pointers, function pointers | `ptr`. Supply null, an appropriate native pointer or packed storage. Only use packed storage for compatible data pointers. |
| NUL-terminated UTF-8 `const char *` | `cstring`. Value can be a char, a string or null for ordinary native calls. |
| `void` | `void` return only. Atom receives null. |
| Native struct by value | Record layout with scalar and supported nested record fields, matching libffi's reported layout. |

For C `long`, `size_t`, `intptr_t`, enum and system typedefs, select the descriptor using the target C header and ABI. For example, Windows x86-64 C `long` is 32-bit even though `size_t` is 64-bit. Native pointer and C string descriptors are signature types, with no direct packed field storage. Use a wrapper for unions, bitfields, pointer-bearing records passed by value, non-default calling conventions and structs whose layout libffi rejects. A packed array with the matching scalar or record layout can be passed behind a pointer along with a count. There is no automatic C-array length argument.

Describe parameters in order and supply a return descriptor. Binds are exact-arity. For a variadic function supply the number of fixed parameters as the fifth argument and include the promoted descriptor of every trailing argument. Usual C promotions include `float` to `double` and narrow integers to `int` where representable. Make a separate binding for each arity/type pattern. Libffi validates supported signature layouts. It cannot determine the symbol's actual C declaration.

A by-value record argument must be a packed record with structurally matching fields, sizes and offsets. A returned record is copied into an owning packed value. Arrays inside records are supported as packed storage but do not form a by-value libffi parameter or result. Use an explicit pointer when a fixed inline array or non-native packing is required by C, verify offsets, and pass a pointer to the storage container.

### Ownership and call boundaries

- A `cstring` parameter uses the Atom string's UTF-8 buffer for the call or encodes a char as a temporary C string. Embedded NUL is rejected. Pass null for a C null pointer. Treat the supplied storage as read-only. A returned `cstring` is copied or becomes null. Use a `ptr` return and the C library's release function when the API transfers ownership. A copied string does not release its C source.
- `ffi.alloc(count)` allocates zeroed native memory. `ffi.free` releases it. Do not use the address after release. To read a C out parameter directly in Atom, create a one-element packed buffer of the corresponding type, pass it as `ptr`, and index its first element after the call.
- Packed storage passed directly as `ptr` is borrowed and pinned for the call only. Use `ffi.address` to pin explicitly if the native code retains the address. Release the pin with `ffi.free` once the native user has stopped. Keep enough bytes for all C accesses and check layout/alignment before exposing storage.
- `ffi.symbol` and ordinary C pointer returns are borrowed pointer wrappers. Use the documented release function of the foreign API if it returns owned memory or a handle. `ffi.free` is for allocations, pins and callbacks acquired through Atom's own FFI API. Keep the library open while any binding, handle, opaque symbol address or native operation can still need it.
- `ffi.callback` returns executable native code tied to its VM. Reentry works during an active synchronous FFI call on the original thread in that VM. An invocation outside that context returns a zero value. Pointer arguments received by a callback are borrowed. Retain them only when the native API guarantees the referenced storage outlives the callback. Callback failure returns zero to C and becomes an Atom error when the native call returns. Unregister the callback on the native side before freeing the pointer. Hold a strong reference to the pointer the entire time C might call it. Executable memory restrictions can prevent creation. Coroutines cannot yield through this native boundary.
- Atom checks what it can before crossing into C. The foreign library can read or write process memory and can block without observing Atom's cancellation or instruction limits. Match function signatures, allocation sizes, array lengths, storage mutability and ownership to the native API.

### Native extension modules

A native extension includes `atom_extension.h` and exports `atom_extension_v1` using `ATOM_EXTENSION_EXPORT`. `ffi.extension(path)` opens the library, invokes initialization and returns a library handle for its registered members. The ABI version is `ATOM_EXTENSION_ABI` (1).

The initializer receives an `AtomExtension` with `api`, `vm`, an opaque registry `context`, `function(context, name, AtomNative, function_context)` and `value(context, name, AtomValue)`. Return the registration status. The supplied extension and registry context are valid for initialization. Registered callbacks may retain the API table, whose fields are `version`, `error`, `string`, `string_bytes`, `array`, `dict`, `get`, `set`, `append` and `call`. Their callback signatures and behavior correspond to the embedding functions below. Use that table to avoid linking a separate Atom runtime into the extension. Keep the loaded extension live while its code is in use.

Save as `extension.c` and compile with the SDK include directory. Linux uses `cc -std=c17 -shared -fPIC -I atom-sdk/include extension.c -o greeting.so`. On macOS use `-dynamiclib` and `greeting.dylib`. On MinGW use `-shared` and `greeting.dll`.

~~~c
#include <atom_extension.h>

static AtomStatus greet(AtomVM *vm, void *context, size_t argc,
                        const AtomValue *argv, AtomValue *result)
{
    const AtomExtensionAPI *api = context;
    (void)argv;
    if (argc != 0) return api->error(vm, "greet takes no arguments");
    return api->string("Hello from C", 12, result);
}

ATOM_EXTENSION_EXPORT AtomStatus atom_extension_v1(const AtomExtension *extension)
{
    if (extension->api->version != ATOM_EXTENSION_ABI) return ATOM_RUNTIME_ERROR;
    return extension->function(extension->context, "greet", greet,
                               (void *)extension->api);
}
~~~

Save as `extension.atom`. Run `atom run extension.atom -- ./greeting.so` or give the corresponding platform filename.

~~~atom
use ffi
use os

library = ffi.extension(os.args[0])
try:
    assert(library.greet() == 'Hello from C')
finally:
    ffi.close(library)
~~~

## Embedding Atom

Install the SDK as shown under [Install the toolchain](#install-the-toolchain). Include `atom.h`. Link `Atom::Static` for a statically linked Atom runtime or `Atom::Shared` for the shared embedding library, if built. In a direct compiler invocation, link the corresponding library and all required dependencies for a static link. CMake supplies target include paths, definitions and transitive libraries. A shared deployment must make the shared library and any dependencies discoverable by the operating system at runtime.

A VM has one owning thread. Call `atom_thread_attach` on a host-created thread before using the API there. Release its Atom resources and call `atom_thread_detach` before leaving the thread. Different VMs can run on separate attached threads. To request cancellation from elsewhere use `atom_interrupt`, while ensuring the VM remains live. Roots keep managed values reachable from native heap data. Do not store an unrooted managed object solely in an unscanned external allocation.

For worker-first startup, attach the worker before its first Atom call and detach it after releasing its resources. The first explicit attachment owns the collector registration that Atom creates during startup. Other attached threads can continue using Atom after that worker exits. A host that initializes Atom implicitly, for example through `atom_vm_new`, keeps that initializing thread alive while using the runtime.

Atom's garbage collector manages script objects and keeps values referenced by active frames alive. The operating system provides a separate native stack for each thread. `AtomConfig.call_limit` limits logical call depth and defaults to 256. The default is intended for ordinary use. An embedding host can set a lower limit when it needs to cap recursion further.

On Linux, macOS, and Windows, Atom also checks the remaining native stack when the operating system can report its bounds. If execution reaches the reserved margin, Atom returns `ATOM_LIMIT` with a native stack diagnostic. The logical limit still applies and provides the fallback when stack bounds are unavailable. The amount of native stack used at a given logical depth depends on the backend, the platform, and the host code already on the stack. Hosts that use deliberately small threads or reenter Atom from native callbacks can exercise those paths on their target builds to verify that the stack has room.

### Managed allocation limits

A C app can give each Atom VM a memory budget for things like strings, collections, and packed buffers. Atom also counts its bookkeeping for those allocations. Memory allocated directly by C libraries, the garbage collector's own bookkeeping, and other process memory are outside this budget.

Set `heap_limit` in bytes before creating the VM. This gives it 16 MiB.

~~~c
AtomConfig config = {.heap_limit = 16 * 1024 * 1024};
AtomVM *vm = atom_vm_new(&config);
~~~

A value of zero leaves the VM's budget off. Workers get the same limit and each tracks its own usage. Use `atom_vm_heap_bytes(vm)` to see how much the VM is tracking. To cap garbage collector growth across the whole process, use `atom_set_heap_limit`.

Use `AtomRoot` when you keep an Atom value across host calls or store it in C heap memory. Host-installed BDWGC finalizers can bring an object back after Atom has removed its charge. That requires explicit integration with Atom's accounting.

### Configuration and ABI types

Pass a zero-initialized `AtomConfig` with the desired fields filled in. A null config also takes defaults. Passing the struct copies its configuration. Keep the callback contexts it references valid for every call that can use them, including worker or allocator finalization when applicable. These are host settings.

| Fields | Behavior |
| --- | --- |
| `write`, `write_context` | Console sink. With no sink, script `print` raises. The callback returns true if it consumed the indicated bytes. |
| `load_module`, `release_module`, `module_context` | Source loader and optional release callback. For successful loads return source bytes and a canonical, nonempty filename. Buffer and filename remain valid until release. With no loader, quoted file imports are disabled. |
| `load_resource`, `resource_context` | Resolves named resources. Return bytes and length, kept valid while Atom copies them. Enables the resource module when selected. |
| `allow_files`, `allow_network`, `allow_ffi`, `allow_process` | Defaults false. Enable the relevant capability and registration of dependent modules or process members. File imports are separately controlled by the source loader. Grant these capabilities only for code trusted with their effects on the host process. |
| `core_only`, `modules`, `module_count` | Core-only disables automatic module registration. A non-null list filters automatic modules by exact name. A non-null empty list selects none. The host can explicitly register its own modules. |
| `share_loaders_with_workers` | Defaults false. Opt in only when the source and resource callbacks and their contexts support concurrent calls. |
| `argc`, `argv` | UTF-8 argument strings used to initialize `os.args`. Provide a valid array with `argc` entries. |
| `jit` | Requests MIR JIT when built and supported. Defaults false. |
| `instruction_limit`, `call_limit` | Instruction budget zero means unlimited. Call depth zero selects the default of 256. Limits are applied to top-level runs and calls, and inherited by workers. |
| `heap_limit` | Per-VM managed allocation budget in bytes. Zero leaves allocations unmetered. Inherited separately by workers. |
| `allocate_native`, `free_native`, `native_memory_context` | Optional matched allocator pair for `ffi.alloc`. The allocator must supply malloc-aligned memory. Its context must survive all owned pointers and their finalizers. |

`AtomValue` is a tagged C structure with an `AtomType`, a numeric representation byte and a union. Inspect the tag before reading the matching union field. Use `as.boolean`, `as.integer`, `as.unsigned_integer`, `as.real`, or `as.character` for the immediate representations. Descriptor IDs occupy `as.unsigned_integer`. Managed objects use `as.object`. The public tag list is `ATOM_NULL`, `ATOM_BOOL`, `ATOM_INT`, `ATOM_UINT`, `ATOM_FLOAT`, `ATOM_CHAR`, `ATOM_STRING`, `ATOM_ARRAY`, `ATOM_DICT`, `ATOM_TABLE`, `ATOM_RANGE`, `ATOM_FUNCTION`, `ATOM_TYPE`, `ATOM_PACKED`, `ATOM_MODULE`, `ATOM_POINTER`, `ATOM_LIBRARY`, `ATOM_FILE`, `ATOM_COROUTINE`, `ATOM_TASK`, `ATOM_CHANNEL`, `ATOM_SOCKET`, `ATOM_PROCESS`, `ATOM_DATABASE` and `ATOM_LAYOUT`.

`AtomSource` contains `filename`, `source` and byte `length`. `AtomWrite` is `bool (*)(void *, const char *, size_t)`. `AtomNative` is `AtomStatus (*)(AtomVM *, void *, size_t, const AtomValue *, AtomValue *)`. It receives the VM, registered C context, argument count, borrowed argument array and result slot. On success set the result and return `ATOM_OK`. For a script exception return `atom_error(vm, message)`. Module and resource loaders return a boolean success result. The release callback receives the source returned by its paired loader. Loader callbacks receive the context from the configuration.

### Public embedding functions

These signatures are from `atom.h`. When a call returns `AtomStatus`, check it before using output slots. Status values are `ATOM_OK`, `ATOM_SYNTAX_ERROR`, `ATOM_COMPILE_ERROR`, `ATOM_BYTECODE_ERROR`, `ATOM_RUNTIME_ERROR`, `ATOM_INTERRUPTED`, `ATOM_LIMIT`, `ATOM_NO_MEMORY` and `ATOM_IO_ERROR`.

| Signature | Behavior |
| --- | --- |
| `AtomVM *atom_vm_new(const AtomConfig *config)` | Creates a configured VM or returns NULL on setup failure. |
| `void atom_vm_free(AtomVM *vm)` | Tears down the VM, cancelling and joining its workers and releasing its registered execution resources. Null is accepted. Release native handles and roots explicitly when finished. |
| `const AtomDiagnostic *atom_diagnostic(const AtomVM *vm)` | Returns a borrowed diagnostic with status, filename, line, column, message and trace, or NULL for a null VM. Copy fields to retain them across later VM operations. |
| `AtomStatus atom_error(AtomVM *vm, const char *message)` | Records and returns a runtime error for a native callback. |
| `void atom_interrupt(AtomVM *vm)` | Requests interruption of the active execution, including calls that poll for cancellation. May be called from another thread while the VM is live. |
| `void atom_collect(AtomVM *vm)` | Requests collector work for non-null VM. The collector is process-wide. |
| `void atom_set_heap_limit(size_t bytes)` | Sets the process-wide collector heap growth limit. Zero removes the limit. |
| `size_t atom_vm_heap_bytes(const AtomVM *vm)` | Reports charged bytes for the current VM budget, or zero for an unmetered/null VM. |
| `void atom_profile_enable(AtomVM *vm, bool enabled)` | Toggles execution counters. Enabling from disabled resets counters except JIT compilation count. |
| `bool atom_profile_read(const AtomVM *vm, AtomProfile *profile)` | Copies profile fields, returning false for null input or destination. See `runtime.profile` for the fields. |
| `bool atom_thread_attach(void)` | Registers a host-created thread with the collector, including already registered threads. False means the thread setup failed. |
| `void atom_thread_detach(void)` | Detaches a thread registered by Atom's attach call. |
| `AtomStatus atom_packed_bytes(AtomVM *vm, AtomValue packed, void **bytes, size_t *length)` | Borrows writable packed bytes and size. Keep the value live. Storage relocation or invalidation can invalidate the pointer. The API does not pin the span. |
| `AtomStatus atom_compile(AtomVM *vm, const AtomSource *source, AtomProgram **program)` | Compiles UTF-8 source to a rooted program handle. Caller frees it. |
| `AtomStatus atom_decode(AtomVM *vm, const void *bytes, size_t length, AtomProgram **program)` | Validates and decodes serialized bytecode to a program handle. Caller frees it. |
| `void atom_program_free(AtomProgram *program)` | Releases the caller's program handle. Null is accepted. |
| `AtomStatus atom_encode(const AtomProgram *program, AtomWrite write, void *context)` | Writes versioned bytecode through the sink. |
| `AtomStatus atom_disassemble(const AtomProgram *program, AtomWrite write, void *context)` | Streams a human-readable bytecode listing. |
| `AtomStatus atom_run(AtomVM *vm, const AtomProgram *program, AtomValue *result)` | Executes a compiled/decoded program. An explicit return gives its value, otherwise the result is an export namespace. Pass NULL to ignore result. |
| `AtomStatus atom_eval(AtomVM *vm, const AtomSource *source, AtomValue *result)` | Compiles and runs source, then frees the temporary program handle. |
| `AtomStatus atom_eval_interactive(AtomVM *vm, const AtomSource *source, AtomValue *result)` | Runs source with persistent interactive bindings and returns the interactive result. |
| `AtomStatus atom_format_source(AtomVM *vm, const AtomSource *source, AtomWrite write, void *context)` | Formats source and emits it through the sink. |
| `bool atom_source_continues(AtomVM *vm, const AtomSource *source)` | Checks whether the REPL should read additional source. |
| `AtomStatus atom_write_value(AtomValue value, AtomWrite write, void *context)` | Sends the display representation through a sink. |
| `AtomStatus atom_call(AtomVM *vm, AtomValue function, size_t argc, const AtomValue *argv, AtomValue *result)` | Calls an Atom function with positional values. Pass NULL result to discard it. |
| `AtomValue atom_null(void)` | Constructs null. |
| `AtomValue atom_bool(bool value)` | Constructs a boolean. |
| `AtomValue atom_int(int64_t value)` | Constructs an i64. |
| `AtomValue atom_uint(uint64_t value)` | Constructs a u64. |
| `AtomValue atom_float(double value)` | Constructs an f64. |
| `AtomStatus atom_char(uint32_t scalar, AtomValue *result)` | Constructs a char if the scalar is valid Unicode. |
| `AtomStatus atom_string(const char *bytes, size_t length, AtomValue *result)` | Validates and copies UTF-8 into an Atom string, even for one scalar. |
| `bool atom_string_bytes(AtomValue value, const char **bytes, size_t *length)` | Borrows a string's byte span and length. Returns false for nonstrings. Either output may be omitted. Keep the string live. |
| `AtomStatus atom_array(AtomValue *result)` | Creates an empty array. |
| `AtomStatus atom_dict(AtomValue *result)` | Creates an empty dictionary. |
| `AtomStatus atom_get(AtomVM *vm, AtomValue collection, AtomValue key, AtomValue *result)` | Performs the runtime's indexed access. |
| `AtomStatus atom_set(AtomVM *vm, AtomValue collection, AtomValue key, AtomValue value)` | Performs the runtime's indexed assignment. |
| `AtomStatus atom_append(AtomVM *vm, AtomValue collection, AtomValue value)` | Appends to a sequential mutable collection, including a growable packed array. |
| `AtomStatus atom_register(AtomVM *vm, const char *name, AtomNative call, void *context)` | Registers a native callable as a VM builtin. Keep native code and callback context valid while callable. |
| `AtomStatus atom_register_module(AtomVM *vm, const char *name, AtomValue exports)` | Registers a dictionary/module under a name accessible through unquoted `use`. |
| `AtomStatus atom_module_get(AtomVM *vm, AtomValue module, const char *name, AtomValue *result)` | Reads a named export, yielding null for a missing member. |
| `AtomRoot *atom_root_new(AtomValue value)` | Allocates a GC-visible host root, returning NULL on failure. |
| `AtomValue atom_root_get(const AtomRoot *root)` | Reads a root's value, or null for a null root. |
| `void atom_root_set(AtomRoot *root, AtomValue value)` | Replaces the reference held by a live root. |
| `void atom_root_free(AtomRoot *root)` | Releases a root. Free each acquired root once. |

### Native companion headers

The installed `atom_native.h` API supports generated code, publishing and source loaders. Match generated C to the runtime's `ATOM_NATIVE_ABI` (7 in this source snapshot). `AtomNativeEntry` is `int (*)(AtomNativeFrame *)`. Generated entries exchange VM execution state using the frame protocol. Use `atom.h` for normal embedding and the following APIs when integrating generated native programs.

| Signature | Behavior |
| --- | --- |
| `int atom_native_step(AtomNativeFrame *frame, unsigned pc)` | Runs a VM step from generated code. |
| `int atom_native_call(AtomNativeFrame *frame, unsigned pc)` | Executes a bytecode call at the given native frame position. |
| `int atom_native_tick(AtomNativeFrame *frame, unsigned pc)` | Accounts for a native instruction and checks execution limits/interrupts. |
| `int atom_native_pc(AtomNativeFrame *frame)` | Reads the saved bytecode instruction index. |
| `AtomValue *atom_native_registers(AtomNativeFrame *frame)` | Borrows the frame's value registers. |
| `const AtomValue *atom_native_constants(AtomNativeFrame *frame)` | Borrows the compiled constant array. |
| `int atom_native_record_pair(AtomNativeFrame *frame, unsigned receiver, unsigned fields)` | Checks/caches the packed-field locations used by generated paired field access. |
| `int atom_native_account(AtomNativeFrame *frame, unsigned pc, bool poll)` | Inline helper that calls tick when accounting or polling is required. |
| `AtomStatus atom_run_native(AtomVM *vm, const AtomProgram *program, unsigned abi, size_t count, const AtomNativeEntry *functions, AtomValue *out)` | Runs with a matching ABI and table of generated entries. |
| `bool atom_set_native_modules(AtomVM *vm, unsigned abi, const AtomNativeModule *modules, size_t count)` | Supplies a matching packaged native module table. Descriptor data must remain live while used by the VM. |
| `int atom_windows_main(int (*entry)(int, char **))` | Windows helper to call a CLI entry with UTF-8 arguments. |
| `bool atom_file_read(const char *path, char **data, size_t *length)` | Reads a file into a malloc-owned buffer. Caller frees it. |
| `char *atom_file_canonical(const char *path)` | Resolves an existing path to a malloc-owned canonical string. Returns NULL on failure. |
| `bool atom_file_module_load(void *context, const char *importer, const char *name, AtomSource *source)` | Default relative/absolute source loader, with matching release callback. |
| `void atom_file_module_release(void *context, const AtomSource *source)` | Frees source bytes and canonical filename allocated by a file loader. |
| `bool atom_path_module_load(void *context, const char *importer, const char *name, AtomSource *source)` | File loader with search directories supplied as `AtomModulePaths`. |
| `bool atom_visit_file_imports(const AtomProgram *program, AtomImportVisitor visitor, void *context)` | Visits compiled file import declarations with importer and path. False indicates failure or a visitor stop. |
| `bool atom_package_open(AtomPackage *package, const void *data, size_t size)` | Parses a package into borrowed spans. Keep its backing data alive. |
| `void atom_package_config(AtomPackage *package, AtomConfig *config)` | Installs package-backed module/resource loaders. Keep the package and its bytes live for execution. |
| `AtomStatus atom_native_register_module(AtomVM *vm, const char *name, AtomNativeModuleInit initialize, unsigned permission)` | Registers a compiled standard module through its initializer if the configuration requests and permits it. Permission constants cover resources, files, network and FFI. |
| `AtomStatus atom_emit_packaged_c(const AtomProgram *program, const AtomNativePackage *package, AtomWrite write, void *context)` | Emits native C with package data, modules and optional module pruning. |
| `AtomStatus atom_emit_c(const AtomProgram *program, AtomWrite write, void *context)` | Emits native C for the program without a supplied package. |
| `bool atom_add_i64(int64_t a, int64_t b, int64_t *result)`, `atom_sub_i64`, `atom_mul_i64`, `atom_mod_i64` with the same parameter types | Inline checked native integer arithmetic. False signals overflow on add/subtract/multiply or zero divisor on modulo. Minimum i64 modulo -1 is zero. |

`atom_native_iter.h` provides `bool atom_iter_fast(const AtomNativeIterator *)` to test fast-path applicability, `AtomValue atom_iter_key(uint64_t)` to represent a sequence index as signed or unsigned, and `bool atom_iter_advance(AtomNativeIterator *, AtomValue *key, AtomValue *value)` to advance a valid fast range or f64 iterator. These are generated-code helpers. Initialize and use ordinary Atom iteration in script code.

## Compilation and distribution

- `atom run` compiles source to register bytecode and executes it by default. Use `atom compile` or `atomc` to write bytecode. The `ATOMB` header identifies the bytecode format. Decoding validates operands, instruction structure, register use, closures, and control flow. Use matching toolchain releases. The bytecode file for an entry does not by itself bundle every source import.
- Use `atom run app.atom --jit` to request JIT execution. The optional MIR engine on Linux x86-64/ARM64 recognizes hot entries and loop backedges. There is a warm-up phase. In this build a function can become hot on its eighth call or after a backedge threshold based on prototype size. Executable-memory policy or unsupported paths can leave execution in the VM. Profile to confirm actual native entries.
- `atom emit-c app.atom -o app.c` emits C17 with native control flow and guarded operations plus packaged metadata, bytecode and runtime integration. `atom build app.atom -o app` emits and compiles that C and links the runtime. This is AOT execution, using shared runtime calls for dynamic operations. Generated C and the Atom SDK must match in native ABI. Use a target SDK built for the deployment architecture and C ABI.
- `atom build` needs the native C compiler and Atom link inputs. The CLI defaults to `cc` on Unix and `gcc` on Windows. Use `ATOM_CC` for a particular GCC or Clang executable. On Linux `--strip` removes symbol/debug data. `--debug` enables debug information in generated C output. Those flags are mutually exclusive. Debuggers inspect generated C and native runtime code.
- Ctrl-C during `atom build` stops compilation, terminates its compiler process trees, and removes temporary build files. Atom preserves the previous executable until the final replacement begins and exits with status 130 when it handles an interrupt.
- `atom publish app.atom -o app` on Linux or Windows appends a validated bytecode package to the CLI executable, which runs the package through the VM. It runs without a C compiler at publish or launch time. It uses the originating CLI's compiled module set rather than AOT's module selection.
- Both packagers include transitive file imports and named resources. Native builds select registered standard modules used in the packaged programs, together with needed runtime code. Neither distribution mechanism copies dynamically loaded native dependencies. Keep required shared libraries available, provide the deployed application with trust roots when applicable, and include Atom's MIT license and applicable dependency notices from the SDK.
- A Linux standalone executable still depends on the OS and target ABI. MinGW packages may require compiler support DLLs if shared support libraries were selected. macOS builds target the chosen system architecture and use the platform's runtime loader. Native applications use the loader, signing and distribution rules of their target.

Atom uses compact format 4 when the bytecode fits the v0.3.0 representation and format 5 when it needs independent binding slots within that compact layout. Format 6 supports 32-bit counts and operands and can carry compact and wide prototypes together. Each compact instruction occupies four bytes. Each wide instruction stores an opcode and three 32-bit fields in 16 bytes. The location map uses a logical instruction index in either layout.

MIR and generated-C AOT continue to lower eligible compact prototypes to native code. Wide prototypes use the VM in both modes, including calls originating in native code. Normal instruction limits, interruption, exceptions, and coroutine suspension apply across the transition. The disassembler labels wide prototypes.

In a paired Linux x86-64 test with GCC 16.2.0, a four-million-iteration loop took 1.11–1.12 times as long in a wide VM prototype as in a compact VM prototype. In an AOT executable the wide prototype took about 12 times as long because the compact loop ran as native code. The wide fixture used unreachable statements to force the wider instruction format. The measured gap applies to that loop.

### Representation and resource limits

Format 6 encodes instruction and prototype counts, constants, registers, binding slots, captures, call operands, branch targets, and text byte lengths in fields up to 32 bits wide. Some fields reserve a sentinel value. Host address space and allocation limits can be reached sooner, especially on wasm32. Native FFI signatures also depend on libffi's argument-count and target ABI constraints and on available native stack space.

The lexer and parser bound indentation, string interpolation, and recursive statement and expression nesting. A flat binary chain uses iterative parsing and compilation. VM hosts can impose independent call, instruction, and managed-memory budgets. The browser has [Playground resource limits](webassembly.md#limits), and AtomLS bounds the size and depth of editor analysis separately.

### Embedded assets

Save as `asset.atom`. Create `title.txt` in the working directory and package it with `atom build asset.atom -o asset-app --resource title=title.txt` or the corresponding `publish` command on a supported platform. Run the resulting executable.

~~~atom
use binary
use resource

print(binary.text(resource.read('title')))
~~~

An emitted C application can use the [embedding CMake project](#embedded-atom-application) with `app.c` as the source and `Atom::Static` as the target library.

## Performance guide

- Begin with the VM and representative data. Dynamic arrays and dictionaries fit heterogeneous application state and object-like records. Use packed storage for contiguous numeric loops, reusable layouts, structured binary I/O and native calls that need a predictable stride.
- Allocate a known packed capacity with `create(layout, count)`. Reuse layout descriptors, views and buffers where this fits the application. Ordinary packed element views alias their owner. Copy a view when ownership needs to be independent.
- Keep working sets and temporary output bounded. Join text fragments with `text.join` when building a large result from many parts. Text is immutable and repeated concatenation can allocate and copy each intermediate string. Scalar indices search UTF-8 bytes, so iterate directly when visiting all scalars.
- Consider batching calls crossing FFI and worker boundaries. A worker clones transferable state and has its own VM. Use workers when parallel jobs are large enough to justify startup and transfer. Use coroutines when a single thread needs to step multiple pieces of work cooperatively.
- Measure warm-up and steady execution separately. The repository benchmark driver measures startup, compilation, elapsed time, resident memory and artifact sizes for workloads in `benchmarks/workload.atom`. Its steady measurements compare warm-up and longer runs and check cumulative results. CLI profiling counts interpreter and native activity. It adds accounting overhead, so use separate regular runs for elapsed time.
- The conformance native-execution workload executed 92,188 instructions in each mode on the Linux build used to validate this reference. JIT reported 79,437 native instructions after warm-up and AOT 91,643. These counters establish which paths ran. Timing the workload under comparable conditions is required for a speed comparison.

## Editor and development tooling

### AtomLS

Build with `ATOM_BUILD_LSP=ON` and install the SDK to get `atomls` alongside `atom` and `atomc`. The language server speaks LSP over standard input and output. Editors start it with `atomls --stdio`. Run `atomls --version` to check the executable. Diagnostics, completion, definition navigation and formatting can be used on source files while editing. Workspace analysis sees open buffers and file imports. Completion for dynamically computed expressions depends on available information about the value.

### VS Code and VSCodium

Install the Atom Language VSIX with **Extensions → Install from VSIX**. Use a matching SDK on `PATH`, set `ATOM_HOME` to the SDK, or set `atom.toolchainPath` to the SDK or its bin directory. Override one executable with `atom.languageServerPath` or `atom.runtimePath`. **Atom: Show Toolchain Information** reports the executables in use.

Run **Atom: Run Project** to execute `main.atom` by default. `atom.projectEntry` selects a different file. `atom.programArguments` supplies arguments and `atom.executionMode` selects VM or an available JIT. The extension also contributes commands to run, check, compile, build, publish and start the REPL. A nearby `atom.project` can supply module search paths. Build the VSIX from the source checkout with Node.js and npm if needed.

~~~sh
mkdir -p dist
cd editors/vscode
npm ci --ignore-scripts
npm run package -- --out ../../dist/Atom-v0.3.1-vscode.vsix
~~~

### Neovim and Vim

Add the SDK's `share/atom/editors/vim` directory to `runtimepath` for filetype detection, syntax highlighting and indentation. For Neovim 0.11 or later, also add the `neovim` directory, then enable `atomls`. Set `ATOMLS` to override its executable path. For example, with the SDK installed as `atom-sdk` in the working directory:

~~~lua
local editors = vim.fn.fnamemodify('atom-sdk/share/atom/editors', ':p')
vim.opt.runtimepath:prepend(editors .. '/vim')
vim.opt.runtimepath:prepend(editors .. '/neovim')
vim.lsp.enable('atomls')
~~~

For Vim, enable filetype plugins and syntax with the installed Vim runtime:

~~~vim
execute 'set runtimepath^=' . fnameescape(fnamemodify('atom-sdk/share/atom/editors/vim', ':p'))
filetype plugin indent on
syntax enable
~~~

A Vim LSP client can launch `atomls --stdio` for the `atom` filetype. In the available Vim runtime, filetype detection and indentation load in Neovim, but the character-highlighting rule raises a regex error.

### Diagnostics and debugging

`atom check FILE` performs compiler diagnostics, `atom fmt FILE` formats source, and `atom disassemble FILE.atomb` inspects bytecode. Runtime errors report source locations and stack traces. Press **F5** in a saved Atom file to debug source in VS Code or VSCodium using the installed SDK. Set breakpoints, step through functions, and inspect variables and watches. The extension starts the adapter with `atom debug --stdio`. Use `atom build FILE -o EXE --debug` to inspect generated C and native code with a platform debugger.

## Complete application examples

### Hello World

Save the program in [Run your first program](#run-your-first-program) as `hello.atom`. It runs from source, bytecode, a native build or a published VM executable.

### Command-line calculator

Save as `calculator.atom`. The program reads two numbers and an operator from the command line.

~~~atom
use os

if count(os.args) != 3:
    print('Usage: calculator NUMBER OPERATOR NUMBER')
    os.exit(2)

try:
    left = convert(f64, os.args[0])
    op = os.args[1]
    right = convert(f64, os.args[2])

    if op == '+':
        print(left + right)
    elif op == '-':
        print(left - right)
    elif op == '*':
        print(left * right)
    elif op == '/':
        print(left / right)
    elif op == '**':
        print(left ** right)
    else:
        throw 'Unknown operator {op}'
catch problem:
    print(problem)
    os.exit(1)
~~~

Run this command. The quotes keep the shell from expanding the `*` into filenames.

~~~sh
atom run calculator.atom -- 12 '*' 7
~~~

~~~text
84
~~~

### Interactive text application

Read one line at a time from the terminal and respond to each command. Save this as `terminal.atom`. It uses FFI to call the system's C library. On systems with a different library name, pass its path after `--`.

~~~atom
use binary
use ffi
use os
use text

library_name = 'libc.so.6'

if os.platform == 'windows':
    library_name = 'msvcrt.dll'
elif os.platform == 'macos':
    library_name = '/usr/lib/libSystem.B.dylib'

lib = ffi.load(get(os.args, 0, library_name))
try:
    getchar = ffi.bind(lib, 'getchar', [], i32)
    fflush = ffi.bind(lib, 'fflush', [ptr], i32)

    commands = 0
    print('Enter help, count, or quit.')
    fflush(null)

    done = false
    while not done:
        line = create(u8, 0)
        loop_byte = getchar()

        while loop_byte >= 0 and loop_byte != 10:
            add(line, loop_byte)
            loop_byte = getchar()

        if loop_byte < 0 and count(line) == 0:
            break

        command = text.trim(binary.text(line))

        if command == 'quit':
            done = true
        elif command == 'count':
            print('Commands processed: {commands}')
        elif command == 'help':
            print('count reports how many earlier commands ran.')
        else:
            print('Unknown command: {command}')

        commands += 1
        fflush(null)
finally:
    ffi.close(lib)
~~~

Run `atom run terminal.atom`, then enter `help`, `count`, and `quit`, one per line. After `help`, `count` reports one earlier command.

~~~text
Enter help, count, or quit.
count reports how many earlier commands ran.
Commands processed: 1
~~~

### Dictionary-based inventory

Save as `inventory.atom`. Each call to `inventory` creates a fresh dictionary of items. Saving `player.deposit` in a variable keeps it tied to that player's inventory.

~~~atom
use collection

func inventory(owner):
    func deposit(self, name, amount = 1):
        assert(amount > 0, 'amount must be positive')
        self.items[name] = get(self.items, name, 0) + amount
        return self.items[name]

    func withdraw(self, name, amount = 1):
        assert(amount > 0, 'amount must be positive')
        remaining = get(self.items, name, 0) - amount
        assert(remaining >= 0, 'insufficient stock')

        if remaining == 0:
            remove(self.items, name)
        else:
            self.items[name] = remaining

        return remaining

    return {owner = owner, items = {}, deposit = deposit, withdraw = withdraw}

player = inventory('Rae')
deposit = player.deposit

deposit('torch', 3)
deposit('rope')

assert(player.withdraw('torch') == 2)

for name in collection.sort(collection.keys(player.items)):
    print('{player.owner}: {name} × {player.items[name]}')
~~~

Run `atom run inventory.atom`.

~~~text
Rae: rope × 1
Rae: torch × 2
~~~

### Multi-file application

Save as `catalog.atom`. This file exports a receipt function and keeps the price calculation private.

~~~atom
const shop = 'North Market'

func cents(quantity, unit_price):
    return quantity * unit_price

export func receipt(user, quantity, unit_price = 250):
    amount = cents(quantity, unit_price)
    return '{shop}: {user} owes {amount} cents'
~~~

Save as `shop.atom` in the same directory. It imports the receipt function and supplies the customer's name.

~~~atom
use os
use './catalog.atom' as catalog

customer = get(os.args, 0, 'Guest')

print(catalog.receipt(customer, 3))
~~~

Run `atom run shop.atom -- Rowan`.

~~~text
North Market: Rowan owes 750 cents
~~~

### JSON configuration loader

Save as `load-config.atom`. It reads two settings from JSON and checks that the volume is between 0 and 100. Use a build with the JSON and filesystem modules.

~~~atom
use json
use os

func load_settings(source):
    record = json.decode(source)
    assert(type(record) == dict, 'settings must be an object')

    volume = convert(i64, get(record, 'volume', 70))
    assert(volume >= 0 and volume <= 100, 'volume outside 0 to 100')

    return {theme = record.theme ?? 'light', volume = volume}

payload = '\{"theme":"dark","volume":55}'

if count(os.args) > 0:
    payload = read(os.args[0])

config = load_settings(payload)

print(json.encode(config, true))
~~~

Run `atom run load-config.atom` to use the sample settings. To read your own file, add `-- settings.json`.

~~~text
{
    "theme": "dark",
    "volume": 55
}
~~~

### File processing application

Save as `file-report.atom`. It counts lines and Unicode scalars in a UTF-8 file. A final newline ends the last line.

~~~atom
use os
use text

assert(count(os.args) == 1, 'usage: file-report FILE')

filename = os.args[0]
contents = read(filename)

lines = count(text.split(contents, '\n'))

if contents == '':
    lines = 0
elif text.ends(contents, '\n'):
    lines -= 1

print('{filename}: {lines} lines, {count(contents)} Unicode scalars')
~~~

Save this as `input.txt` with LF line endings and a newline after `café`.

~~~text
one
café
~~~

Run `atom run file-report.atom -- input.txt`.

~~~text
input.txt: 2 lines, 9 Unicode scalars
~~~

### Binary file reader and writer

Save as `binary-file.atom`. Give the two counters names and store each as a four-byte unsigned integer (`u32`). Write them together, then read them back using the same byte order.

~~~atom
use binary
use fs

layout = binary.layout({first = u32, second = u32})
counters = create(layout)
counters.first = 940
counters.second = 17

path = fs.temporary_file()

try:
    write(path, binary.pack(layout, counters, 'little'))

    bytes = read(path, 'rb')
    restored = binary.unpack(layout, bytes, 'little')

    print(restored.first, restored.second)
finally:
    fs.remove(path)
~~~

Run `atom run binary-file.atom`. The `finally` block removes the temporary file even if reading it fails.

~~~text
940 17
~~~

### HTTP client

Start the [HTTP server](#http-server) in another terminal. Save this program as `http-client.atom`. It sends a request to that server on your own machine.

~~~atom
use http
use os

port = convert(i64, get(os.args, 0, '18080'))

response = http.request({
    url = 'http://127.0.0.1:{port}/greet'
    query = {name = 'Ada'}
    headers = {accept = 'text/plain'}
    timeout = 5
})

assert(response.status == 200)
print(response.body)
~~~

Run `atom run http-client.atom -- 18080`. Use the same port you gave the server.

~~~text
Received /greet?name=Ada
~~~

### HTTP server

Save as `http-server.atom`. It listens on your machine and sends back the path it received.

~~~atom
use http
use net
use os

func respond(request):
    if request.method != 'GET':
        return {status = 405, body = 'method not allowed'}

    return {
        status = 200
        headers = {['content-type'] = 'text/plain; charset=utf-8'}
        body = 'Received {request.target}'
    }

port = convert(i64, get(os.args, 0, '18080'))
listener = http.listen('127.0.0.1', port, {timeout = 10})

try:
    http.serve(listener, respond, 1)
finally:
    net.close(listener)
~~~

Run `atom run http-server.atom -- 18080`, then run the [HTTP client](#http-client) on the same port within ten seconds. The reply appears in the client's terminal. The server closes after serving one request.

### TCP client and server

Save as `tcp-echo.atom`. A worker starts a local server and sends its port number back through a channel. The main program connects to that port and checks that the server echoes its message.

~~~atom
use binary
use net
use task

func server(ports):
    listener = net.listen('127.0.0.1', 0, {timeout = 3})
    try:
        task.send(ports, net.local(listener).port)

        peer = net.accept(listener)
        try:
            while true:
                chunk = read(peer, 4096)

                if count(chunk) == 0:
                    break

                write(peer, chunk)
        finally:
            net.close(peer)
    finally:
        net.close(listener)

ports = task.channel()
worker = task.spawn(server, ports)

try:
    port = task.receive(ports, 3).value
    client = net.connect('127.0.0.1', port, {timeout = 3})
    try:
        write(client, 'Echo through TCP')
        net.shutdown(client)

        response = create(u8, 0)
        while true:
            chunk = read(client, 4096)

            if count(chunk) == 0:
                break

            for byte in chunk:
                add(response, byte)

        assert(binary.text(response) == 'Echo through TCP')
        print(binary.text(response))
    finally:
        net.close(client)

    task.wait(worker, 3)
finally:
    task.close(ports)
    task.cancel(worker)
~~~

Run `atom run tcp-echo.atom`. The client reads until the server closes the connection, then decodes the complete reply as text.

~~~text
Echo through TCP
~~~

### UDP communication

Save as `udp-ping.atom`. One local socket sends `ping`. The other sends `pong` back to the address and port in the received packet.

~~~atom
use binary
use net

receiver = net.bind('127.0.0.1', 0, {timeout = 2})
sender = null

try:
    sender = net.bind('127.0.0.1', 0, {timeout = 2})

    net.send(sender, '127.0.0.1', net.local(receiver).port, 'ping')
    packet = read(receiver)
    assert(binary.text(packet.data) == 'ping')

    net.send(receiver, packet.address, packet.port, 'pong')
    reply = binary.text(read(sender).data)
    assert(reply == 'pong')

    print(reply)
finally:
    net.close(receiver)

    if sender != null:
        net.close(sender)
~~~

Run `atom run udp-ping.atom`. The `finally` block closes each socket that opened successfully.

~~~text
pong
~~~

### Cryptographic hashing

Save as `checksum.atom`. It reads a file as bytes and prints its SHA-256 hash alongside its name. Use a build with the crypto and filesystem modules.

~~~atom
use binary
use crypto
use os

assert(count(os.args) == 1, 'usage: checksum FILE')

file = os.args[0]
digest = crypto.hash('sha256', read(file, 'rb'))

print(binary.hex(digest), file)
~~~

Create `input.bin` with the four bytes `Atom` and no trailing newline. On a POSIX shell, run the following commands.

~~~sh
printf '%s' Atom > input.bin

atom run checksum.atom -- input.bin
~~~

~~~text
84cab9dc1be553ca2dd6520ed4702ce1c98b3896b4546159d8891baf06c8b312 input.bin
~~~

### SQLite database application

Save as `notes.atom`. It adds a note to an in-memory database and reads it back. This example requires SQLite support.

~~~atom
use os
use sqlite

func seed(connection):
    sqlite.exec(connection, 'create table if not exists notes (id integer primary key, text text)')

    return sqlite.exec(connection, 'insert into notes (text) values (?)', ['Pack test supplies'])

connection = sqlite.open(get(os.args, 0, ':memory:'))
try:
    sqlite.transaction(connection, seed)

    rows = sqlite.query(connection, 'select id, text from notes order by id')

    for note in rows:
        print('{note.id}. {note.text}')
finally:
    sqlite.close(connection)
~~~

Run `atom run notes.atom`. To keep the notes between runs, add `-- notes.sqlite`. Each run adds one more note to that file.

~~~text
1. Pack test supplies
~~~

### ZIP archive handling

Save as `zip-note.atom`. It writes a note into a ZIP file, lists the note's path and size, then reads its text back. Use a build with archive and filesystem support.

~~~atom
use archive
use binary
use fs

file = fs.temporary_file()
try:
    write(file, archive.zip({['notes/readme.txt'] = 'Saved from Atom'}))

    zipped = read(file, 'rb')

    for name, size in archive.list(zipped):
        print(name, size)

    documents = archive.unzip(zipped, 1024)
    print(binary.text(documents['notes/readme.txt']))
finally:
    fs.remove(file)
~~~

Run `atom run zip-note.atom`. The program removes the temporary ZIP when it's finished.

~~~text
notes/readme.txt 15
Saved from Atom
~~~

### Coroutine-based game behavior

Save as `enemy-turns.atom`. A coroutine moves an enemy once per resume, then pauses until the next frame. When the caller cancels it, the `finally` block marks the enemy inactive.

~~~atom
use task

func patrol(entity):
    try:
        for frame in 0..10:
            entity.x += entity.speed
            yield entity.x

        return entity.x
    finally:
        entity.active = false

enemy = {x = 0, speed = 2, active = true}
behavior = create(coroutine, patrol, enemy)

for frame in 0..3:
    print('frame {frame}, x = {task.resume(behavior)}')

task.cancel(behavior)
assert(not enemy.active and task.status(behavior) == 'cancelled')
~~~

Run `atom run enemy-turns.atom`.

~~~text
frame 0, x = 2
frame 1, x = 4
frame 2, x = 6
~~~

### Multithreaded worker application

Save as `workers.atom`. One worker sends the numbers 1 through 5 and another adds them up. The channel can hold two messages at a time. A second example in the same script squares three numbers with `task.parallel`.

~~~atom
use task

func produce(queue, limit):
    try:
        for n in 1..limit:
            task.send(queue, n, 3)
    finally:
        task.close(queue)

func consume(queue):
    total = 0

    while true:
        message = task.receive(queue, 3)

        if not message.open:
            break

        total += message.value

    return total

func square(value):
    return value * value

queue = task.channel(2)
producer = task.spawn(produce, queue, 6)
consumer = task.spawn(consume, queue)

try:
    assert(task.wait(consumer, 4) == 15)
    task.wait(producer, 4)

    results = task.parallel([2, 3, 4], square, 2)
    assert(results[2] == 16)

    print('Consumed sequence, then computed squares.')
finally:
    task.close(queue)
    task.cancel(producer)
    task.cancel(consumer)
~~~

Run `atom run workers.atom`. The program checks that the sum is 15 and the last square is 16 before printing its result.

~~~text
Consumed sequence, then computed squares.
~~~

### Packed particle simulation

Save as `particles.atom`. Each particle stores a position, a velocity, and a lifespan in one packed record. Updating a particle inside the loop changes the original array.

~~~atom
use binary

vector = binary.layout({x = f32, y = f32})
particle = binary.layout({position = vector, velocity = vector, life = f32})

particles = create(particle, 256)

for index, p in particles:
    p.position.x = index
    p.position.y = 0
    p.velocity.x = 1.0
    p.velocity.y = 2.0
    p.life = 1.0

dt = 1.0 / 60.0

for frame in 0..60:
    for p in particles:
        p.position.x += dt * p.velocity.x
        p.position.y += dt * p.velocity.y
        p.life -= dt

assert(particles[0].position.x > 0.99 and particles[0].position.x < 1.01)
print(count(particles), binary.stride(particle), binary.size(particles))
~~~

Run `atom run particles.atom`. The three numbers are the particle count, the bytes per record, and the buffer size in bytes on typical platforms.

~~~text
256 20 5120
~~~

### Native C library binding

Call a small C library from Atom. Save this as `native_fixture.c`. It exports a few functions so you can see how numbers, records, and callbacks cross the boundary.

~~~c
#include <stdarg.h>
#include <stdint.h>

#ifdef _WIN32
#define EXPORT __declspec(dllexport)
#else
#define EXPORT __attribute__((visibility("default")))
#endif

typedef struct { float x, y; } Vec2;

typedef int32_t (*Transform)(int32_t);

EXPORT int32_t twice(int32_t value)
{
    return value * 2;
}

EXPORT Vec2 make_vec(float x, float y)
{
    return (Vec2){x, y};
}

EXPORT float dot(Vec2 a, Vec2 b)
{
    return a.x * b.x + a.y * b.y;
}

EXPORT void sample_sum(const float *samples, uint32_t count, float *out)
{
    *out = 0.0f;

    for (uint32_t i = 0; i < count; ++i) *out += samples[i];
}

EXPORT int32_t apply(Transform transform, int32_t value)
{
    return transform(value);
}

EXPORT double gain(double value, ...)
{
    va_list trail;
    va_start(trail, value);

    double factor = va_arg(trail, double);
    va_end(trail);

    return value * factor;
}
~~~

On Linux, build the library with this command. On macOS, use `-dynamiclib` in place of `-fPIC -shared` and use the `.dylib` extension. With MinGW, build with `gcc -std=c17 -shared native_fixture.c -o native_fixture.dll`.

~~~sh
cc -std=c17 -fPIC -shared native_fixture.c -o native_fixture.so
~~~

Save the caller as `native.atom`. It binds the C signatures first, then makes the calls and checks their results.

~~~atom
use binary
use ffi
use os

func increment(value):
    return value + 1

library = ffi.load(os.args[0])
try:
    vec2 = binary.layout({x = f32, y = f32})

    twice = ffi.bind(library, 'twice', [i32], i32)
    make_vec = ffi.bind(library, 'make_vec', [f32, f32], vec2)
    dot = ffi.bind(library, 'dot', [vec2, vec2], f32)

    sample_sum = ffi.bind(library, 'sample_sum', [ptr, u32, ptr], void)
    apply = ffi.bind(library, 'apply', [ptr, i32], i32)
    gain = ffi.bind(library, 'gain', [f64, f64], f64, 1)

    point = make_vec(3, 4)
    assert(twice(12) == 24 and dot(point, point) == 25)

    samples = create(f32, 3)
    samples[0] = 1.5
    samples[1] = 2.5
    samples[2] = 3.0

    result = create(f32, 1)
    sample_sum(samples, count(samples), result)

    assert(result[0] == 7.0 and gain(2, 1.5) == 3.0)

    callback = ffi.callback(increment, [i32], i32)
    try:
        assert(apply(callback, 41) == 42)
    finally:
        ffi.free(callback)

    print('Native calls passed.')
finally:
    ffi.close(library)
~~~

Run `atom run native.atom -- ./native_fixture.so`. On other platforms, pass the library you just built in place of `./native_fixture.so`.

~~~text
Native calls passed.
~~~

### Embedded Atom application

Save as `embed.c`. This C program gives Atom a `host_double` function, then calls an Atom function that uses it. The program keeps that function alive after releasing the compiled script.

~~~c
#include <atom.h>
#include <inttypes.h>
#include <stdio.h>

static bool console(void *context, const char *bytes, size_t length)
{
    return fwrite(bytes, 1, length, context) == length;
}

static AtomStatus host_double(AtomVM *vm, void *context, size_t argc,
                              const AtomValue *argv, AtomValue *out)
{
    (void)context;

    if (argc != 1 || argv[0].type != ATOM_INT)
        return atom_error(vm, "host_double expects a signed integer");

    int64_t input = argv[0].as.integer;

    if (input < INT64_MIN / 2 || input > INT64_MAX / 2)
        return atom_error(vm, "host_double overflow");

    *out = atom_int(input * 2);
    return ATOM_OK;
}

int main(void)
{
    const char *modules[] = {"math"};
    AtomConfig config = {
        .write = console,
        .write_context = stdout,
        .modules = modules,
        .module_count = 1,
        .instruction_limit = 100000,
        .heap_limit = 8 * 1024 * 1024,
    };

    AtomVM *vm = atom_vm_new(&config);

    if (!vm) return 1;

    const char script[] =
        "use math\n"
        "export func answer(x):\n"
        "    print(math.abs(x))\n"
        "    return host_double(x)\n";
    AtomSource source = {"embedded.atom", script, sizeof(script) - 1};
    AtomProgram *program = NULL;
    AtomRoot *callback = NULL;
    AtomValue exports, function;

    AtomStatus status = atom_register(vm, "host_double", host_double, NULL);

    if (status == ATOM_OK) status = atom_compile(vm, &source, &program);

    if (status == ATOM_OK) status = atom_run(vm, program, &exports);

    if (status == ATOM_OK) status = atom_module_get(vm, exports, "answer", &function);

    if (status == ATOM_OK) {
        callback = atom_root_new(function);

        if (!callback) status = ATOM_NO_MEMORY;
    }

    atom_program_free(program);

    AtomValue input = atom_int(21), result;

    if (status == ATOM_OK)
        status = atom_call(vm, atom_root_get(callback), 1, &input, &result);

    if (status == ATOM_OK && result.type == ATOM_INT) {
        printf("Answer: %" PRId64 "\n", result.as.integer);
    } else {
        if (status == ATOM_OK) status = atom_error(vm, "answer must return a signed integer");
        const AtomDiagnostic *error = atom_diagnostic(vm);
        fprintf(stderr, "%s\n", error && error->message ? error->message : "Atom failed");

        if (error && error->trace) fputs(error->trace, stderr);
    }

    if (callback) atom_root_free(callback);
    atom_vm_free(vm);
    return status == ATOM_OK ? 0 : 1;
}
~~~

Save as `CMakeLists.txt` next to `embed.c`. The example links the Atom runtime into the executable.

~~~cmake
cmake_minimum_required(VERSION 3.25)
project(EmbeddedAtom LANGUAGES C)

find_package(Atom CONFIG REQUIRED)

add_executable(embed embed.c)
set_target_properties(embed PROPERTIES C_STANDARD 17 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)

target_link_libraries(embed PRIVATE Atom::Static)
~~~

Replace `/path/to/atom-sdk` with the folder where you installed the SDK.

~~~sh
cmake -S . -B build -DCMAKE_PREFIX_PATH=/path/to/atom-sdk
cmake --build build

./build/embed
~~~

~~~text
21
Answer: 42
~~~

### Raylib graphical application

Open a window and draw a banner by calling raylib from Atom. You'll need a desktop display and the raylib 6.0 shared library for your system. If you build raylib from source, enable `BUILD_SHARED_LIBS` in CMake.

Save this reusable FFI module as `ray.atom`.

~~~atom
use binary
use ffi

export const Color = binary.layout({r = u8, g = u8, b = u8, a = u8})
export const Rectangle = binary.layout({x = f32, y = f32, width = f32, height = f32})

export func color(r, g, b, a = 255):
    pixel = create(Color)
    pixel.r = r
    pixel.g = g
    pixel.b = b
    pixel.a = a
    return pixel

export func rectangle(x, y, width, height):
    r = create(Rectangle)
    r.x = x
    r.y = y
    r.width = width
    r.height = height
    return r

export func open_graphics(filename):
    library = ffi.load(filename)
    try:
        ffi.bind(library, 'InitWindow', [i32, i32, cstring], void)
        ffi.bind(library, 'SetConfigFlags', [u32], void)
        ffi.bind(library, 'IsWindowReady', [], bool)
        ffi.bind(library, 'WindowShouldClose', [], bool)
        ffi.bind(library, 'CloseWindow', [], void)

        ffi.bind(library, 'SetTargetFPS', [i32], void)
        ffi.bind(library, 'BeginDrawing', [], void)
        ffi.bind(library, 'EndDrawing', [], void)
        ffi.bind(library, 'ClearBackground', [Color], void)
        ffi.bind(library, 'DrawRectangleRec', [Rectangle, Color], void)
        ffi.bind(library, 'DrawText', [cstring, i32, i32, i32, Color], void)

        ffi.bind(library, 'IsKeyPressed', [i32], bool)
        ffi.bind(library, 'CheckCollisionRecs', [Rectangle, Rectangle], bool)

        return library
    catch problem:
        ffi.close(library)
        throw problem
~~~

Save as `window.atom` next to `ray.atom`. The draw loop paints the background, draws the banner, and writes its label.

~~~atom
use './ray.atom' as gfx
use ffi
use os

ray = gfx.open_graphics(os.args[0])
mode = get(os.args, 1, '')

if mode == '--verify':
    overlaps = ray.CheckCollisionRecs(gfx.rectangle(0, 0, 5, 5), gfx.rectangle(4, 4, 5, 5))
    ffi.close(ray)
    assert(overlaps)
    return

if mode == '--verify-window':
    ray.SetConfigFlags(128) // FLAG_WINDOW_HIDDEN

ray.InitWindow(480, 240, 'Atom and raylib')
assert(ray.IsWindowReady())
ray.SetTargetFPS(60)

night = gfx.color(19, 30, 46)
light = gfx.color(220, 241, 244)
banner = gfx.rectangle(32, 74, 416, 6)

frames = 0

while not ray.WindowShouldClose():
    ray.BeginDrawing()
    ray.ClearBackground(night)
    ray.DrawRectangleRec(banner, light)
    ray.DrawText('Atom and raylib', 32, 35, 28, light)
    ray.EndDrawing()

    frames += 1

    if mode == '--verify-window' and frames == 3:
        break

ray.CloseWindow()
ffi.close(ray)
~~~

Run `atom run window.atom -- /path/to/libraylib.so`, using your actual library path. You should see a window labeled **Atom and raylib**. Add `--verify` after the library path to check the collision binding without opening a window, or `--verify-window` to draw three hidden frames.

### Small complete game

Save as `lane-runner.atom` next to [`ray.atom` from the raylib example](#raylib-graphical-application). The game tracks catches and misses separately. The arrow keys move the player between lanes.

~~~atom
use './ray.atom' as gfx
use ffi
use os

const lane_left = 263
const lane_right = 262
const space = 32

func reset():
    return {lane = 1, drop = 0, y = 0, score = 0, missed = 0}

func x_position(lane):
    return 70 + lane * 100

func hit(ray, state):
    player = gfx.rectangle(x_position(state.lane), 340, 44, 12)
    square = gfx.rectangle(x_position(state.drop), state.y, 24, 24)

    return ray.CheckCollisionRecs(player, square)

func next_drop(state):
    state.drop = (state.drop + 2) % 3
    state.y = 0

func advance(ray, state):
    state.y += 4

    if hit(ray, state):
        state.score += 1
        next_drop(state)
    elif state.y > 360:
        state.missed += 1
        next_drop(state)

ray = gfx.open_graphics(os.args[0])
try:
    mode = get(os.args, 1, '')
    state = reset()

    if mode == '--verify':
        state.lane = 0
        state.y = 332
        advance(ray, state)
        assert(state.score == 1 and state.drop == 2)

        state.y = 361
        advance(ray, state)
        assert(state.missed == 1)
        return

    if mode == '--verify-window':
        ray.SetConfigFlags(128)

    ray.InitWindow(384, 400, 'Lane Runner')
    assert(ray.IsWindowReady())
    try:
        ray.SetTargetFPS(60)

        background = gfx.color(23, 37, 51)
        player_color = gfx.color(155, 222, 210)
        drop_color = gfx.color(255, 192, 105)
        hud = gfx.color(244, 246, 247)

        frames = 0
        while not ray.WindowShouldClose():
            finished = state.score >= 5 or state.missed >= 5

            if finished:
                if ray.IsKeyPressed(space):
                    state = reset()
                    finished = false
            else:
                if ray.IsKeyPressed(lane_left) and state.lane > 0:
                    state.lane -= 1

                if ray.IsKeyPressed(lane_right) and state.lane < 2:
                    state.lane += 1
                advance(ray, state)

            ray.BeginDrawing()
            try:
                ray.ClearBackground(background)
                ray.DrawRectangleRec(gfx.rectangle(x_position(state.lane), 340, 44, 12), player_color)
                ray.DrawRectangleRec(gfx.rectangle(x_position(state.drop), state.y, 24, 24), drop_color)
                ray.DrawText('Caught: {state.score}  Missed: {state.missed}', 14, 372, 18, hud)

                if finished:
                    ray.DrawText('Space to play again', 82, 180, 20, hud)
            finally:
                ray.EndDrawing()

            frames += 1

            if mode == '--verify-window' and frames == 3:
                break

    finally:
        ray.CloseWindow()
finally:
    ffi.close(ray)
~~~

Run `atom run lane-runner.atom -- /path/to/libraylib.so` with the path to your raylib library. Catch falling squares with the arrow keys. After five catches or misses, press Space to restart.

Add `--verify` after the library path to check the scoring and collision rules without opening a window. Use `--verify-window` to draw three hidden frames.

## Appendices

### Complete keyword table

| Keyword | Use |
| --- | --- |
| `and` | Short-circuit conjunction. |
| `as` | Introduces an import alias. |
| `break` | Exits the nearest active loop. |
| `catch` | Handles a thrown value or catchable runtime error. Requires a binding for the error. |
| `const` | Declares an immutable binding. |
| `continue` | Starts the nearest loop's next iteration. |
| `elif` | Tests another branch of an if statement. |
| `else` | Runs the fallback branch of an if statement. |
| `export` | Publishes a module-level function, constant or assigned name. |
| `false` | Boolean false, a falsey value. |
| `finally` | Runs cleanup when control leaves a try/catch region. |
| `for` | Iterates values, or key/value pairs. |
| `func` | Defines a named or anonymous function. |
| `if` | Begins a conditional statement. |
| `in` | Introduces a for loop's iterable. |
| `not` | Returns the inverse of the operand's truthiness. |
| `null` | The null value, which is falsey. |
| `or` | Short-circuit disjunction. |
| `pass` | Empty statement. |
| `return` | Leaves a function or module body, optionally with a value. |
| `throw` | Raises an Atom value. |
| `true` | Boolean true. |
| `try` | Begins a region with a catch, finally or both. |
| `use` | Loads a registered or file module. |
| `while` | Repeats while the condition is truthy. |
| `yield` | Suspends the active coroutine, optionally returning one value to its resumer. |

### Complete operator table

See the [precedence table](#operators) for grouping. `=` and the five compound forms are statement syntax. `...` has context-specific syntax rather than an expression precedence.

| Operator | Operation |
| --- | --- |
| `=` | Assignment, constant/default initialization or keyed literal entry, by context. |
| `+=` `-=` `*=` `/=` `%=` | Read an assignable target, apply the corresponding binary operation and write the result. |
| `??` | Null-only fallback. |
| `or` `and` | Select operands based on truthiness and short-circuit. |
| `not` | Boolean negation of truthiness. |
| `==` `!=` | Equality and inequality. |
| `<` `<=` `>` `>=` | Numeric or text ordering. |
| `\|` `^` `&` | Integer bitwise OR, XOR and AND. |
| `<<` `>>` | Integer left and right shift. |
| `..` | Constructs a half-open range. |
| `+` | Numeric addition, text concatenation or prefix numeric identity. |
| `-` | Numeric subtraction or prefix numeric negation. |
| `*` `/` `%` | Multiplication, division, remainder. |
| `~` | Prefix 64-bit integer complement. |
| `**` | Exponentiation. |
| `()` | Postfix function call, or parenthesized expression in prefix position. |
| `[]` | Postfix indexed access/slice, array literal in prefix position, or computed literal key with following `=`. |
| `.` | Named member access. |
| `?.` | Optional named member access on a null receiver. |
| `...` | Spread elements, declare a final variadic parameter, or collect destructuring rest. |

Delimiters include colon for suites, commas for items or bindings, braces for dictionaries and hybrids, and single quotes for text. Line breaks and indentation delimit statements and suites.

### Built-in type descriptor table

| Descriptor | Representation and limits | Creation / conversion |
| --- | --- | --- |
| `i8` | Signed 8-bit, -128 through 127. | Zero scalar, packed elements and checked numeric conversion. |
| `i16` | Signed 16-bit, -32,768 through 32,767. | Zero scalar, packed elements and checked numeric conversion. |
| `i32` | Signed 32-bit, -2,147,483,648 through 2,147,483,647. | Zero scalar, packed elements and checked numeric conversion. |
| `i64` | Signed 64-bit, -9,223,372,036,854,775,808 through 9,223,372,036,854,775,807. Default integer literal representation. | Zero scalar, packed elements and checked numeric conversion. |
| `u8` | Unsigned 8-bit, 0 through 255. | Zero scalar, packed elements and checked numeric conversion. |
| `u16` | Unsigned 16-bit, 0 through 65,535. | Zero scalar, packed elements and checked numeric conversion. |
| `u32` | Unsigned 32-bit, 0 through 4,294,967,295. | Zero scalar, packed elements and checked numeric conversion. |
| `u64` | Unsigned 64-bit, 0 through 18,446,744,073,709,551,615. | Zero scalar, packed elements and checked numeric conversion. Use decimal text for values too large for an i64 literal. |
| `f32` | IEEE binary32, roughly ±3.4028235×10^38 largest finite magnitude and 24 bits of significand precision. | Zero scalar, packed elements and numeric conversion rounded to float. |
| `f64` | IEEE binary64, roughly ±1.7976931348623157×10^308 largest finite magnitude and 53 bits of significand precision. Default floating literal representation. | Zero scalar, packed elements and numeric conversion. |
| `bool` | `true` or `false`, stored as one byte in packed layouts. | `create` yields false. `convert` uses truthiness. |
| `char` | One Unicode scalar, U+0000 to U+10FFFF excluding surrogates. 32-bit in packed storage. | `create` yields U+0000. Convert from a signed scalar number or one-scalar string/char. |
| `string` | Immutable UTF-8 string. | Literal, text operations or `convert(string, value)` using display representation. |
| `array` | Mutable dense sequence. | Literal or `create(array)`. Identity conversion. |
| `dict` | Mutable ordered dictionary. | Literal or `create(dict)`. Identity conversion. |
| `table` | Mutable hybrid of dense elements and associative entries. | Literal or `create(table)`. Identity conversion. |
| `range` | Immutable signed half-open endpoint pair. | Use `start..end`. Identity conversion. |
| `function` | Script closure, bound method or native callable. | `func` and runtime/module registration. Identity conversion. |
| `packed` | Packed record, sequence or view. | Create with an actual element or layout descriptor. `convert(packed, value)` checks identity type. |
| `layout` | Frozen reusable record or inline array descriptor. | `binary.layout` or `binary.fixed`. Identity conversion. |
| `module` | Read-only namespace, usually from a file or built-in import. | `use`. Identity conversion. |
| `ptr` | Opaque native pointer wrapper. | FFI functions. Identity conversion for a pointer. Native null pointer is Atom null. |
| `cstring` | Native C string slot in an FFI signature. | Atom text/null marshals to it at the boundary. No standalone value of descriptor cstring. |
| `void` | Native FFI return with no data. | Returns Atom null to the caller. |
| `library` | Shared library or native extension handle. | `ffi.load` or `ffi.extension`. Identity conversion. |
| `file` | Open or closed filesystem handle. | `fs.open`. Identity conversion. |
| `coroutine` | Cooperative execution state in the current VM. | `create(coroutine, entry, ...args)`. Identity conversion. |
| `task` | Worker, timer or background file operation handle. | `task.spawn`, `task.after`, `task.read` or `task.write`. Identity conversion. |
| `channel` | Shared, bounded FIFO message queue. | `task.channel`. Identity conversion. |
| `socket` | TCP or UDP handle. | `net.connect`, `net.listen`, `net.accept`, `net.bind` or `http.listen`. Identity conversion. |
| `process` | Spawned subprocess handle. | `os.spawn`. Identity conversion. |
| `database` | SQLite connection. | `sqlite.open`. Identity conversion. |
| Null descriptor | Describes the literal `null`. | Obtain with `type(null)`. `null` itself is the value. |
| Type descriptor | Describes built-in descriptor values. | Obtain with `type(i64)`. `type` itself is the core inspection function. |

### Core function index

[`get`](#get), [`set`](#set), [`add`](#add), [`remove`](#remove), [`find`](#find), [`count`](#count), [`copy`](#copy), [`clear`](#clear), [`create`](#create), [`convert`](#convert), [`type`](#type), [`read`](#read), [`write`](#write), [`print`](#print), [`assert`](#assert)

### Standard library index

- [`math`](#stdlib-math) — [`abs`](#math-abs), [`floor`](#math-floor), [`ceil`](#math-ceil), [`round`](#math-round), [`trunc`](#math-trunc), [`sqrt`](#math-sqrt), [`cbrt`](#math-cbrt), [`sin`](#math-sin), [`cos`](#math-cos), [`tan`](#math-tan), [`asin`](#math-asin), [`acos`](#math-acos), [`atan`](#math-atan), [`atan2`](#math-atan2), [`sinh`](#math-sinh), [`cosh`](#math-cosh), [`tanh`](#math-tanh), [`log`](#math-log), [`log2`](#math-log2), [`log10`](#math-log10), [`exp`](#math-exp), [`min`](#math-min), [`max`](#math-max), [`clamp`](#math-clamp), [`lerp`](#math-lerp), [`sign`](#math-sign), [`isnan`](#math-isnan), [`isinf`](#math-isinf), [`isfinite`](#math-isfinite)
- [`text`](#stdlib-text) — [`upper`](#text-upper), [`lower`](#text-lower), [`trim`](#text-trim), [`starts`](#text-starts), [`ends`](#text-ends), [`split`](#text-split), [`replace`](#text-replace), [`join`](#text-join), [`repeat`](#text-repeat), [`format`](#text-format), [`normalize`](#text-normalize), [`codepoint`](#text-codepoint), [`valid_utf8`](#text-valid-utf8), [`match`](#text-match)
- [`collection`](#stdlib-collection) — [`sort`](#collection-sort), [`reverse`](#collection-reverse), [`map`](#collection-map), [`filter`](#collection-filter), [`reduce`](#collection-reduce), [`merge`](#collection-merge), [`keys`](#collection-keys), [`values`](#collection-values), [`contains`](#collection-contains), [`unique`](#collection-unique)
- [`binary`](#stdlib-binary) — [`size`](#binary-size), [`align`](#binary-align), [`stride`](#binary-stride), [`offset`](#binary-offset), [`view`](#binary-view), [`layout`](#binary-layout), [`fixed`](#binary-fixed), [`pack`](#binary-pack), [`unpack`](#binary-unpack), [`swap`](#binary-swap), [`utf8`](#binary-utf8), [`text`](#binary-text), [`hex`](#binary-hex), [`unhex`](#binary-unhex), [`base64`](#binary-base64), [`unbase64`](#binary-unbase64)
- [`json`](#stdlib-json) — [`encode`](#json-encode), [`decode`](#json-decode)
- [`random`](#stdlib-random) — [`seed`](#random-seed), [`int`](#random-int), [`float`](#random-float), [`pick`](#random-pick), [`shuffle`](#random-shuffle), [`generator`](#random-generator)
- [`time`](#stdlib-time) — [`now`](#time-now), [`monotonic`](#time-monotonic), [`sleep`](#time-sleep), [`format`](#time-format), [`parse`](#time-parse)
- [`fs`](#stdlib-fs) — [`open`](#fs-open), [`close`](#fs-close), [`seek`](#fs-seek), [`flush`](#fs-flush), [`truncate`](#fs-truncate), [`exists`](#fs-exists), [`info`](#fs-info), [`list`](#fs-list), [`mkdir`](#fs-mkdir), [`remove`](#fs-remove), [`copy`](#fs-copy), [`move`](#fs-move), [`temporary_file`](#fs-temporary-file), [`temporary_directory`](#fs-temporary-directory), [`symlink`](#fs-symlink), [`readlink`](#fs-readlink), [`chmod`](#fs-chmod)
- [`path`](#stdlib-path) — [`join`](#path-join), [`name`](#path-name), [`stem`](#path-stem), [`extension`](#path-extension), [`parent`](#path-parent), [`normalize`](#path-normalize), [`absolute`](#path-absolute), [`relative`](#path-relative)
- [`os`](#stdlib-os) — [`cwd`](#os-cwd), [`chdir`](#os-chdir), [`getenv`](#os-getenv), [`setenv`](#os-setenv), [`exit`](#os-exit), [`info`](#os-info), [`exec`](#os-exec), [`spawn`](#os-spawn), [`wait`](#os-wait), [`kill`](#os-kill), [`close`](#os-close)
- [`task`](#stdlib-task) — [`resume`](#task-resume), [`cancel`](#task-cancel), [`status`](#task-status), [`spawn`](#task-spawn), [`after`](#task-after), [`read`](#task-read), [`write`](#task-write), [`wait`](#task-wait), [`output`](#task-output), [`channel`](#task-channel), [`send`](#task-send), [`receive`](#task-receive), [`close`](#task-close), [`parallel`](#task-parallel), [`group`](#task-group)
- [`net`](#stdlib-net) — [`connect`](#net-connect), [`listen`](#net-listen), [`bind`](#net-bind), [`accept`](#net-accept), [`close`](#net-close), [`resolve`](#net-resolve), [`poll`](#net-poll), [`shutdown`](#net-shutdown), [`local`](#net-local), [`peer`](#net-peer), [`send`](#net-send)
- [`http`](#stdlib-http) — [`request`](#http-request), [`listen`](#http-listen), [`serve`](#http-serve)
- [`crypto`](#stdlib-crypto) — [`hash`](#crypto-hash), [`hmac`](#crypto-hmac), [`random`](#crypto-random), [`verify`](#crypto-verify), [`derive`](#crypto-derive), [`encrypt`](#crypto-encrypt), [`decrypt`](#crypto-decrypt)
- [`runtime`](#stdlib-runtime) — [`memory`](#runtime-memory), [`collect`](#runtime-collect), [`weak`](#runtime-weak), [`profile`](#runtime-profile), [`configure`](#runtime-configure)
- [`ffi`](#stdlib-ffi) — [`load`](#ffi-load), [`extension`](#ffi-extension), [`close`](#ffi-close), [`symbol`](#ffi-symbol), [`bind`](#ffi-bind), [`alloc`](#ffi-alloc), [`free`](#ffi-free), [`address`](#ffi-address), [`callback`](#ffi-callback)
- [`archive`](#stdlib-archive) — [`compress`](#archive-compress), [`decompress`](#archive-decompress), [`zip`](#archive-zip), [`unzip`](#archive-unzip), [`list`](#archive-list)
- [`sqlite`](#stdlib-sqlite) — [`open`](#sqlite-open), [`close`](#sqlite-close), [`exec`](#sqlite-exec), [`query`](#sqlite-query), [`transaction`](#sqlite-transaction)
- [`resource`](#stdlib-resource) — [`read`](#resource-read)

### Standard library constant index

- [`math`](#stdlib-math) — `pi`, `tau`, `e`, `inf`, `nan`.
- [`os`](#stdlib-os) — `args`, `platform`, `arch`. The argument array can be mutated through its reference.
- [`runtime`](#stdlib-runtime) — `version`, `platform`, `architecture`.

### CLI command reference

| Command | Arguments and behavior |
| --- | --- |
| `atom run FILE [--vm/--jit] [--profile] [--project FILE] [--module-path DIR] [-- ARG ...]` | Executes source or `.atomb`. VM is default; use one of `--vm` or `--jit`. `--jit` requires the MIR build. Options precede the argument separator. |
| `atom compile FILE [-o FILE]` | Produces bytecode. Default replaces a final `.atom` extension with `.atomb` or appends `.atomb`. |
| `atomc FILE [-o FILE]` | Bytecode compiler shortcut. |
| `atom check FILE` | Compiles source or validates a bytecode file without execution. |
| `atom fmt FILE` | Writes formatted source to stdout. |
| `atom disassemble FILE` | Decodes bytecode and writes instruction listing to stdout. |
| `atom repl` | Starts interactive evaluation or consumes redirected input. |
| `atom build FILE -o EXE [--strip/--debug] [--project FILE] [--module-path DIR] [--resource NAME=FILE]` | Builds native executable on Linux, macOS or MinGW. Strip and debug are mutually exclusive. |
| `atom emit-c FILE -o FILE [--project FILE] [--module-path DIR] [--resource NAME=FILE]` | Writes generated C17 and application data. |
| `atom publish FILE -o EXE [--project FILE] [--module-path DIR] [--resource NAME=FILE]` | Produces a packaged VM executable on Linux and Windows. |
| `atom version`, `atom --version` | Reports the release version. |
| `atom help`, `atom --help` | Prints syntax enabled in the running CLI build. |
| `atomls --stdio` | Starts the Atom language server for an editor. |
| `atomls --version` | Reports the server version and tooling API. |

Repeat `--module-path` and `--resource` as needed. Supply one `--project` and one output destination. Tool success is status 0, operation failure is 1, and CLI usage error is 2. `os.exit` can set the application process exit status explicitly.

### Common runtime errors

| Symptom | Interpretation and correction |
| --- | --- |
| `use spaces for indentation` / `indentation does not match an earlier line` | Begin suites with spaces and dedent to a previous indentation level. |
| `expected end of statement` | Finish each statement with a newline. Use delimiters for multiline argument and item lists. |
| `cannot assign to this binding` | The target is a constant, function declaration, import alias or an inaccessible outer binding. Use a local assignment or a mutable closure cell. |
| Uninitialized variable | A binding exists but execution has not reached the assignment. Initialize every branch that reaches the read. |
| `signed integer overflow` / `unsigned integer overflow` | An arithmetic result lies outside i64/u64. Reduce the magnitude or use an appropriate floating representation where rounding is acceptable. |
| `division by zero` | Guard the divisor before division or remainder. |
| `numeric conversion is out of range or would lose a fractional value` | A conversion requires the value to fit and, for integer storage, be integral and finite. |
| `array index is out of bounds` | Append using `add`, then assign an existing index. |
| `NaN cannot be a dictionary key` | Use a key with defined equality. |
| `cannot relocate pinned storage` / invalid packed view | Release active pins before resizing. Obtain a new view after removal. |
| `unknown module` / `cannot load module` | Check compile-time features, granted capabilities, spelling and file search paths. |
| `circular module import` | Remove initialization cycles, for example by factoring shared code into another module. |
| `task operation timed out` | Check for a producer, consumer or task that has not made progress. Close channels when the last producer is finished. |
| `call depth limit exceeded` | Check recursion and the VM's call limit. |
| `native library has been closed` | Keep the library loaded while calling bindings or using associated pointers. |

### Common programming mistakes

- Use `value ?? fallback` when only null should produce the fallback. `or` also treats false as falsey.
- Use `collection.contains` when a key may explicitly store null.
- Compare `type(value)` with descriptors. Text equality can hold for a char and a one-scalar string, even though their types differ.
- Use `value?.a?.b` for two optional receiver accesses. A regular access later in the chain still applies normally to its input.
- Mark copied graph snapshots as deep with `copy(value, true)`. Ordinary assignment and shallow copy share nested objects.
- Use dot notation to extract a bound method. When calling the stored dictionary function by index, pass the receiver explicitly.
- Match paths to their host platform or specify a supported style where the API allows it. Use `path.join` for platform-native paths.
- Use verified C types, recreate invalidated views, and close each live resource with its own API.

### Platform-specific differences and known limitations

- Linux x86-64 and ARM64 support the optional JIT. AOT is available through the CLI on Linux, macOS and MinGW. Publishing is available on Linux and Windows.
- Dynamic library filenames, symbol availability, calling conventions and layouts follow the target. DLL bitness and ABI must match the VM. Platform file paths, temporary directories, symlink privileges, mode handling and process behavior differ. ISO time formatting delegates part of its range to platform calendar functions.
- Source identifiers are ASCII. Strings use Unicode scalars for indexing and length. A grapheme cluster can occupy more than one index.
- The CLI exposes script arguments and console output. Reading from ordinary file paths, sockets and channels is built in when libuv is enabled. The core API has no dedicated standard-input reader.
- Atom has file module imports, native extensions and packaged resources. Dependencies are selected by build configuration and host permissions. The project format handles module search paths.
- Execution interruption and hard limits can terminate execution directly. Release critical host resources independently of a script handler.
- Configurable C calling conventions, by-value unions/bitfields/fixed arrays, asynchronous callback reentry and arbitrary numeric-address conversion are outside the FFI surface. Use compatible C wrappers and explicit ownership.
- The runtime offers lexical closures, dictionaries and bound receivers. It has no class declarations, static type annotations or operator overloading. Packed data descriptors choose storage format at runtime.

### Glossary

| Term | Meaning |
| --- | --- |
| AOT | Ahead-of-time compilation to native code through generated C and a target compiler. |
| ABI | Binary calling and layout rules for a platform and toolchain. Match these for all native interfaces. |
| Builtin | A function or type descriptor available in script without importing a module. |
| Bytecode | Versioned instructions for the Atom VM. |
| Capture | A binding preserved in a shared cell accessible by a closure. |
| Coroutine | Execution that cooperatively suspends and resumes on a VM thread. |
| Dense sequence | Consecutive positional elements starting at index zero. |
| Descriptor | First-class runtime value identifying a type or packed layout. |
| FFI | Foreign function interface for loading and calling native code. |
| GC root | A live reference from which the garbage collector keeps reachable objects. |
| Hybrid table | A collection combining a dense sequence and ordered associative keys. |
| JIT | Just-in-time compiler for hot functions and loops. |
| Layout | Field offsets, element size, alignment and stride of packed data. |
| Packed view | A borrowed region that shares its owner's storage and lifetime. |
| Pin | A reference holding packed storage at a stable native address. |
| Scalar | A Unicode code point other than a surrogate, or one primitive native value in a packed layout, depending on context. |
| Worker | An isolated VM running a task on a native thread. |
