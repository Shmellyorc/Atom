#include "ffi_internal.h"

static const char *c_name(AtomValue value)
{
    const char *text;
    size_t length;
    if (!atom_string_bytes(value, &text, &length) || !length || memchr(text, 0, length))
    {
        return NULL;
    }
    return text;
}

static AtomStatus find_symbol(AtomVM *vm, AtomValue library_value, AtomValue name, void **out);

static void finalize_library(void *object, void *data)
{
    (void)data;
    Library *library = object;
    if (library->handle)
    {
        ffi_close_library(NULL, library->handle);
    }
    library->handle = NULL;
}

static AtomStatus load(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    const char *path = argc == 1 ? c_name(argv[0]) : NULL;
    if (!path)
    {
        return atom_error(vm, "expected a native library path");
    }
    Library *library = mem_alloc(sizeof(*library));
    if (!library)
    {
        return ATOM_NO_MEMORY;
    }
    AtomStatus status = table_new(ATOM_DICT, &library->members);
    if (status != ATOM_OK)
    {
        return status;
    }
    status = ffi_open_library(vm, path, &library->handle);
    if (status != ATOM_OK)
    {
        return status;
    }
    mem_finalize(library, finalize_library);
    *out = value_object(ATOM_LIBRARY, library);
    if (!ctx)
    {
        return ATOM_OK;
    }
    static const char entry[] = "atom_extension_v1";
    AtomValue name;
    void *address = NULL;
    status = atom_string(entry, sizeof(entry) - 1, &name);
    if (status == ATOM_OK)
    {
        status = find_symbol(vm, *out, name, &address);
    }
    if (status == ATOM_OK)
    {
        status = native_extension_init(vm, library, address);
    }
    if (status != ATOM_OK)
    {
        finalize_library(library, NULL);
    }
    return status;
}

static AtomStatus close_library(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    (void)ctx;
    if (argc != 1 || argv[0].type != ATOM_LIBRARY)
    {
        return atom_error(vm, "ffi.close expects a native library");
    }
    Library *library = (Library *)argv[0].as.object;
    if (!library->handle || library->calls)
    {
        return atom_error(vm, "native library is closed or in use");
    }
    AtomStatus status = ffi_close_library(vm, library->handle);
    if (status != ATOM_OK)
    {
        return status;
    }
    library->handle = NULL;
    ffi_forget_library(vm, library);
    table_clear(library->members);
    *out = atom_null();
    return ATOM_OK;
}

static AtomStatus find_symbol(AtomVM *vm, AtomValue library_value, AtomValue name, void **out)
{
    const char *text = c_name(name);
    if (library_value.type != ATOM_LIBRARY || !text)
    {
        return atom_error(vm, "expected a native library and symbol name");
    }
    Library *library = (Library *)library_value.as.object;
    if (!library->handle)
    {
        return atom_error(vm, "native library has been closed");
    }
    return ffi_find_symbol(vm, library->handle, text, out);
}

static AtomStatus symbol(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    (void)ctx;
    if (argc != 2)
    {
        return atom_error(vm, "ffi.symbol expects a library and symbol name");
    }
    void *address = NULL;
    AtomStatus status = find_symbol(vm, argv[0], argv[1], &address);
    return status == ATOM_OK ? native_pointer(address, argv[0], false, NULL, out) : status;
}

static bool flat_record_result(NativeType type)
{
    const Layout *layout = type.layout;
    if (type.kind != D_COUNT || !layout->field_count || layout->elements || layout->size != type.abi->size)
    {
        return false;
    }
    // Member reads must return scalar values without exposing a view of the result storage.
    for (size_t i = 0; i < layout->field_count; ++i)
    {
        const Layout *field = layout->fields[i].layout;
        if (field->field_count || field->elements || field->primitive > D_CHAR)
        {
            return false;
        }
    }
    return true;
}

