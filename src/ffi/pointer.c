#include "ffi_internal.h"

static void release(Pointer *pointer)
{
    if (pointer->deallocate)
    {
        pointer->deallocate(pointer->allocation_context, pointer->address);
    }
    else if (pointer->owns)
    {
        free(pointer->address);
    }
    if (pointer->callback)
    {
        native_callback_release(pointer->callback);
    }
    if (pointer->storage)
    {
        atomic_fetch_sub_explicit(&pointer->storage->pins, 1, memory_order_relaxed);
    }
    *pointer = (Pointer){ 0 };
}

static void finalize(void *object, void *data)
{
    (void)data;
    release(object);
}

AtomStatus native_pointer(void *address, AtomValue owner, bool owns, PackedStorage *storage, AtomValue *out)
{
    if (!address)
    {
        *out = atom_null();
        return ATOM_OK;
    }
    Pointer *pointer = mem_alloc(sizeof(*pointer));
    if (!pointer)
    {
        return ATOM_NO_MEMORY;
    }
    *pointer = (Pointer){ .address = address, .owner = owner, .storage = storage, .owns = owns };
    if (storage)
    {
        atomic_fetch_add_explicit(&storage->pins, 1, memory_order_relaxed);
    }
    if (owns || storage)
    {
        mem_finalize(pointer, finalize);
    }
    *out = value_object(ATOM_POINTER, pointer);
    return ATOM_OK;
}

AtomStatus native_pointer_address(AtomVM *vm, AtomValue input, void **address)
{
    *address = NULL;
    if (input.type == ATOM_NULL)
    {
        return ATOM_OK;
    }
    if (input.type == ATOM_POINTER)
    {
        Pointer *pointer = (Pointer *)input.as.object;
        if (!pointer->address)
        {
            return atom_error(vm, "native pointer has been released");
        }
        if (pointer->owner.type == ATOM_LIBRARY && !((Library *)pointer->owner.as.object)->handle)
        {
            return atom_error(vm, "native library has been closed");
        }
        *address = pointer->address;
        return ATOM_OK;
    }
    return atom_error(vm, "expected a native pointer or null");
}

AtomStatus pointer_alloc(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    (void)ctx;
    if (argc != 1 || argv[0].type != ATOM_INT || argv[0].as.integer <= 0 ||
        (uint64_t)argv[0].as.integer > SIZE_MAX)
    {
        return atom_error(vm, "ffi.alloc expects a positive byte count");
    }
    size_t size = (size_t)argv[0].as.integer;
    void *context = vm->config.native_memory_context;
    void *address = vm->config.allocate_native ? vm->config.allocate_native(context, size) : calloc(1, size);
    if (!address)
    {
        return ATOM_NO_MEMORY;
    }
    if (vm->config.allocate_native)
    {
        memset(address, 0, size);
    }
    AtomStatus status = native_pointer(address, atom_null(), true, NULL, out);
    if (status == ATOM_OK)
    {
        Pointer *pointer = (Pointer *)out->as.object;
        pointer->deallocate = vm->config.free_native;
        pointer->allocation_context = context;
    }
    else if (vm->config.free_native)
    {
        vm->config.free_native(context, address);
    }
    else
    {
        free(address);
    }
    return status;
}

AtomStatus pointer_free(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    (void)ctx;
    if (argc != 1 || argv[0].type != ATOM_POINTER)
    {
        return atom_error(vm, "ffi.free expects an owned pointer");
    }
    Pointer *pointer = (Pointer *)argv[0].as.object;
    if (!pointer->address || pointer->calls || native_callback_in_use(pointer->callback) ||
        (!pointer->owns && !pointer->storage && !pointer->callback))
    {
        return atom_error(vm, "cannot release this native pointer");
    }
    release(pointer);
    *out = atom_null();
    return ATOM_OK;
}

AtomStatus pointer_address(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    (void)ctx;
    if (argc != 1 || argv[0].type != ATOM_PACKED)
    {
        return atom_error(vm, "ffi.address expects packed storage");
    }
    Packed *storage = (Packed *)argv[0].as.object;
    unsigned char *bytes = NULL;
    size_t length;
    AtomStatus status = packed_data(vm, argv[0], &bytes, &length);
    if (status != ATOM_OK)
    {
        return status;
    }
    return native_pointer(bytes, argv[0], false, storage->storage, out);
}
