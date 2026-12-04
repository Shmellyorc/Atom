"""Workloads and eligible peer implementations for the Linux benchmark driver."""

# l = Lua, j = LuaJIT, g = Go, c = direct C dependency control.
# AOT is the only benchmark executable that carries an embedded resource.
GROUPS = {
    "arithmetic": {
        "integer": "ljg", "floating": "ljg", "mixed": "ljg",
        "bitwise": "ljg", "conversions": "g", "mathematics": "ljg",
    },
    "control": {
        "small_for": "ljg", "large_for": "ljg", "nested_for": "ljg", "while_loop": "ljg",
        "nested_while": "ljg", "range_iter": "ljg", "array_iter": "ljg", "dict_iter": "ljg",
        "predictable": "ljg", "unpredictable": "ljg", "exits": "ljg", "mixed_types": "ljg",
    },
    "functions": {
        "direct": "ljg", "indirect": "ljg", "arguments": "lj", "recursion": "ljg",
        "closure_create": "ljg", "closure_invoke": "ljg", "methods": "ljg", "return_collection": "ljg",
    },
    "collections": {
        "array_create": "ljg", "array_index": "ljg", "array_edit": "ljg",
        "dictionary_small": "ljg", "dictionary_lookup": "ljg", "dictionary_edit": "ljg",
        "dictionary_nested": "ljg", "hybrid": "ljg", "algorithms": "ljg",
    },
    "packed": {
        "packed_i8": "jg", "packed_i32": "jg", "packed_i64": "jg",
        "packed_f32": "jg", "packed_f64": "jg", "packed_records": "jg", "packed_bulk": "g",
    },
    "text": {"ascii": "ljg", "unicode": "lg", "text_pipeline": "ljg", "string_keys": "ljg"},
    "memory": {"short_lived": "ljg", "graph": "ljg", "cycles": "ljg", "packed_allocations": "g", "gc_pause": ""},
    "errors": {"try_body": "lj", "finally_body": "", "throw_catch": "lj", "nested_errors": "", "cleanup": ""},
    "concurrency": {
        "coroutine_create": "lj", "coroutine_resume": "lj", "coroutine_switch": "lj",
        "cancellation": "", "worker_create": "", "channel": "g", "parallel": "g", "background": "",
    },
    "native": {"ffi_scalar": "j", "ffi_arguments": "j", "ffi_record": "j", "ffi_pointer": "j", "ffi_callback": "j"},
    "library": {"binary_processing": "g", "digest": "gc", "read_resource": "", "json_parse": "gc", "json_roundtrip": "g"},
    "applications": {"entities": "ljg", "inventory": "ljg", "tiles": "ljg", "pathfinding": "ljg", "events": "ljg"},
}

WORKLOADS = {case: (group, peers) for group, cases in GROUPS.items() for case, peers in cases.items()}
SIZES = (64, 512, 4096)
SEED = 37
SAMPLE = "Atom performance fixture\n"