static AtomStatus bind(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    (void)ctx;
    if (argc < 4 || argc > 5 || argv[2].type != ATOM_ARRAY)
    {
        return atom_error(vm,
                          "ffi.bind expects a library, symbol, argument array, return type, and optional fixed "
                          "argument count");
    }
    void *address = NULL;
    AtomStatus status = find_symbol(vm, argv[0], argv[1], &address);
    if (status != ATOM_OK)
    {
        return status;
    }
    Table *args = (Table *)argv[2].as.object;
    size_t count = args->length;
    if (count > UINT_MAX)
    {
        return atom_error(vm, "native parameter count exceeds the libffi representation");
    }
    unsigned fixed = (unsigned)count;
    if (argc == 5)
    {
        if (argv[4].type != ATOM_INT || argv[4].as.integer < 1 || (uint64_t)argv[4].as.integer >= count)
        {
            return atom_error(vm, "variadic bindings require a fixed prefix and promoted trailing types");
        }
        fixed = (unsigned)argv[4].as.integer;
    }
    NativeBinding *binding;
    if (count > (SIZE_MAX - sizeof(*binding)) / sizeof(*binding->args))
    {
        return ATOM_NO_MEMORY;
    }
    binding = mem_alloc(sizeof(*binding) + count * sizeof(*binding->args));
    ffi_type **types = count ? mem_array(count, sizeof(*types), false) : NULL;
    if (!binding || (count && !types))
    {
        return ATOM_NO_MEMORY;
    }
    binding->library = (Library *)argv[0].as.object;
    _Static_assert(sizeof(binding->address) == sizeof(address), "incompatible native symbol representation");
    memcpy(&binding->address, &address, sizeof(address));
    status = native_type(vm, argv[3], true, &binding->result);
    for (size_t i = 0; status == ATOM_OK && i < count; ++i)
    {
        status = native_type(vm, args->items[i], false, &binding->args[i]);
        types[i] = binding->args[i].abi;
    }
    if (status != ATOM_OK)
    {
        return status;
    }
    ffi_status prepared =
        argc == 5 ? ffi_prep_cif_var(
                        &binding->cif, FFI_DEFAULT_ABI, fixed, (unsigned)count, binding->result.abi, types)
                  : ffi_prep_cif(&binding->cif, FFI_DEFAULT_ABI, (unsigned)count, binding->result.abi, types);
    if (prepared != FFI_OK)
    {
        return atom_error(vm, "libffi rejected the native signature");
    }
    if (!ffi_stack_bytes(&binding->cif, &binding->stack_bytes))
    {
        return atom_error(vm, "native signature exceeds the stack size representation");
    }
    binding->flat_record_result = flat_record_result(binding->result);
    if (binding->flat_record_result)
    {
        vm->ffi_record_call = ffi_record_call;
    }
    AtomNative entry = binding->stack_bytes > INLINE_FFI_STACK ? native_call_large : native_call;
    status = vm_native(entry, binding, out);
    if (status == ATOM_OK)
    {
        status = table_store(vm, binding->library->members, argv[1], *out);
    }
    return status;
}

AtomStatus native_library_member(AtomVM *vm, AtomValue value, AtomValue key, AtomValue *out)
{
    Library *library = (Library *)value.as.object;
    if (!library->handle)
    {
        return atom_error(vm, "native library has been closed");
    }
    if (!table_lookup(library->members, key, out))
    {
        return atom_error(vm, "native symbol has not been bound");
    }
    return ATOM_OK;
}

AtomStatus ffi_module(AtomVM *vm)
{
    static const NativeEntry entries[] = {
        { "load", load, NULL },
        { "extension", load, "extension" },
        { "close", close_library, NULL },
        { "symbol", symbol, NULL },
        { "bind", bind, NULL },
        { "alloc", pointer_alloc, NULL },
        { "free", pointer_free, NULL },
        { "address", pointer_address, NULL },
        { "callback", native_callback, NULL },
    };
    AtomValue module;
    AtomStatus status = table_new(ATOM_DICT, &module);
    if (status == ATOM_OK)
    {
        status = module_functions(vm, module, entries, sizeof(entries) / sizeof(*entries));
    }
    return status == ATOM_OK ? atom_register_module(vm, "ffi", module) : status;
}
