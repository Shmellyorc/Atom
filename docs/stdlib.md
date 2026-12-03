# Standard library

## Core functions

| Function | Behavior |
| --- | --- |
| get(value, key[, default]) | Reads an index or field. A default handles a missing table key, including an out-of-range array key. |
| set(collection, key, value) | Stores a value and returns it. |
| add(collection, value) | Appends to a sequence and returns it, or concatenates text. |
| add(collection, key, value) | Inserts into an array or stores a dictionary or table entry. |
| remove(collection, key) | Removes and returns the selected element or entry. |
| find(collection, value) | Returns the first matching key or index, or null. |
| count(value) | Counts collection entries, packed fields or elements, range elements, or Unicode scalars. |
| copy(value[, deep]) | Copies a collection, including cycles when deep is true. Packed copies have their own storage. |
| clear(value) | Clears a collection, fills packed storage with zeroes, or returns an empty string. |
| create(descriptor[, count]) | Creates a collection, packed scalar, packed array or packed record. |
| convert(descriptor, value) | Converts with range and representation checks. |
| type(value) | Returns a type descriptor. |
| read(source[, limit]) | Reads from a path, file, socket, or channel. The optional limit depends on the source. |
| write(destination, value) | Writes to a path, file, socket, or channel. Byte-oriented destinations return a byte count. |
| print(...) | Writes the values separated by spaces and followed by a line break. |
| assert(value[, error]) | Returns a true value or raises an error. |

## math

The math module provides abs, min, max, clamp, floor, ceil, round, trunc, sqrt, cbrt, sin, cos, tan, asin, acos, atan, atan2, sinh, cosh, tanh, log, log2, log10, exp, lerp, sign, isnan, isinf and isfinite. Constants are pi, tau, e, inf and nan. Trigonometric angles are in radians. Min, max and clamp return the selected original numeric value.

## text

Upper and lower apply Unicode simple case mapping per scalar. Trim strips Unicode whitespace. Normalize accepts NFC, NFD, NFKC or NFKD and defaults to NFC.

Codepoint returns the integer value of one Unicode scalar. Use `convert(char, number)` for the inverse. Valid_utf8 validates packed UTF-8 bytes.

Split and replace take a literal nonempty separator. Split retains empty segments, and replace substitutes every nonoverlapping match. Join takes a collection of text values and a separator. Starts and ends test literal prefixes and suffixes. Repeat takes text and a nonnegative count.

