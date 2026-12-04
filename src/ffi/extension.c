#include "ffi_internal.h"
#include "atom_extension.h"

typedef struct
{
    AtomVM *vm;
    Library *library;
} Registry;

typedef struct
{
    Library *library;
    AtomNative call;
    void *context;
} FunctionEntry;

static AtomStatus invoke(AtomVM *vm, void *ctx, size_t argc, const AtomValue *args, AtomValue *out)
{
    FunctionEntry *entry = ctx;
    if (!entry->library->handle)
    {
        return atom_error(vm, "native extension has been closed");
    }
    ++entry->library->calls;
    AtomStatus status = entry->call(vm, entry->context, argc, args, out);
    --entry->library->calls;
    return status;
}

static AtomStatus value(void *ctx, const char *name, AtomValue item)
{
    Registry *registry = ctx;
    if (!name || !*name)
    {
        return atom_error(registry->vm, "extension export needs a name");
    }
    AtomValue key, existing;
    AtomStatus status = atom_string(name, strlen(name), &key);
    if (status != ATOM_OK)
    {
        return status;
    }
    if (table_lookup(registry->library->members, key, &existing))
    {
        return atom_error(registry->vm, "duplicate extension export");
    }
    return table_store(registry->vm, registry->library->members, key, item);
}

static AtomStatus function(void *ctx, const char *name, AtomNative call, void *context)
{
    Registry *registry = ctx;
    if (!call)
    {
        return atom_error(registry->vm, "extension export needs a function");
    }
    FunctionEntry *entry = mem_alloc(sizeof(*entry));
    if (!entry)
    {
        return ATOM_NO_MEMORY;
    }
    *entry = (FunctionEntry){ registry->library, call, context };
    AtomValue item;
    AtomStatus status = vm_native(invoke, entry, &item);
    return status == ATOM_OK ? value(ctx, name, item) : status;
}

AtomStatus native_extension_init(AtomVM *vm, Library *library, void *address)
{
    static const AtomExtensionAPI api = {
        .version = ATOM_EXTENSION_ABI,
        .error = atom_error,
        .string = atom_string,
        .string_bytes = atom_string_bytes,
        .array = atom_array,
        .dict = atom_dict,
        .get = atom_get,
        .set = atom_set,
        .append = atom_append,
        .call = atom_call,
    };
    AtomExtensionInit initialize;
    _Static_assert(sizeof(initialize) == sizeof(address), "incompatible POSIX symbol representation");
    memcpy(&initialize, &address, sizeof(address));
    Registry registry = { vm, library };
    AtomExtension extension = { &api, vm, &registry, function, value };
    return initialize(&extension);
}
