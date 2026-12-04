#include "runtime.h"
#include "vm/vm.h"
#include "packed/packed.h"
#ifdef ATOM_WITH_FFI
#include "ffi/ffi_internal.h"
#endif

static AtomStatus slice(AtomVM *vm, AtomValue value, Range range, AtomValue *out)
{
    if (range.start < 0 || range.end < range.start)
    {
        return atom_error(vm, "slice bounds must be nonnegative and ordered");
    }
    if (value.type == ATOM_STRING || value.type == ATOM_CHAR)
    {
        char scratch[4];
        const char *bytes;
        size_t length, lo = 0, hi = 0;
        if (!value_bytes(value, scratch, &bytes, &length))
        {
            return ATOM_RUNTIME_ERROR;
        }
        size_t scalars = value.type == ATOM_CHAR ? 1 : ((String *)value.as.object)->scalars;
        if ((uint64_t)range.end > scalars)
        {
            return atom_error(vm, "text slice is out of bounds");
        }
        for (int64_t i = 0; i < range.end; ++i)
        {
            uint32_t scalar;
            hi += utf8_read(bytes + hi, length - hi, &scalar);
            if (i + 1 == range.start)
            {
                lo = hi;
            }
        }
        return value_string_known(bytes + lo, hi - lo, (size_t)(range.end - range.start), out);
    }
    if (value.type == ATOM_ARRAY || value.type == ATOM_TABLE)
    {
        Table *table = (Table *)value.as.object;
        if ((uint64_t)range.end > table->length)
        {
            return atom_error(vm, "array slice is out of bounds");
        }
        size_t length = (size_t)(range.end - range.start);
        const AtomValue *items = length ? table->items + range.start : NULL;
        return table_array_copy(items, length, out);
    }
    return atom_error(vm, "slice requires text or a sequential collection");
}

static AtomValue *array_integer_slot(AtomValue array, int64_t index)
{
    Table *table = (Table *)array.as.object;
    return (uint64_t)index < table->length ? &table->items[index] : NULL;
}

static AtomStatus text_index(AtomVM *vm, AtomValue value, AtomValue key, AtomValue *out)
{
    if (key.type != ATOM_INT || key.as.integer < 0)
    {
        return atom_error(vm, "text index must be a nonnegative integer");
    }

    uint64_t index = (uint64_t)key.as.integer;
    if (value.type == ATOM_STRING)
    {
        const String *text = (const String *)value.as.object;
        if (index >= text->scalars)
        {
            return atom_error(vm, "text index is out of bounds");
        }
        if (text->length == text->scalars)
        {
            return atom_char((unsigned char)text->bytes[index], out);
        }
    }

    char scratch[4];
    const char *bytes;
    size_t length;
    if (!value_bytes(value, scratch, &bytes, &length))
    {
        return ATOM_RUNTIME_ERROR;
    }

    size_t offset = 0;
    while (offset < length)
    {
        uint32_t scalar;
        size_t width = utf8_read(bytes + offset, length - offset, &scalar);
        if (index == 0)
        {
            return atom_char(scalar, out);
        }
        offset += width;
        --index;
    }

    return atom_error(vm, "text index is out of bounds");
}

AtomStatus value_get(AtomVM *vm, AtomValue value, AtomValue key, bool member, AtomValue *out)
{
    if (!member && value.type == ATOM_ARRAY && key.type == ATOM_INT)
    {
        const AtomValue *slot = array_integer_slot(value, key.as.integer);
        if (!slot)
        {
            *out = atom_null();
            return atom_error(vm, "array index is out of bounds");
        }
        *out = *slot;
        return ATOM_OK;
    }
    if (value.type == ATOM_PACKED)
    {
        return packed_get(vm, value, key, out);
    }
#ifdef ATOM_WITH_FFI
    if (value.type == ATOM_LIBRARY)
    {
        return native_library_member(vm, value, key, out);
    }
#endif
    if (member)
    {
        return vm_member(vm, value, key, out);
    }
    if (key.type == ATOM_RANGE && (value.type == ATOM_STRING || value.type == ATOM_CHAR ||
                                   value.type == ATOM_ARRAY || value.type == ATOM_TABLE))
    {
        return slice(vm, value, *(Range *)key.as.object, out);
    }
    if (value_table(value))
    {
        bool found = table_lookup(value, key, out);
        if (!found && value.type == ATOM_ARRAY)
        {
            return atom_error(vm, "array index is out of bounds");
        }
        return ATOM_OK;
    }
    if (value.type == ATOM_STRING || value.type == ATOM_CHAR)
    {
        return text_index(vm, value, key, out);
    }
    return vm_fail(vm, ATOM_RUNTIME_ERROR, NULL, (Location){ 0 }, "cannot index %s", value_name(value));
}