Format substitutes positional values at {} markers, with doubled braces for literal braces. In a quoted Atom literal, use \{ to pass an opening brace to format. Match, when built with PCRE2, returns an array containing the first full match followed by its captured groups. A missing match returns null, as does an unmatched optional group. The matcher uses UTF-8, Unicode character properties, and bounded match work.

## collection

Sort returns a new stable array of the input's iterated values. Its optional comparator returns a number below, equal to, or above zero. Reverse, map and filter return new arrays. Map and filter pass each iterated value to the callback. Reduce takes the collection, callback and initial value, and invokes the callback with the accumulator and current value.

Merge combines collections in order, retaining insertion order and replacing duplicate keys with later values. Keys and values materialize the corresponding iteration result. Contains tests key presence, including keys whose stored value is null. Unique retains the first occurrence of each value in an array.

## binary

Size returns the byte count of packed storage or the size of a scalar or layout. Align returns native alignment. Stride returns the byte spacing between consecutive elements. Offset looks up a field's byte offset in a layout. View takes a packed array and a range.

Pack takes a scalar, record, or fixed-array descriptor, a value and an optional byte order. Its result is a packed u8 array. Unpack takes a descriptor, packed bytes and an optional byte order. Valid orders are native, little and big. Packed records serialize with zeroed padding. Swap copies a packed scalar array with each element's byte order reversed. Utf8 copies text into packed bytes, and text decodes packed bytes as UTF-8. Hex and unhex convert between data and base-16 text. Base64 and unbase64 work with standard padded Base64 when built with OpenSSL.

Use `layout(fields[, packing])` for a reusable record descriptor and `fixed(element, count)` for a fixed-length inline array descriptor.

## json

Decode parses one JSON value and reports errors with byte offsets. JSON strings remain Atom strings. Duplicate object keys raise an error. Encode takes a value and optional pretty-print boolean. It accepts scalars, arrays and dictionaries with text keys. Unsupported values, cyclic structures and non-finite numbers raise errors.

## random

Seed takes an integer seed and optional stream. Int takes increasing signed bounds and returns a value in the half-open interval. Float returns a binary64 value in [0, 1). Pick selects from a sequence. Shuffle mutates a sequence in place. Generator takes a seed and optional stream and returns a separate generator with the same operations.

## time

Now returns seconds since the Unix epoch. Monotonic returns seconds from a monotonic clock. Sleep takes seconds and supports subsecond durations. Format renders an ISO 8601 date and time in UTC or at an optional offset in minutes. Parse accepts an ISO 8601 timestamp with Z or a numeric UTC offset.

## fs

Open takes a path and an optional r, w, or a mode, with b for binary and + for update access. Close releases a handle. Seek takes a signed byte offset and an optional origin of start, current, or end. Flush synchronizes the file, and truncate sets its length in bytes.

Use the core read and write operations with the handle. Text reads decode UTF-8 and raise an error if the selected byte range cuts a scalar. Binary reads return packed u8 arrays. End of file returns an empty result in the selected mode.

Exists checks whether a directory entry exists. Info returns kind, size, mode and modification time. List returns directory entry names. Mkdir and remove accept an optional recursive boolean. Move renames a path. Copy accepts an optional overwrite boolean, disabled by default. Symlink takes the target, link path and optional directory boolean. Temporary_file and temporary_directory create a unique path and return its name.

Readlink reads a symbolic link's target. Chmod changes permission bits where the host supports them.

The core operations also accept paths. `read(path)` reads text and `read(path, 'rb')` reads packed bytes. `write(path, value)` replaces the file contents.

## path

Join combines path components using the host path style. Name extracts the final component. Stem and extension split that component. Parent returns its containing path. Normalize removes redundant separators, dot segments, and cancellable parent segments. Absolute resolves a relative path against the working directory. Relative takes a target and an optional base directory. These operations work lexically. Name, stem, extension, parent, normalize, absolute, and relative also accept an explicit style of `unix` or `windows` as their final argument.

## os

Args contains the script arguments. Pass arguments after -- when using atom run, or directly to a built or published application. Platform and arch report the host platform and architecture.

Cwd reads the current working directory. Chdir changes it. Getenv returns a variable's value or null, and setenv sets a value or removes it when given null. Info returns CPU availability and memory totals. Exit accepts a process exit code from 0 through 255. Hosts grant process controls with allow_process.

`exec(arguments[, options])` starts a process with a nonempty argument array and waits for it. The result has code, signal, stdout, and stderr fields. `spawn(arguments[, options])` returns a process handle. Use `wait(process[, timeout])` to retrieve the result, `kill(process[, force])` to terminate it, and `close(process)` to release it. Set force to true for immediate termination. Options include cwd, env, input, timeout in seconds, binary output, and max_output in bytes. Child programs receive arguments directly.

## task

| Function | Behavior |
| --- | --- |
| resume(coroutine) | Returns the next yielded value or the final return value. |
| spawn(function, ...arguments) | Starts a script function in an isolated worker VM. |
| after(seconds) | Creates a task whose result becomes null at the deadline. |
| read(path[, mode_or_bytes]) | Starts a background file read. |
| write(path, value) | Starts a background file write. |
| wait(task[, timeout]) | Returns the result or raises the task's error. |
| cancel(task) | Requests interruption of a worker, cancels a timer, or unwinds a suspended coroutine. |
| status(task) | Returns ready, suspended, running, returned, failed, or cancelled as applicable. |
| output(task) | Returns the captured console output of a finished worker. |
| parallel(array, function[, limit]) | Processes elements concurrently and returns results in input order. |
| group(functions[, limit]) | Runs zero-argument functions in isolated workers and returns results in input order. |
| channel([capacity]) | Creates a bounded FIFO channel. Capacity defaults to one. |
| send(channel, value[, timeout]) | Sends a copy of a message, waiting if the channel is full. |
| receive(channel[, timeout]) | Returns a dictionary with open and value fields. |
| close(channel) | Prevents sends and allows pending messages to drain. |

Timeouts are in seconds. A channel receive reports `open = false` only when the channel has closed and its queue is empty. Core read and write also accept channels. Use receive when a null message must be distinguished from a closed channel.

## net

Connect takes a host, port, and optional settings. Listen takes a host, port, and optional settings and returns a TCP listener. Bind creates a UDP socket. Use port 0 to ask the system for a free local port. Accept returns a TCP peer and can take a timeout in seconds. Resolve returns address records. Local and peer report a socket's address and port.

Read returns a packed byte chunk from a TCP socket. An empty chunk indicates end of stream. UDP reads return a dictionary with data, address, and port fields. Write works with TCP and connected UDP sockets. Send takes an unconnected UDP socket, destination address, port, and payload. Poll checks readiness and accepts a timeout, defaulting to zero. Shutdown finishes the writable side of a TCP connection. Close releases the socket.

Socket options include protocol, timeout, nonblocking, nodelay, and backlog. A client sets tls to true for verified TLS. The ca option specifies a trust bundle when needed. Windows uses the system root store when ca is omitted. A TLS TCP listener supplies certificate and key file paths. Certificate validation includes the peer name or IP address.

## http

`request(options)` takes a url and optional method, headers, query, body, timeout, redirects, binary, max_body, ca, and on_chunk. HTTPS verifies the peer certificate and name. The ca option supplies a custom trust bundle. Windows uses the system root store when ca is omitted. The response has status, headers, body, and url. Response header keys are lowercase and duplicate values are preserved. The binary option returns packed bytes. An on_chunk callback receives packed chunks and leaves body null.

`listen(host, port[, options])` returns a listener. `serve(listener, handler[, request_limit[, max_body]])` calls the handler with method, target, headers, and body fields. Return text, bytes, or a dictionary with status, headers, and body. Supply a certificate and key in the listener options to serve HTTPS. Each connection serves one HTTP request.

## crypto

| Function | Behavior |
| --- | --- |
| hash(algorithm, data) | Computes sha256 or sha512 and returns packed bytes. |
| hmac(algorithm, key, data) | Computes HMAC using the selected digest. |
| random(count) | Returns cryptographically secure random bytes. |
| verify(first, second) | Compares equal-length byte sequences in constant time. |
| derive(password, salt[, iterations[, length]]) | Derives a key using PBKDF2-HMAC-SHA-256. The defaults are 600,000 iterations and 32 bytes. |
| encrypt(key, data[, associated_data]) | Seals data using AES-256-GCM, returning nonce, data, and tag. |
| decrypt(key, sealed[, associated_data]) | Validates the authentication tag before returning plaintext. |

Use a 32-byte key for encryption. Each encryption generates a fresh 12-byte nonce. Associated data must match during decryption.

## runtime

Memory reports process-wide collector statistics, including collection count. Collect requests a full collection. Weak returns a zero-argument function that retrieves its managed target while it remains live and returns null after collection. Conservative stack scanning can extend a target's lifetime. Profile reports executed instructions, JIT compilations, JIT and AOT entries, native instructions and steps delegated to the shared runtime by generated code. Configure reads or tightens instruction_limit and call_limit for the current VM. Version, platform and architecture describe the executing runtime.

## ffi

Load opens a native library. Bind takes a library, symbol name, parameter-descriptor array and result descriptor. It installs the callable on the library and returns the function. For a variadic call, pass the fixed prefix length as a fifth argument and specify the C-promoted type of every trailing parameter. Supported records use a packed layout dictionary. Libffi computes and checks the record's native ABI layout.

Symbol returns an opaque pointer. Alloc returns owned native storage, free releases it, and close unloads the library and invalidates its bindings. Address returns a pointer to pinned packed storage. A raw packed value can also be passed to a ptr argument for the duration of a call. Match native argument and return signatures exactly. Use u8 or i8 for a C byte and char for an Atom Unicode scalar.

Pass structures with inline fixed arrays or packed offsets by pointer when their layout cannot be represented by the host calling convention.

Callback takes an Atom function, parameter descriptors and a return descriptor. Keep the returned pointer live for as long as native code can invoke it. Release the pointer with free once the native library has stopped using it. Callbacks enter the originating VM during a synchronous FFI call on its executing thread. Other invocations return a zero value to native code. A callback error returns zero to the native caller and propagates to Atom when the call completes.

`extension(path)` loads a compiled Atom extension and returns its exports as a library handle. A C extension includes `atom_extension.h` and exports `atom_extension_v1`. The entry point registers functions and values with the supplied registry. Registered functions can retain the API table. The registry itself is valid only during initialization. The extension uses the host runtime through the API table. See the [C extension example](../examples/extension.c).

## archive

Compress and decompress produce and read zlib streams. Compress accepts an optional level from 0 through 9. Zip takes a dictionary of relative entry names and data. List returns the entry names and unzip returns a dictionary of packed bytes. Decompress and unzip accept an output limit in bytes and default to 64 MiB. ZIP extraction reads into memory.

## sqlite

Open returns a database connection and close releases it. Use `:memory:` for an in-memory database. Exec and query take the connection, one SQL statement and an optional array of bound parameters. Exec returns the change count and query returns rows as dictionaries. `transaction(connection, function)` passes the connection to the function and rolls back the savepoint if the function raises an error. The SQLite module is selected at build time.

## resource

`read(name)` returns the packed bytes of a named application resource. Use `--resource NAME=FILE` when building or publishing, or supply a resource loader when embedding Atom.
