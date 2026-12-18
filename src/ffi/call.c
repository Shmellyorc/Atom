#include "ffi_internal.h"
#include "vm/stack.h"
#include "common/gc_alloc.h"

_Thread_local ForeignCall *ffi_active_call;

typedef union
{
    ffi_arg word;
    ffi_sarg signed_word;
    void *pointer;
    _Alignas(max_align_t) unsigned char bytes[16];
} Storage;

typedef struct
{
    Pointer *pointer;
    PackedStorage *storage;
} Pin;

typedef struct
{
    NativeBinding *binding;
    ffi_call_plan *plan;
} CallPlan;

enum
{
    CALL_CACHE_SIZE = 16
};

struct FfiCallCache
{
    CallPlan entries[CALL_CACHE_SIZE];
};

static void dispose_ffi(AtomVM *vm)
{
    for (size_t i = 0; i < CALL_CACHE_SIZE; ++i)
    {
        ffi_call_plan_free(vm->ffi_calls->entries[i].plan);
    }
    vm->ffi_calls = NULL;
}

void ffi_forget_library(AtomVM *vm, const Library *library)
{
    if (!vm->ffi_calls)
    {
        return;
    }
    for (size_t i = 0; i < CALL_CACHE_SIZE; ++i)
    {
        CallPlan *entry = &vm->ffi_calls->entries[i];
        if (!entry->binding || entry->binding->library != library)
        {
            continue;
        }
        ffi_call_plan_free(entry->plan);
        *entry = (CallPlan){ 0 };
    }
}

static ffi_call_plan *find_plan(AtomVM *vm, NativeBinding *binding)
{
    if (!vm->ffi_calls)
    {
        vm->ffi_calls = mem_alloc(sizeof(*vm->ffi_calls));
        if (!vm->ffi_calls)
        {
            return NULL;
        }
        vm->dispose_ffi = dispose_ffi;
    }
    uintptr_t bits = (uintptr_t)binding;
    size_t bucket = ((bits >> 4) ^ (bits >> 10)) % (CALL_CACHE_SIZE / 2);
    CallPlan *entries = &vm->ffi_calls->entries[bucket * 2], *free_entry = NULL;
    for (size_t i = 0; i < 2; ++i)
    {
        if (entries[i].binding == binding)
        {
            return entries[i].plan;
        }
        if (!entries[i].binding)
        {
            free_entry = &entries[i];
        }
    }
    /* Use the prepared interface for collisions instead of allocating on each call. */
    if (!free_entry)
    {
        return NULL;
    }
    *free_entry = (CallPlan){ .binding = binding, .plan = ffi_call_plan_alloc(&binding->cif) };
    return free_entry->plan;
}

static AtomStatus marshal(AtomVM *vm, NativeType type, const AtomValue *input, Storage *raw, void **arg)
{
    AtomValue value = *input;
    if ((type.kind == D_I64 && value.type == ATOM_INT) || (type.kind == D_U64 && value.type == ATOM_UINT) ||
        (type.kind == D_F64 && value.type == ATOM_FLOAT))
    {
        // libffi reads scalar arguments from these addresses before entering the callee.
        *arg = (void *)&input->as;
        return ATOM_OK;
    }
    *arg = raw;
    switch (type.kind)
    {
    case D_PTR:
        if (value.type == ATOM_PACKED)
        {
            unsigned char *bytes = NULL;
            size_t length;
            AtomStatus status = packed_data(vm, value, &bytes, &length);
            raw->pointer = bytes;
            return status;
        }
        return native_pointer_address(vm, value, &raw->pointer);
    case D_CSTRING:
    {
        raw->pointer = NULL;
        if (value.type == ATOM_NULL)
        {
            return ATOM_OK;
        }
        char scratch[4];
        const char *text;
        size_t length;
        if (!value_bytes(value, scratch, &text, &length) || memchr(text, 0, length))
        {
            return atom_error(vm, "native cstring requires text without embedded NUL");
        }
        if (value.type == ATOM_CHAR)
        {
            text = mem_text(text, length);
            if (!text)
            {
                return ATOM_NO_MEMORY;
            }
        }
        raw->pointer = (void *)text;
        return ATOM_OK;
    }
    case D_COUNT:
    {
        if (value.type != ATOM_PACKED)
        {
            return atom_error(vm, "native record argument requires a packed record");
        }
        Packed *packed = (Packed *)value.as.object;
        if (packed->sequence || !layout_equal(type.layout, packed->layout))
        {
            return atom_error(vm, "native argument has an incompatible record layout");
        }
        unsigned char *data = NULL;
        size_t length;
        AtomStatus status = packed_data(vm, value, &data, &length);
        *arg = data;
        return status;
    }
    default:
        return packed_scalar_write(vm, type.layout, raw->bytes, value);
    }
}

