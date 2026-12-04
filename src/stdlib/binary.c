#include "bytes.h"
#include "packed/packed.h"

static AtomStatus selected_layout(AtomVM *vm, AtomValue value, Layout **out)
{
    if (value.type == ATOM_PACKED)
    {
        *out = ((Packed *)value.as.object)->layout;
        return ATOM_OK;
    }
    return layout_resolve(vm, value, out);
}

static AtomStatus metric(AtomVM *vm, void *ctx, size_t count, const AtomValue *args, AtomValue *out)
{
    if (count != 1)
    {
        return atom_error(vm, "expected one packed value or descriptor");
    }
    char mode = *(const char *)ctx;
    size_t result = 0;
    if (mode == 'z' && args[0].type == ATOM_PACKED)
    {
        unsigned char *ignored;
        AtomStatus status = packed_data(vm, args[0], &ignored, &result);
        if (status != ATOM_OK)
        {
            return status;
        }
    }
    else
    {
        Layout *layout = NULL;
        AtomStatus status = selected_layout(vm, args[0], &layout);
        if (status != ATOM_OK)
        {
            return status;
        }
        result = mode == 'a' ? layout->align : layout->size;
    }
    *out = result <= INT64_MAX ? atom_int((int64_t)result) : atom_uint(result);
    return ATOM_OK;
}

static AtomStatus offset(AtomVM *vm, void *ctx, size_t count, const AtomValue *args, AtomValue *out)
{
    (void)ctx;
    if (count != 2)
    {
        return atom_error(vm, "binary.offset expects a layout and field name");
    }
    Layout *layout = NULL;
    AtomStatus status = selected_layout(vm, args[0], &layout);
    if (status != ATOM_OK)
    {
        return status;
    }
    Field field;
    if (!layout_field(layout, args[1], &field))
    {
        return atom_error(vm, "unknown layout field");
    }
    *out = field.offset <= INT64_MAX ? atom_int((int64_t)field.offset) : atom_uint(field.offset);
    return ATOM_OK;
}

static AtomStatus view(AtomVM *vm, void *ctx, size_t count, const AtomValue *args, AtomValue *out)
{
    (void)ctx;
    if (count != 2 || args[0].type != ATOM_PACKED || args[1].type != ATOM_RANGE)
    {
        return atom_error(vm, "binary.view expects a packed array and range");
    }
    return packed_get(vm, args[0], args[1], out);
}

static AtomStatus utf8(AtomVM *vm, void *ctx, size_t count, const AtomValue *args, AtomValue *out)
{
    (void)ctx;
    if (count != 1)
    {
        return atom_error(vm, "binary.utf8 expects text");
    }
    char scratch[4];
    const char *bytes;
    size_t length;
    if (!value_bytes(args[0], scratch, &bytes, &length))
    {
        return atom_error(vm, "binary.utf8 expects text");
    }
    AtomStatus status = packed_create(vm, value_type(D_U8), true, length, out);
    if (status == ATOM_OK && length)
    {
        memcpy(((Packed *)out->as.object)->storage->data, bytes, length);
    }
    return status;
}

static AtomStatus text(AtomVM *vm, void *ctx, size_t count, const AtomValue *args, AtomValue *out)
{
    (void)ctx;
    if (count != 1 || args[0].type != ATOM_PACKED)
    {
        return atom_error(vm, "binary.text expects packed bytes");
    }
    unsigned char *data = NULL;
    size_t length = 0;
    AtomStatus status = packed_data(vm, args[0], &data, &length);
    if (status != ATOM_OK)
    {
        return status;
    }
    status = atom_string((const char *)data, length, out);
    return status == ATOM_RUNTIME_ERROR ? atom_error(vm, "invalid UTF-8 in packed bytes") : status;
}

static bool little_endian(void)
{
    uint16_t value = 1;
    return *(unsigned char *)&value == 1;
}

static void swap_bytes(unsigned char *data, size_t size)
{
    for (size_t i = 0; i < size / 2; ++i)
    {
        unsigned char tmp = data[i];
        data[i] = data[size - 1 - i];
        data[size - 1 - i] = tmp;
    }
}

static bool byte_order(AtomValue value, bool *swap)
{
    const char *order;
    size_t length;
    if (!atom_string_bytes(value, &order, &length))
    {
        return false;
    }
    if (length == 6 && !memcmp(order, "native", 6))
    {
        *swap = false;
    }
    else if (length == 6 && !memcmp(order, "little", 6))
    {
        *swap = !little_endian();
    }
    else if (length == 3 && !memcmp(order, "big", 3))
    {
        *swap = little_endian();
    }
    else
    {
        return false;
    }
    return true;
}

static void record_bytes(const Layout *layout, unsigned char *target, const unsigned char *source, bool swap)
{
    if (layout->elements)
    {
        for (size_t i = 0; i < layout->elements; ++i)
        {
            size_t at = i * layout->element->size;
            record_bytes(layout->element, target + at, source + at, swap);
        }
        return;
    }
    if (!layout->field_count)
    {
        memcpy(target, source, layout->size);
        if (swap)
        {
            swap_bytes(target, layout->size);
        }
        return;
    }
    for (size_t i = 0; i < layout->field_count; ++i)
    {
        Field field = layout->fields[i];
        record_bytes(field.layout, target + field.offset, source + field.offset, swap);
    }
}

