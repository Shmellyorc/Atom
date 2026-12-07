#include "ffi_internal.h"
#include "vm/stack.h"

struct NativeCallback
{
    ffi_cif cif;
    ffi_closure *closure;
    void *identity;
    AtomValue function;
    NativeType result;
    unsigned running;
    NativeType args[];
};

bool native_callback_in_use(const NativeCallback *callback)
{
    return callback && callback->running;
}

void native_callback_release(NativeCallback *callback)
{
    if (callback->closure)
    {
        ffi_closure_free(callback->closure);
        callback->closure = NULL;
    }
}

static void finalize_callback(void *object, void *data)
{
    (void)data;
    Pointer *pointer = object;
    if (pointer->callback)
    {
        native_callback_release(pointer->callback);
    }
}

static AtomStatus argument(AtomVM *vm, NativeType type, const void *raw, AtomValue *out)
{
    if (type.kind == D_PTR || type.kind == D_CSTRING)
    {
        void *pointer;
        memcpy(&pointer, raw, sizeof(pointer));
        if (type.kind == D_PTR)
        {
            return native_pointer(pointer, atom_null(), false, NULL, out);
        }
        if (!pointer)
        {
            *out = atom_null();
            return ATOM_OK;
        }
        AtomStatus status = atom_string(pointer, strlen(pointer), out);
        return status == ATOM_RUNTIME_ERROR ? atom_error(vm, "callback received an invalid UTF-8 cstring")
                                            : status;
    }
    AtomStatus status = packed_from_native(type.layout, raw, out);
    return status == ATOM_RUNTIME_ERROR ? atom_error(vm, "callback received an invalid native scalar") : status;
}

static bool widened(NativeType type)
{
    return type.kind <= D_CHAR && type.kind != D_F32 && type.kind != D_F64 && type.abi->size < sizeof(ffi_arg);
}

static AtomStatus return_value(AtomVM *vm, NativeType type, AtomValue value, void *out)
{
    if (type.kind == D_VOID)
    {
        return ATOM_OK;
    }
    if (type.kind == D_PTR)
    {
        void *address;
        AtomStatus status = native_pointer_address(vm, value, &address);
        if (status == ATOM_OK)
        {
            memcpy(out, &address, sizeof(address));
        }
        return status;
    }
    if (type.kind == D_COUNT)
    {
        if (value.type != ATOM_PACKED)
        {
            return atom_error(vm, "callback requires a packed record result");
        }
        Packed *record = (Packed *)value.as.object;
        if (record->sequence || !layout_equal(type.layout, record->layout))
        {
            return atom_error(vm, "callback returned an incompatible packed record");
        }
        unsigned char *bytes = NULL;
        size_t size;
        AtomStatus status = packed_data(vm, value, &bytes, &size);
        if (status == ATOM_OK)
        {
            memcpy(out, bytes, size);
        }
        return status;
    }
    if (widened(type))
    {
        AtomValue converted;
        AtomStatus status = value_convert(vm, type.kind, value, &converted);
        if (status != ATOM_OK)
        {
            return status;
        }
        if (type.kind <= D_I64)
        {
            ffi_sarg result = (ffi_sarg)converted.as.integer;
            memcpy(out, &result, sizeof(result));
        }
        else
        {
            ffi_arg result = type.kind == D_BOOL   ? converted.as.boolean
                             : type.kind == D_CHAR ? converted.as.character
                                                   : (ffi_arg)converted.as.unsigned_integer;
            memcpy(out, &result, sizeof(result));
        }
        return ATOM_OK;
    }
    return packed_scalar_write(vm, type.layout, out, value);
}