AtomStatus value_set(AtomVM *vm, AtomValue value, AtomValue key, AtomValue input)
{
    if (value.type == ATOM_ARRAY && key.type == ATOM_INT)
    {
        AtomValue *slot = array_integer_slot(value, key.as.integer);
        if (!slot)
        {
            return atom_error(vm, "array index is out of bounds");
        }
        *slot = input;
        return ATOM_OK;
    }
    if (value.type == ATOM_PACKED)
    {
        return packed_set(vm, value, key, input);
    }
    if (!value_table(value) || value.type == ATOM_MODULE)
    {
        return atom_error(vm, "assignment requires an array, dictionary, or hybrid table");
    }
    return table_store(vm, value, key, input);
}

AtomStatus value_add(AtomVM *vm, AtomValue value, AtomValue input)
{
    return value.type == ATOM_PACKED ? packed_append(vm, value, input) : table_append(vm, value, input);
}

AtomStatus value_count(AtomVM *vm, AtomValue value, AtomValue *out)
{
    uint64_t length;
    if (value.type == ATOM_PACKED)
    {
        size_t count;
        AtomStatus status = packed_count(vm, value, &count);
        if (status != ATOM_OK)
        {
            return status;
        }
        length = count;
    }
    else if (value_table(value))
    {
        length = table_count(value);
    }
    else if (value.type == ATOM_STRING)
    {
        length = ((String *)value.as.object)->scalars;
    }
    else if (value.type == ATOM_CHAR)
    {
        length = 1;
    }
    else if (value.type == ATOM_RANGE)
    {
        Range *range = (Range *)value.as.object;
        length = range->start < range->end ? (uint64_t)range->end - (uint64_t)range->start : 0;
    }
    else
    {
        return atom_error(vm, "count requires a collection, text, or range");
    }
    *out = length > INT64_MAX ? atom_uint(length) : atom_int((int64_t)length);
    return ATOM_OK;
}

AtomStatus iterator_begin(AtomVM *vm, AtomValue value, Iterator *iter)
{
    *iter = (Iterator){ .iterable = value };
    if (value.type == ATOM_RANGE)
    {
        const Range *range = (const Range *)value.as.object;
        iter->mode = ATOM_ITER_RANGE;
        iter->next = iter->start = range->start;
        iter->end = range->end;
    }
    else if (value.type == ATOM_ARRAY)
    {
        const Table *array = (const Table *)value.as.object;
        // Reload the buffer and length after changes to the array during iteration.
        iter->mode = ATOM_ITER_ARRAY;
        iter->items = &array->items;
        iter->length = &array->length;
    }
    else if (value.type == ATOM_PACKED)
    {
        const Packed *packed = (const Packed *)value.as.object;
        if (!packed->sequence)
        {
            return atom_error(vm, "expected a packed array");
        }
        if (packed->layout->primitive == D_F64)
        {
            iter->mode = ATOM_ITER_F64;
            iter->data = &packed->storage->data;
            iter->offset = packed->offset;
            iter->length = packed->owner ? &packed->storage->length : &packed->length;
            iter->generation = packed->owner ? NULL : &packed->storage->generation;
            iter->expected_generation = packed->generation;
        }
    }
    else if (!value_table(value) && value.type != ATOM_STRING && value.type != ATOM_CHAR)
    {
        return atom_error(vm, "value is not iterable");
    }
    return ATOM_OK;
}

AtomStatus
iterator_next_generic(AtomVM *vm, Iterator *iter, AtomValue *key, AtomValue *value, bool *more, Packed **cursor)
{
    AtomValue input = iter->iterable;
    AtomValue unused;
    if (!key)
    {
        key = &unused;
    }
    *key = *value = atom_null();
    *more = false;
    if (value_table(input))
    {
        *more = table_next(input, &iter->index, key, value);
        return ATOM_OK;
    }
    if (input.type == ATOM_PACKED)
    {
        AtomStatus status = packed_next(vm, input, iter->index, value, more, cursor);
        if (status != ATOM_OK || !*more)
        {
            return status;
        }
        *key = iter->index <= INT64_MAX ? atom_int((int64_t)iter->index) : atom_uint(iter->index);
        ++iter->index;
        return ATOM_OK;
    }
    char scratch[4];
    const char *bytes;
    size_t length;
    if (!value_bytes(input, scratch, &bytes, &length))
    {
        return atom_error(vm, "iterator is uninitialized");
    }
    if (iter->index < length)
    {
        uint32_t scalar;
        iter->index += utf8_read(bytes + iter->index, length - iter->index, &scalar);
        *key = atom_int(iter->next++);
        *more = true;
        return atom_char(scalar, value);
    }
    return ATOM_OK;
}
