# Atom language specification

## Source and blocks

Atom source uses UTF-8 and the .atom extension. Identifiers contain ASCII letters, digits and underscores, with a letter or underscore first. Blocks begin after a colon and use a consistent increase in space indentation. Tabs inside lines are permitted as horizontal whitespace. Lines can contain comments starting with //, and /* */ comments can nest.

Collection items and call arguments accept commas or line breaks. Function parameter declarations use commas. Closing delimiters can return to an earlier indentation level.

## Bindings

A module or function introduces a lexical scope. Control-flow blocks share the enclosing scope. Parameters, constants, function declarations and import aliases declare bindings. A plain assignment to a name declares a local if the name has no local or enclosing function binding. The scope of a binding covers its entire function or module, and a read before initialization raises an error.

A function can read its enclosing module's bindings and update captured bindings owned by enclosing functions. Assignment inside a function creates a local when the only outer binding is at module scope. A closure shares captured cells with its enclosing function and sibling closures. A compound assignment requires an initialized writable binding.

Named function declarations and import aliases are immutable bindings. A const binding prevents reassignment, and a collection held through a const binding can still be mutated.

## Values and strings

Decimal, hexadecimal and binary integer literals fit in signed 64 bits. Floating-point literals use binary64 and a locale-independent decimal separator. The decimal form supports an exponent and requires digits after the decimal point. Null and false are false in conditions. All other values are true.

A single-quoted literal that decodes to exactly one Unicode scalar becomes a char. A zero-length or longer literal becomes a string. Triple single quotes produce a string containing the exact decoded contents, including line breaks and indentation. Escape sequences include \n, \r, \t, \0, \\, \', \{, \}, and \u{hex}. Surrogates and scalars above U+10FFFF are invalid.