static void callback_dispatch(ffi_cif *cif, void *result, void **args, void *data)
{
    NativeCallback *callback = data;
    NativeType type = callback->result;
    size_t width = type.kind == D_VOID ? 0 : widened(type) ? sizeof(ffi_arg) : type.abi->size;
    if (width)
    {
        memset(result, 0, width);
    }
    ForeignCall *active = ffi_active_call;
    if (!active || active->status != ATOM_OK || active->vm->ffi_identity != callback->identity)
    {
        return;
    }
    AtomVM *vm = active->vm;
    if (!vm_stack_available(vm))
    {
        active->status = vm_stack_error(vm);
        return;
    }
    size_t count = cif->nargs;
#if defined(__STDC_NO_VLA__) || defined(_MSC_VER)
    enum
    {
        inline_count = INLINE_FFI_ARGS
    };
#else
    size_t inline_count = count && count <= INLINE_FFI_ARGS ? count : 1;
#endif
    AtomValue small[inline_count];
    AtomValue *argv = count <= INLINE_FFI_ARGS ? small : mem_array(count, sizeof(*argv), false);
    if (!argv)
    {
        active->status = ATOM_NO_MEMORY;
        return;
    }
    ++callback->running;
    AtomStatus status = ATOM_OK;
    for (size_t i = 0; status == ATOM_OK && i < count; ++i)
    {
        status = argument(vm, callback->args[i], args[i], &argv[i]);
    }
    AtomValue out;
    if (status == ATOM_OK)
    {
        status = vm_execute(vm, callback->function, count, argv, &out);
    }
    if (status == ATOM_OK)
    {
        status = return_value(vm, type, out, result);
    }
    active->status = status;
    --callback->running;
}

AtomStatus native_callback(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    (void)ctx;
    if (argc != 3 || argv[0].type != ATOM_FUNCTION || argv[1].type != ATOM_ARRAY)
    {
        return atom_error(vm, "ffi.callback expects a function, argument array, and return type");
    }
    Table *arguments = (Table *)argv[1].as.object;
    size_t count = arguments->length;
    if (count > UINT_MAX)
    {
        return atom_error(vm, "callback parameter count exceeds the libffi representation");
    }
    NativeCallback *callback;
    if (count > (SIZE_MAX - sizeof(*callback)) / sizeof(*callback->args))
    {
        return ATOM_NO_MEMORY;
    }
    callback = mem_alloc(sizeof(*callback) + count * sizeof(*callback->args));
    ffi_type **types = count ? mem_array(count, sizeof(*types), false) : NULL;
    if (!callback || (count && !types))
    {
        return ATOM_NO_MEMORY;
    }
    if (!vm->ffi_identity)
    {
        vm->ffi_identity = mem_atomic(1);
    }
    if (!vm->ffi_identity)
    {
        return ATOM_NO_MEMORY;
    }
    callback->identity = vm->ffi_identity;
    callback->function = argv[0];
    AtomStatus status = native_type(vm, argv[2], true, &callback->result);
    if (status == ATOM_OK && callback->result.kind == D_CSTRING)
    {
        return atom_error(vm, "callback cstring return requires an explicitly owned ptr");
    }
    for (size_t i = 0; status == ATOM_OK && i < count; ++i)
    {
        status = native_type(vm, arguments->items[i], false, &callback->args[i]);
        types[i] = callback->args[i].abi;
    }
    if (status != ATOM_OK)
    {
        return status;
    }
    if (ffi_prep_cif(&callback->cif, FFI_DEFAULT_ABI, (unsigned)count, callback->result.abi, types) != FFI_OK)
    {
        return atom_error(vm, "libffi rejected the callback signature");
    }
    size_t stack_bytes;
    if (!ffi_stack_bytes(&callback->cif, &stack_bytes) ||
        (stack_bytes > INLINE_FFI_STACK && !vm_stack_available_for(vm, stack_bytes)))
    {
        return vm_stack_error(vm);
    }
    void *code;
    callback->closure = ffi_closure_alloc(sizeof(ffi_closure), &code);
    if (!callback->closure)
    {
        return atom_error(vm, "could not allocate an executable callback");
    }
    if (ffi_prep_closure_loc(callback->closure, &callback->cif, callback_dispatch, callback, code) != FFI_OK)
    {
        native_callback_release(callback);
        return atom_error(vm, "could not prepare the native callback");
    }
    status = native_pointer(code, atom_null(), false, NULL, out);
    if (status == ATOM_OK)
    {
        Pointer *pointer = (Pointer *)out->as.object;
        pointer->callback = callback;
        mem_finalize(pointer, finalize_callback);
    }
    else
    {
        native_callback_release(callback);
    }
    return status;
}
