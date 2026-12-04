#include "bytes.h"
#include "packed/packed.h"

AtomStatus bytes_read(AtomVM *vm, AtomValue value, ByteSpan *out)
{
    if (value.type == ATOM_PACKED)
    {
        unsigned char *data = NULL;
        AtomStatus status = packed_data(vm, value, &data, &out->length);
        if (status == ATOM_OK)
        {
            out->data = data;
        }
        return status;
    }
    const char *data;
    if (!value_bytes(value, out->scratch, &data, &out->length))
    {
        return atom_error(vm, "expected text or packed bytes");
    }
    out->data = (const unsigned char *)data;
    return ATOM_OK;
}

AtomStatus bytes_allocate(AtomVM *vm, size_t length, AtomValue *value, unsigned char **out)
{
    AtomStatus status = packed_create(vm, value_type(D_U8), true, length, value);
    if (status == ATOM_OK)
    {
        *out = ((Packed *)value->as.object)->storage->data;
    }
    return status;
}

AtomStatus bytes_copy(AtomVM *vm, const void *data, size_t length, AtomValue *out)
{
    unsigned char *target = NULL;
    AtomStatus status = bytes_allocate(vm, length, out, &target);
    if (status == ATOM_OK && length)
    {
        memcpy(target, data, length);
    }
    return status;
}

bool option(AtomValue options, const char *name, AtomValue *out)
{
    *out = atom_null();
    if (!value_table(options))
    {
        return false;
    }
    AtomValue key;
    return atom_string(name, strlen(name), &key) == ATOM_OK && table_lookup(options, key, out);
}