static AtomStatus
pack_record(AtomVM *vm, bool unpack, Layout *layout, AtomValue value, bool swap, AtomValue *out)
{
    if (value.type != ATOM_PACKED)
    {
        return atom_error(vm, "record serialization expects packed data");
    }
    if (!unpack && !packed_matches(value, layout))
    {
        return atom_error(vm, "record layout differs from the supplied layout");
    }
    unsigned char *source = NULL;
    size_t size;
    AtomStatus status = packed_data(vm, value, &source, &size);
    if (status != ATOM_OK)
    {
        return status;
    }
    if (size != layout->size)
    {
        return atom_error(vm, "packed byte count differs from record size");
    }
    unsigned char *target = NULL;
    if (unpack)
    {
        target = mem_atomic(size);
        if (!target)
        {
            return ATOM_NO_MEMORY;
        }
        memset(target, 0, size);
    }
    else
    {
        status = bytes_allocate(vm, size, out, &target);
    }
    if (status != ATOM_OK)
    {
        return status;
    }
    record_bytes(layout, target, source, swap);
    return unpack ? packed_from_native(layout, target, out) : ATOM_OK;
}

static AtomStatus pack(AtomVM *vm, void *ctx, size_t count, const AtomValue *args, AtomValue *out)
{
    bool unpack = ctx != NULL;
    bool swap = false;
    if (count < 2 || count > 3 || (count == 3 && !byte_order(args[2], &swap)))
    {
        return atom_error(vm, "expected a descriptor, value or bytes, and optional byte order");
    }
    Layout *layout = NULL;
    AtomStatus status = layout_resolve(vm, args[0], &layout);
    if (status != ATOM_OK)
    {
        return status;
    }
    if (layout->field_count || layout->elements)
    {
        return pack_record(vm, unpack, layout, args[1], swap, out);
    }
    unsigned char raw[8];
    if (unpack)
    {
        unsigned char *bytes = NULL;
        size_t size = 0;
        status = packed_data(vm, args[1], &bytes, &size);
        if (status != ATOM_OK)
        {
            return status;
        }
        if (size != layout->size)
        {
            return atom_error(vm, "packed byte count differs from scalar size");
        }
        memcpy(raw, bytes, size);
        if (swap)
        {
            swap_bytes(raw, size);
        }
        status = packed_scalar_read(layout, raw, out);
        return status == ATOM_RUNTIME_ERROR ? atom_error(vm, "invalid packed scalar") : status;
    }
    status = packed_scalar_write(vm, layout, raw, args[1]);
    if (status != ATOM_OK)
    {
        return status;
    }
    if (swap)
    {
        swap_bytes(raw, layout->size);
    }
    status = packed_create(vm, value_type(D_U8), true, layout->size, out);
    if (status == ATOM_OK)
    {
        memcpy(((Packed *)out->as.object)->storage->data, raw, layout->size);
    }
    return status;
}

static AtomStatus swap(AtomVM *vm, void *ctx, size_t count, const AtomValue *args, AtomValue *out)
{
    (void)ctx;
    if (count != 1 || args[0].type != ATOM_PACKED)
    {
        return atom_error(vm, "binary.swap expects packed scalars");
    }
    Packed *p = (Packed *)args[0].as.object;
    if (!p->sequence || p->layout->field_count || p->layout->elements)
    {
        return atom_error(vm, "binary.swap expects a scalar array");
    }
    AtomStatus status = packed_copy(vm, args[0], out);
    if (status != ATOM_OK)
    {
        return status;
    }
    unsigned char *bytes = NULL;
    size_t size = 0;
    status = packed_data(vm, *out, &bytes, &size);
    if (status != ATOM_OK)
    {
        return status;
    }
    for (size_t i = 0; i < size; i += p->layout->size)
    {
        swap_bytes(bytes + i, p->layout->size);
    }
    return ATOM_OK;
}

static AtomStatus layout_value(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    bool fixed = ctx != NULL;
    if (argc < 1 || argc > 2 || (fixed && argc != 2) ||
        (argc == 2 &&
         (argv[1].type != ATOM_INT || argv[1].as.integer <= 0 || (uint64_t)argv[1].as.integer > SIZE_MAX)))
    {
        return atom_error(vm, "expected layout and fixed count or optional packing alignment");
    }
    size_t number = argc == 2 ? (size_t)argv[1].as.integer : 0;
    Layout *layout = NULL;
    AtomStatus status =
        fixed ? layout_fixed(vm, argv[0], number, &layout) : layout_record(vm, argv[0], number, &layout);
    if (status == ATOM_OK)
    {
        *out = value_object(ATOM_LAYOUT, layout);
    }
    return status;
}

AtomStatus binary_module(AtomVM *vm)
{
    static const NativeEntry entries[] = {
        { "size", metric, "z" },    { "align", metric, "a" },         { "stride", metric, "s" },
        { "offset", offset, NULL }, { "view", view, NULL },           { "utf8", utf8, NULL },
        { "text", text, NULL },     { "layout", layout_value, NULL }, { "fixed", layout_value, "fixed" },
        { "pack", pack, NULL },     { "unpack", pack, "unpack" },     { "swap", swap, NULL },
    };
    AtomValue module;
    AtomStatus status = table_new(ATOM_DICT, &module);
    if (status == ATOM_OK)
    {
        status = module_functions(vm, module, entries, sizeof(entries) / sizeof(*entries));
    }
    if (status == ATOM_OK)
    {
        status = binary_encodings(vm, module);
    }
    return status == ATOM_OK ? atom_register_module(vm, "binary", module) : status;
}