static AtomStatus unmarshal(AtomVM *vm, NativeBinding *binding, const void *result, AtomValue *out)
{
    NativeType type = binding->result;
    const Storage *raw = result;
    switch (type.kind)
    {
    case D_VOID:
        *out = atom_null();
        return ATOM_OK;
    case D_PTR:
        return native_pointer(raw->pointer, value_object(ATOM_LIBRARY, binding->library), false, NULL, out);
    case D_CSTRING:
        if (!raw->pointer)
        {
            *out = atom_null();
            return ATOM_OK;
        }
        return atom_string(raw->pointer, strlen(raw->pointer), out);
    case D_COUNT:
        return binding->flat_record_result ? packed_from_flat_native(type.layout, result, out)
                                           : packed_from_native(type.layout, result, out);
    default:
        if (type.abi->size < sizeof(ffi_arg) && type.kind != D_F32)
        {
            if (type.kind <= D_I64)
            {
                *out = value_narrow(atom_int((int64_t)raw->signed_word), type.kind);
            }
            else if (type.kind == D_BOOL)
            {
                *out = atom_bool(raw->word != 0);
            }
            else if (type.kind == D_CHAR)
            {
                if (atom_char((uint32_t)raw->word, out) != ATOM_OK)
                {
                    return atom_error(vm, "native call returned an invalid Unicode scalar");
                }
            }
            else
            {
                *out = value_narrow(atom_uint(raw->word), type.kind);
            }
            return ATOM_OK;
        }
        return packed_scalar_read(type.layout, raw->bytes, out);
    }
}