Unescaped braces in text delimit an interpolation expression. Interpolation evaluates expressions left to right and produces a string. Use \{ to include a literal opening brace. String indexing returns a char. A range index produces a string slice. Indices, lengths and slice bounds count Unicode scalars. Use the binary module to work in bytes.

Chars and strings compare by their UTF-8 text. A char and a string containing the same scalar are equal and refer to the same dictionary key. Concatenating any two text values produces a string.

## Operators

This table lists precedence from lowest to highest. Postfix expressions bind most tightly.

| Precedence | Operators | Associativity |
| --- | --- | --- |
| 1 | ?? | Right |
| 2 | or | Left |
| 3 | and | Left |
| 4 | == != | Left |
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

Prefix not takes an operand that includes equality and comparison. The and and or operators short-circuit and return the selected operand. Null fallback evaluates its right operand only when the left operand is null. Optional member access returns null for a null receiver.

Integer addition, subtraction and multiplication check overflow. Arithmetic with an unsigned integer and a negative signed integer raises an error unless the operation promotes to floating point. Division and exponentiation return binary64. Remainder is division toward zero for integers and uses the C floating remainder for floating-point operands. Division and remainder by zero raise errors. Bitwise operations work on 64-bit integers. Shifts accept counts from 0 through 63, with arithmetic right shift for signed values.

Comparisons between numeric kinds preserve integer precision. NaN is unequal to every value, and all ordered comparisons involving NaN are false. Ordering between text values follows Unicode scalar order. Other types support equality by value or reference identity as appropriate.

Ranges use signed endpoints and a half-open upper bound. A range with an end at or below its start is empty. Slice bounds must be ordered, nonnegative and within the source.

## Collections

Arrays, dictionaries and hybrid tables share a runtime representation with a dense sequence and an ordered associative part. Square brackets construct arrays. Braces containing only named or computed keys construct dictionaries. Braces with positional entries or a spread construct hybrid tables. Identifier field keys become strings. A computed key uses [key] followed by =.

Arrays index from zero. Assignment replaces an existing array element. Add appends an item or inserts one at an explicit index, and removal shifts subsequent items. Dictionary lookup returns null for a missing key. The collection.contains operation distinguishes a missing key from a stored null.

Hybrid tables assign sequential positions from zero. Setting the next dense index extends the sequence. Higher integer indices are associative. If an append reaches an existing associative index, the append replaces that entry. Iteration visits the dense sequence first, then the associative entries in insertion order. Replacing a key preserves its position. Count includes both parts. Collection equality uses reference identity.

Array and call spreading supplies values in iteration order. Spreading into a hybrid table appends dense values and copies associative entries by key when the source is a table or dictionary. Duplicate keys take the last value.

Positional destructuring assigns the named bindings from successive indices. A final ...name collects the remaining elements into an array. Dictionary destructuring with {name, other} reads the corresponding named entries. Assignment targets and arguments evaluate from left to right. Compound member and index assignment evaluates each target component once.

## Functions, receivers and control flow

Functions are first-class. A function signature can have trailing defaults and a final variadic parameter written as ...name. Call frames initialize arguments before evaluating defaults in declaration order. A variadic parameter receives an array. A function that reaches the end returns null.

Dictionary member access binds a receiver when a script function declares self as its first required parameter. A method extracted with dot access keeps that receiver. Indexing returns the stored function directly, so the caller supplies the receiver when invoking it. Module access also returns the stored function directly.

Use if, elif and else for conditions, while for condition-controlled loops and for name in sequence for iteration. A two-binding loop receives the key or index followed by the value. Break exits the nearest loop, continue begins its next iteration, and pass provides an empty statement. A top-level return supplies the host's execution result. Otherwise the result is the module's exports.

## Type descriptors and packed data

The numeric descriptors are i8, i16, i32, i64, u8, u16, u32, u64, f32 and f64. Other descriptors include bool, char, string, array, dict, table, function, range, packed, module, ptr, cstring and void. Type returns a descriptor. Convert applies the selected representation, with checked bounds for narrowing and no fractional loss on an integer conversion. Arithmetic returns results at the default width of the promoted kind.

Create accepts a packed scalar descriptor and an element count, or a dictionary layout and an optional count. A dictionary defines fields in insertion order. Layout dictionaries can contain nested layouts and scalar descriptors. Layouts use the host C ABI's scalar alignment and trailing padding. Each layout is frozen when storage is created.

Use `binary.layout(fields[, packing])` to reuse a frozen record descriptor and optionally cap field alignment. The cap is a power of two. `binary.fixed(element, count)` describes an inline, fixed-length array and can appear as a record field or an element of another layout. Its count is positive and its storage has no per-element object overhead. Fixed arrays allow element updates and reject resizing.

An owning packed array can grow. A record selected from it is a view of the selected element. Nested record access and packed slicing also create views. A view keeps the allocation alive and follows buffer relocation during growth. Removal invalidates existing views. Native pointers obtained through ffi.address pin the buffer until the pointer is released. A borrowed C pointer from atom_packed_bytes is valid until the host performs an operation that relocates or invalidates storage.

## Exceptions

Throw accepts any Atom value. A catch binds the thrown value or the message of a runtime exception. Try can have catch, finally, or both. Finally runs after a successful try, after a catchable error, and as control leaves through return, break or continue. Execution limits and interrupts stop execution directly. Runtime diagnostics include source locations and a stack trace.

## Modules

Use name imports a registered module. Use './file.atom' as alias imports a file relative to its importing source. An unqualified quoted path first looks next to the importing file, then in directories supplied by repeated `--module-path` flags or `--project FILE`. Project directories are relative to their configuration file. Export on a named declaration or top-level assignment adds that binding's current value to the module namespace. Other bindings remain private. Modules initialize once per VM and reject cycles during initialization. Hosts supply a module loader to choose which files and sources can be imported.

## Coroutines and workers

`create(coroutine, function, ...arguments)` creates a coroutine. `task.resume` runs it to the next `yield` or return and gives the yielded or returned value to its caller. A bare yield produces null. Yield may occur in a nested Atom function. A call through a native function or while initializing a module forms a boundary for suspension. Unhandled errors propagate to the resuming caller. Cancellation unwinds a suspended coroutine's active finally blocks without entering catch blocks or running normal statements after the suspension.

Worker tasks run on separate VM instances. Mutable arguments and captures are copied, preserving identity relationships within the copied object graph. Returned data also crosses through a copy. Channels share a synchronized queue whose entries are copied by value. Resources such as sockets, files, processes and native pointers belong to the owning VM. Worker VMs inherit file and networking permission as well as execution limits. Native library access, host-registered callbacks and process controls require the original VM. Worker cancellation requests cooperative interruption. Releasing a VM cancels and joins its outstanding workers.

## Interactive evaluation

The REPL keeps top-level values and functions across inputs. A blank line submits an indented suite. An interactive function reads session bindings when called. Use ordinary source files for worker functions.

## Execution and embedding

Source is compiled into register bytecode. An .atomb file has a versioned binary header and validation of instructions, operands, closure metadata and control flow before execution. The AOT backend generates C with native control flow and guarded numeric arithmetic for the entry program and its packaged imports. The optional MIR JIT generates machine code for hot functions and loops. Both native backends can resume suspended frames at their saved instruction and use the shared runtime for dynamic operations. The VM handles execution when the host prohibits MIR’s executable-memory transitions.

A host creates a VM with atom_vm_new and releases it with atom_vm_free. It can compile or decode a program, run it, register a native function, call an exported function, or attach a canonical module loader. A host should use atom_root_new for managed references kept in native heap storage or across separate host calls. Values used on the executing thread's stack are visible to the conservative collector.

Use a single owning thread for each VM. A host thread created outside Atom calls atom_thread_attach before using Atom and atom_thread_detach after releasing its Atom resources. Different VMs can run on different registered threads. Atom interrupt is the thread-safe operation for requesting cancellation from another thread.

A worker that initializes Atom first uses the same explicit attach and detach sequence. For implicit initialization through VM creation or another API call, use a thread that stays alive while the host uses Atom.

The core_only option opts out of standard module registration. Set modules and module_count to restrict registration to a list of module names. The allow_files, allow_ffi, allow_process, and allow_network flags grant filesystem, native interoperation, process controls, and networking. A host grants source file imports and named resources through its loader callbacks. A host may allow workers to use the same loader callbacks with `share_loaders_with_workers` when their contexts support concurrent calls. `atom_set_heap_limit(bytes)` sets a process-wide managed heap growth limit through the collector. A zero value restores the collector's unlimited setting. An application granting FFI trusts the native libraries it loads with the full permissions of the host process.

Set `AtomConfig.heap_limit` to cap each VM's charged managed allocations independently. A zero value leaves the VM unmetered. Atom attempts collection before rejecting an allocation that would exceed this budget. The allocation reports `ATOM_NO_MEMORY` if it still exceeds the limit. Workers inherit the configured limit and maintain separate budgets. `atom_vm_heap_bytes(vm)` returns the current charge, including Atom's accounting headers. Objects shared by hosts or workers remain charged to the VM that allocated them. Native allocations, collector metadata, and process memory outside Atom's managed allocation path are outside this budget.

Heap accounting depends on hosts using the public embedding API and following managed-object lifetime rules. See the [managed allocation limits](ATOM.md#managed-allocation-limits) for the external finalizer limitation.

Set allocate_native and free_native as a pair to supply native storage for `ffi.alloc`. The allocator must return storage aligned as it would be for C malloc. Its context must remain valid until the associated pointers are released. Explicit `ffi.free` releases storage immediately. A collector finalizer can release forgotten native allocations.
