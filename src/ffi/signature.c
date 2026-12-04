#include "ffi_internal.h"

static ffi_type *primitive_abi(Descriptor kind)
{
    switch (kind)
    {
    case D_I8:
        return &ffi_type_sint8;
    case D_I16:
        return &ffi_type_sint16;
    case D_I32:
        return &ffi_type_sint32;
    case D_I64:
        return &ffi_type_sint64;
    case D_BOOL:
    case D_U8:
        return &ffi_type_uint8;
    case D_U16:
        return &ffi_type_uint16;
    case D_CHAR:
    case D_U32:
        return &ffi_type_uint32;
    case D_U64:
        return &ffi_type_uint64;
    case D_F32:
        return &ffi_type_float;
    case D_F64:
        return &ffi_type_double;
    case D_PTR:
    case D_CSTRING:
        return &ffi_type_pointer;
    case D_VOID:
        return &ffi_type_void;
    default:
        return NULL;
    }
}

static AtomStatus record_abi(AtomVM *vm, Layout *layout, ffi_type **out)
{
    if (layout->elements)
    {
        return atom_error(vm, "fixed arrays are passed through ptr in native signatures");
    }
    if (!layout->field_count)
    {
        *out = primitive_abi(layout->primitive);
        return *out ? ATOM_OK : atom_error(vm, "unsupported native field type");
    }
    ffi_type *abi = mem_alloc(sizeof(*abi));
    ffi_type **children = mem_alloc((layout->field_count + 1) * sizeof(*children));
    size_t *offsets = mem_atomic(layout->field_count * sizeof(*offsets));
    if (!abi || !children || !offsets)
    {
        return ATOM_NO_MEMORY;
    }
    for (size_t i = 0; i < layout->field_count; ++i)
    {
        AtomStatus status = record_abi(vm, layout->fields[i].layout, &children[i]);
        if (status != ATOM_OK)
        {
            return status;
        }
    }
    *abi = (ffi_type){ .type = FFI_TYPE_STRUCT, .elements = children };
    if (ffi_get_struct_offsets(FFI_DEFAULT_ABI, abi, offsets) != FFI_OK || abi->size != layout->size ||
        abi->alignment != layout->align)
    {
        return atom_error(vm, "packed layout differs from the native calling convention");
    }
    for (size_t i = 0; i < layout->field_count; ++i)
    {
        if (offsets[i] != layout->fields[i].offset)
        {
            return atom_error(vm, "invalid native field alignment");
        }
    }
    *out = abi;
    return ATOM_OK;
}

AtomStatus native_type(AtomVM *vm, AtomValue spec, bool result, NativeType *out)
{
    *out = (NativeType){ 0 };
    if (spec.type == ATOM_DICT || spec.type == ATOM_LAYOUT)
    {
        out->kind = D_COUNT;
        AtomStatus status = layout_resolve(vm, spec, &out->layout);
        return status == ATOM_OK ? record_abi(vm, out->layout, &out->abi) : status;
    }
    if (spec.type != ATOM_TYPE || spec.as.unsigned_integer >= D_COUNT)
    {
        return atom_error(vm, "native signature requires a type descriptor or layout");
    }
    out->kind = (Descriptor)spec.as.unsigned_integer;
    out->abi = primitive_abi(out->kind);
    if (!out->abi || (out->kind == D_VOID && !result))
    {
        return atom_error(vm, "unsupported native signature type");
    }
    if (out->kind <= D_CHAR)
    {
        return layout_resolve(vm, spec, &out->layout);
    }
    return ATOM_OK;
}