static AtomStatus
invoke(AtomVM *vm, NativeBinding *binding, size_t argc, const AtomValue *argv, AtomValue *out, Packed *previous)
{
    if (!vm->config.allow_ffi)
    {
        return atom_error(vm, "native interoperability is disabled by the host");
    }
    if (!binding->library->handle)
    {
        return atom_error(vm, "native library has been closed");
    }
    if (argc != binding->cif.nargs)
    {
        return atom_error(vm, "wrong number of native call arguments");
    }
#if defined(__STDC_NO_VLA__) || defined(_MSC_VER)
    enum
    {
        inline_count = INLINE_FFI_ARGS
    };
#else
    size_t inline_count = argc && argc <= INLINE_FFI_ARGS ? argc : 1;
#endif
    Storage local[inline_count], result = { 0 };
    void *local_args[inline_count];
    Pin local_pins[inline_count];
    Storage *raw = argc <= INLINE_FFI_ARGS ? local : mem_array(argc, sizeof(*raw), false);
    void **args = argc <= INLINE_FFI_ARGS ? local_args : mem_array(argc, sizeof(*args), false);
    Pin *pins = argc <= INLINE_FFI_ARGS ? local_pins : mem_array(argc, sizeof(*pins), false);
    if (!raw || !args || !pins)
    {
        return ATOM_NO_MEMORY;
    }
    size_t pinned = 0;
    for (size_t i = 0; i < argc; ++i)
    {
        AtomStatus status = marshal(vm, binding->args[i], &argv[i], &raw[i], &args[i]);
        if (status != ATOM_OK)
        {
            return status;
        }
        if (binding->args[i].kind != D_PTR)
        {
            continue;
        }
        if (argv[i].type == ATOM_POINTER)
        {
            pins[pinned++] = (Pin){ .pointer = (Pointer *)argv[i].as.object };
        }
        else if (argv[i].type == ATOM_PACKED)
        {
            pins[pinned++] = (Pin){ .storage = ((Packed *)argv[i].as.object)->storage };
        }
    }
    void *output = &result;
    unsigned char *bytes = NULL;
    size_t width = 0;
    if (previous)
    {
        AtomStatus status = packed_data(vm, value_object(ATOM_PACKED, previous), &bytes, &width);
        if (status != ATOM_OK)
        {
            return status;
        }
        // Small or partial register results use the existing ABI-sized temporary.
        if (width >= sizeof(ffi_arg) && width % sizeof(ffi_arg) == 0 &&
            (uintptr_t)bytes % binding->result.abi->alignment == 0 && (uintptr_t)bytes % _Alignof(ffi_arg) == 0)
        {
            output = bytes;
        }
    }
    Packed *owned = NULL;
    if (output == &result && binding->result.kind == D_COUNT && binding->cif.rtype->size > sizeof(result))
    {
        const ffi_type *abi = binding->cif.rtype;
        if (!previous && binding->flat_record_result)
        {
            size_t alignment = abi->alignment < _Alignof(ffi_arg) ? _Alignof(ffi_arg) : abi->alignment;
            owned = packed_alloc_flat_native(binding->result.layout, alignment);
        }
        if (owned)
        {
            output = owned->storage->data;
        }
        else
        {
            output = mem_atomic(abi->size);
            if (!output)
            {
                return ATOM_NO_MEMORY;
            }
        }
    }
    ForeignCall active = { .vm = vm };
    ForeignCall *caller = ffi_active_call;
    ffi_active_call = &active;
    for (size_t i = 0; i < pinned; ++i)
    {
        if (pins[i].pointer)
        {
            ++pins[i].pointer->calls;
        }
        else
        {
            atomic_fetch_add_explicit(&pins[i].storage->pins, 1, memory_order_relaxed);
        }
    }
    ++binding->library->calls;
    ffi_call_plan *plan = find_plan(vm, binding);
    if (plan)
    {
        ffi_call_plan_invoke(plan, binding->address, output, args);
    }
    else
    {
        ffi_call(&binding->cif, binding->address, output, args);
    }
    --binding->library->calls;
    for (size_t i = 0; i < pinned; ++i)
    {
        if (pins[i].pointer)
        {
            --pins[i].pointer->calls;
        }
        else
        {
            atomic_fetch_sub_explicit(&pins[i].storage->pins, 1, memory_order_relaxed);
        }
    }
    ffi_active_call = caller;
    // A nested callback can collect while libffi is writing the result.
    GC_reachable_here(owned);
    if (active.status != ATOM_OK)
    {
        return active.status;
    }
    if (bytes)
    {
        if (output != bytes)
        {
            memcpy(bytes, output, width);
        }
        *out = value_object(ATOM_PACKED, previous);
        return ATOM_OK;
    }
    if (owned)
    {
        *out = value_object(ATOM_PACKED, owned);
        return ATOM_OK;
    }
    return unmarshal(vm, binding, output, out);
}

AtomStatus native_call(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    return invoke(vm, ctx, argc, argv, out, NULL);
}

AtomStatus native_call_large(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    NativeBinding *binding = ctx;
    if (!vm_stack_available_for(vm, binding->stack_bytes))
    {
        return vm_stack_error(vm);
    }
    return invoke(vm, binding, argc, argv, out, NULL);
}

AtomStatus ffi_record_call(AtomVM *vm,
                           AtomNative native,
                           void *ctx,
                           size_t argc,
                           const AtomValue *argv,
                           AtomValue *out,
                           Packed **cache)
{
    if (native != native_call && native != native_call_large)
    {
        return native(vm, ctx, argc, argv, out);
    }
    NativeBinding *binding = ctx;
    if (native == native_call_large && !vm_stack_available_for(vm, binding->stack_bytes))
    {
        return vm_stack_error(vm);
    }
    if (!binding->flat_record_result)
    {
        return invoke(vm, binding, argc, argv, out, NULL);
    }
    Packed *previous = *cache;
    if (previous && previous->layout != binding->result.layout)
    {
        previous = NULL;
    }
    AtomStatus status = invoke(vm, binding, argc, argv, out, previous);
    if (status == ATOM_OK)
    {
        *cache = (Packed *)out->as.object;
    }
    return status;
}
