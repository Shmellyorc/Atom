#include "packed.h"
#include "common/gc_alloc.h"
#include "vm/vm.h"

static bool valid(const Packed *packed)
{
    return packed->owner || packed->generation == packed->storage->generation;
}

static size_t length_of(const Packed *packed)
{
    return packed->owner && packed->sequence ? packed->storage->length : packed->length;
}

unsigned char *packed_f64_span(const AtomValue *value, int64_t first, int64_t end)
{
    if (value->type != ATOM_PACKED || first < 0 || end <= first)
    {
        return NULL;
    }
    const Packed *packed = (const Packed *)value->as.object;
    if (!packed->sequence || packed->layout->primitive != D_F64 || !valid(packed) ||
        (uint64_t)end > length_of(packed))
    {
        return NULL;
    }
    return packed->storage->data + packed->offset;
}

static AtomStatus view(PackedStorage *storage,
                       Layout *layout,
                       size_t offset,
                       size_t length,
                       bool sequence,
                       bool owner,
                       AtomValue *out)
{
    Packed *packed = mem_alloc(sizeof(*packed));
    if (!packed)
    {
        return ATOM_NO_MEMORY;
    }
    *packed = (Packed){ layout, storage, offset, length, storage->generation, sequence, owner };
    *out = value_object(ATOM_PACKED, packed);
    return ATOM_OK;
}

static AtomStatus allocate(Layout *layout, bool sequence, size_t length, const void *source, AtomValue *out)
{
    if (length > SIZE_MAX / layout->size)
    {
        return ATOM_NO_MEMORY;
    }
    PackedStorage *storage = mem_alloc(sizeof(*storage));
    if (!storage)
    {
        return ATOM_NO_MEMORY;
    }
    size_t bytes = length * layout->size;
    storage->data = mem_atomic(bytes ? bytes : 1);
    if (!storage->data)
    {
        return ATOM_NO_MEMORY;
    }
    if (source)
    {
        memcpy(storage->data, source, bytes);
    }
    else
    {
        memset(storage->data, 0, bytes);
    }
    storage->length = storage->capacity = length;
    atomic_init(&storage->pins, 0);
    return view(storage, layout, 0, length, sequence, true, out);
}

AtomStatus packed_create(AtomVM *vm, AtomValue descriptor, bool sequence, size_t length, AtomValue *out)
{
    Layout *layout = NULL;
    AtomStatus status = layout_resolve(vm, descriptor, &layout);
    if (status != ATOM_OK)
    {
        return status;
    }
    if (!sequence && layout->elements)
    {
        return packed_from_native(layout, NULL, out);
    }
    if (!sequence && !layout->field_count)
    {
        unsigned char zero[8] = { 0 };
        return packed_scalar_read(layout, zero, out);
    }
    return allocate(layout, sequence, sequence ? length : 1, NULL, out);
}

static bool index_of(AtomValue key, size_t *index)
{
    uint64_t value;
    if (key.type == ATOM_INT && key.as.integer >= 0)
    {
        value = (uint64_t)key.as.integer;
    }
    else if (key.type == ATOM_UINT)
    {
        value = key.as.unsigned_integer;
    }
    else
    {
        return false;
    }
    if (value > SIZE_MAX)
    {
        return false;
    }
    *index = (size_t)value;
    return true;
}

static bool find_field(AtomVM *vm, Layout *record, AtomValue key, Field *out)
{
    if (!record->field_count || key.type != ATOM_STRING)
    {
        return layout_field(record, key, out);
    }
    const String *name = (const String *)key.as.object;
    uint64_t hash = name->hash;
    size_t slot = (size_t)(hash ^ (hash >> 32) ^ ((uintptr_t)record >> 4)) %
                  (sizeof(vm->packed_fields) / sizeof(*vm->packed_fields));
    PackedFieldCache *entries = vm->packed_fields[slot];
    for (size_t i = 0; i < 2; ++i)
    {
        if (entries[i].record == record && string_equal(entries[i].key, name))
        {
            *out = (Field){ entries[i].field, entries[i].offset };
            return true;
        }
    }
    if (!layout_field(record, key, out))
    {
        return false;
    }
    entries[1] = entries[0];
    entries[0] = (PackedFieldCache){ record, name, out->layout, out->offset };
    return true;
}

static AtomStatus locate(AtomVM *vm, Packed *packed, AtomValue key, Layout **layout, size_t *offset)
{
    if (!valid(packed))
    {
        return atom_error(vm, "packed view was invalidated by removal");
    }
    if (packed->sequence)
    {
        size_t index;
        if (!index_of(key, &index) || index >= length_of(packed))
        {
            return atom_error(vm, "packed index is out of bounds");
        }
        *layout = packed->layout;
        *offset = packed->offset + index * packed->layout->size;
    }
    else
    {
        Field field;
        if (!find_field(vm, packed->layout, key, &field))
        {
            return atom_error(vm, "unknown packed field");
        }
        *layout = field.layout;
        *offset = packed->offset + field.offset;
    }
    return ATOM_OK;
}

static AtomStatus read_at(Packed *packed, Layout *layout, size_t offset, AtomValue *out)
{
    if (layout->elements)
    {
        return view(packed->storage, layout->element, offset, layout->elements, true, false, out);
    }
    if (layout->field_count)
    {
        return view(packed->storage, layout, offset, 1, false, false, out);
    }
    return packed_scalar_read(layout, packed->storage->data + offset, out);
}

AtomStatus packed_next(AtomVM *vm, AtomValue input, size_t index, AtomValue *out, bool *more, Packed **cursor)
{
    Packed *packed = (Packed *)input.as.object;
    if (!valid(packed))
    {
        return atom_error(vm, "packed view was invalidated by removal");
    }
    if (index >= length_of(packed))
    {
        return ATOM_OK;
    }
    *more = true;
    Layout *layout = packed->layout;
    size_t offset = packed->offset + index * layout->size;
    if (cursor && layout->field_count && !layout->elements)
    {
        if (!*cursor)
        {
            *cursor = mem_alloc(sizeof(**cursor));
            if (!*cursor)
            {
                return ATOM_NO_MEMORY;
            }
        }
        **cursor = (Packed){ layout, packed->storage, offset, 1, packed->storage->generation, false, false };
        *out = value_object(ATOM_PACKED, *cursor);
        return ATOM_OK;
    }
    return read_at(packed, layout, offset, out);
}

bool packed_record_span(AtomValue input, Packed *first, size_t *count)
{
    if (input.type != ATOM_PACKED)
    {
        return false;
    }
    const Packed *source = (const Packed *)input.as.object;
    if (!source->sequence || !source->layout->field_count || !valid(source))
    {
        return false;
    }
    *count = length_of(source);
    *first = (Packed){ source->layout, source->storage, source->offset, 1, source->storage->generation, false,
                       false };
    return true;
}

AtomStatus packed_field_target(AtomVM *vm, AtomValue input, AtomValue key, Packed *target, AtomValue *fallback)
{
    target->storage = NULL;
    if (input.type != ATOM_PACKED)
    {
        return value_get(vm, input, key, true, fallback);
    }
    Packed *source = (Packed *)input.as.object;
    Layout *layout = NULL;
    size_t offset = 0;
    AtomStatus status = locate(vm, source, key, &layout, &offset);
    if (status != ATOM_OK)
    {
        return status;
    }
    if (!layout->field_count)
    {
        return read_at(source, layout, offset, fallback);
    }
    *target = (Packed){ layout, source->storage, offset, 1, source->storage->generation, false, false };
    *fallback = atom_null();
    return ATOM_OK;
}

static bool double_offset(AtomVM *vm, Layout *record, AtomValue group, AtomValue name, size_t *out)
{
    Field outer, inner;
    if (!find_field(vm, record, group, &outer) || !find_field(vm, outer.layout, name, &inner) ||
        inner.layout->primitive != D_F64)
    {
        return false;
    }
    *out = outer.offset + inner.offset;
    return true;
}

bool packed_record_pair(AtomVM *vm, AtomValue input, const AtomValue *keys, AtomNativeRecordPair *pair)
{
    if (input.type != ATOM_PACKED)
    {
        return false;
    }
    Packed *packed = (Packed *)input.as.object;
    if (packed->sequence || !valid(packed))
    {
        return false;
    }
    size_t slot = (((uintptr_t)keys[1].as.object >> 5) ^ ((uintptr_t)keys[3].as.object >> 9)) %
                  (sizeof(vm->packed_pairs) / sizeof(*vm->packed_pairs));
    PackedPairCache *cached = &vm->packed_pairs[slot];
    if (cached->record != packed->layout || cached->keys[0] != keys[0].as.object ||
        cached->keys[1] != keys[1].as.object || cached->keys[2] != keys[2].as.object ||
        cached->keys[3] != keys[3].as.object)
    {
        size_t left, right;
        if (!double_offset(vm, packed->layout, keys[0], keys[1], &left) ||
            !double_offset(vm, packed->layout, keys[2], keys[3], &right))
        {
            return false;
        }
        *cached =
            (PackedPairCache){ packed->layout,
                               { keys[0].as.object, keys[1].as.object, keys[2].as.object, keys[3].as.object },
                               left,
                               right };
    }
    unsigned char *data = packed->storage->data + packed->offset;
    pair->left = data + cached->left;
    pair->right = data + cached->right;
    return true;
}

AtomStatus packed_chain_get(AtomVM *vm, AtomValue input, const AtomValue *keys, AtomValue *out)
{
    Packed *packed = (Packed *)input.as.object;
    Layout *layout = NULL;
    size_t offset = 0;
    AtomStatus status = locate(vm, packed, keys[0], &layout, &offset);
    if (status != ATOM_OK)
    {
        return status;
    }
    if (layout->field_count)
    {
        Field field;
        if (!find_field(vm, layout, keys[1], &field))
        {
            return atom_error(vm, "unknown packed field");
        }
        return read_at(packed, field.layout, offset + field.offset, out);
    }

    AtomValue receiver;
    status = read_at(packed, layout, offset, &receiver);
    return status == ATOM_OK ? value_get(vm, receiver, keys[1], true, out) : status;
}

static unsigned char *f64_element(const Packed *packed, AtomValue key)
{
    if (key.type != ATOM_INT || !packed->sequence || packed->layout->primitive != D_F64)
    {
        return NULL;
    }
    uint64_t index = (uint64_t)key.as.integer;
    if (!valid(packed) || index >= length_of(packed))
    {
        return NULL;
    }
    return packed->storage->data + packed->offset + (size_t)index * sizeof(double);
}

bool packed_index_project(AtomVM *vm, AtomValue input, AtomValue key, AtomValue name, AtomValue *out)
{
    const Packed *packed = (const Packed *)input.as.object;
    size_t index;
    if (!packed->sequence || !packed->layout->field_count || !valid(packed) || !index_of(key, &index) ||
        index >= length_of(packed))
    {
        return false;
    }
    Field field;
    if (!find_field(vm, packed->layout, name, &field) || field.layout->field_count || field.layout->elements)
    {
        return false;
    }
    size_t offset = packed->offset + index * packed->layout->size + field.offset;
    return packed_scalar_read(field.layout, packed->storage->data + offset, out) == ATOM_OK;
}

AtomStatus packed_get(AtomVM *vm, AtomValue input, AtomValue key, AtomValue *out)
{
    Packed *packed = (Packed *)input.as.object;
    const unsigned char *element = f64_element(packed, key);
    if (element)
    {
        double value;
        memcpy(&value, element, sizeof(value));
        *out = (AtomValue){ .type = ATOM_FLOAT, .representation = ATOM_F64_REPRESENTATION, .as.real = value };
        return ATOM_OK;
    }
    if (key.type == ATOM_RANGE && packed->sequence)
    {
        Range *range = (Range *)key.as.object;
        if (!valid(packed))
        {
            return atom_error(vm, "packed view was invalidated by removal");
        }
        if (range->start < 0 || range->end < range->start || (uint64_t)range->end > length_of(packed))
        {
            return atom_error(vm, "packed slice is out of bounds");
        }
        size_t offset = packed->offset + (size_t)range->start * packed->layout->size;
        return view(
            packed->storage, packed->layout, offset, (size_t)(range->end - range->start), true, false, out);
    }
    Layout *layout = NULL;
    size_t offset = 0;
    AtomStatus status = locate(vm, packed, key, &layout, &offset);
    return status == ATOM_OK ? read_at(packed, layout, offset, out) : status;
}

bool packed_matches(AtomValue value, const Layout *layout)
{
    if (value.type != ATOM_PACKED)
    {
        return false;
    }
    const Packed *packed = (const Packed *)value.as.object;
    if (!valid(packed))
    {
        return false;
    }
    if (layout->elements)
    {
        return packed->sequence && length_of(packed) == layout->elements &&
               layout_equal(layout->element, packed->layout);
    }
    return !packed->sequence && layout_equal(layout, packed->layout);
}

static AtomStatus write_at(AtomVM *vm, Layout *layout, unsigned char *data, AtomValue value)
{
    if (!layout->field_count && !layout->elements)
    {
        return packed_scalar_write(vm, layout, data, value);
    }
    if (!packed_matches(value, layout))
    {
        return atom_error(vm, "packed layouts differ or the source view is invalid");
    }
    Packed *source = (Packed *)value.as.object;
    memmove(data, source->storage->data + source->offset, layout->size);
    return ATOM_OK;
}

AtomStatus packed_set(AtomVM *vm, AtomValue input, AtomValue key, AtomValue value)
{
    Packed *packed = (Packed *)input.as.object;
    if (value.type == ATOM_FLOAT)
    {
        unsigned char *element = f64_element(packed, key);
        if (element)
        {
            memcpy(element, &value.as.real, sizeof(value.as.real));
            return ATOM_OK;
        }
    }
    Layout *layout = NULL;
    size_t offset = 0;
    AtomStatus status = locate(vm, packed, key, &layout, &offset);
    return status == ATOM_OK ? write_at(vm, layout, packed->storage->data + offset, value) : status;
}

AtomStatus packed_append(AtomVM *vm, AtomValue input, AtomValue value)
{
    Packed *packed = (Packed *)input.as.object;
    if (!packed->owner || !packed->sequence || packed->storage->fixed)
    {
        return atom_error(vm, "only owning packed arrays can grow");
    }
    PackedStorage *storage = packed->storage;
    size_t stride = packed->layout->size;
    if (storage->length == storage->capacity)
    {
        if (atomic_load_explicit(&storage->pins, memory_order_relaxed))
        {
            return atom_error(vm, "cannot relocate pinned storage");
        }
        size_t limit = SIZE_MAX / stride;
        if (storage->length >= limit)
        {
            return ATOM_NO_MEMORY;
        }
        size_t capacity = storage->capacity == 0          ? 1
                          : storage->capacity > limit / 2 ? limit
                                                          : storage->capacity * 2;
        unsigned char *data = mem_atomic(capacity * stride);
        if (!data)
        {
            return ATOM_NO_MEMORY;
        }
        memcpy(data, storage->data, storage->length * stride);
        AtomStatus status = write_at(vm, packed->layout, data + storage->length * stride, value);
        if (status != ATOM_OK)
        {
            return status;
        }
        storage->data = data;
        storage->capacity = capacity;
    }
    else
    {
        AtomStatus status = write_at(vm, packed->layout, storage->data + storage->length * stride, value);
        if (status != ATOM_OK)
        {
            return status;
        }
    }
    ++storage->length;
    return ATOM_OK;
}

AtomStatus packed_remove(AtomVM *vm, AtomValue input, AtomValue index, AtomValue *out)
{
    Packed *packed = (Packed *)input.as.object;
    if (!packed->owner || !packed->sequence || packed->storage->fixed)
    {
        return atom_error(vm, "only owning packed arrays can shrink");
    }
    PackedStorage *storage = packed->storage;
    size_t slot, stride = packed->layout->size;
    if (!index_of(index, &slot) || slot >= storage->length)
    {
        return atom_error(vm, "packed index is out of bounds");
    }
    if (atomic_load_explicit(&storage->pins, memory_order_relaxed))
    {
        return atom_error(vm, "cannot remove from pinned storage");
    }
    if (storage->generation == SIZE_MAX)
    {
        return atom_error(vm, "packed storage generation exhausted");
    }
    unsigned char *data = storage->data + slot * stride;
    AtomStatus status = packed_from_native(packed->layout, data, out);
    if (status != ATOM_OK)
    {
        return status;
    }
    --storage->length;
    ++storage->generation;
    memmove(data, data + stride, (storage->length - slot) * stride);
    return ATOM_OK;
}

AtomStatus packed_count(AtomVM *vm, AtomValue input, size_t *out)
{
    Packed *packed = (Packed *)input.as.object;
    if (!valid(packed))
    {
        return atom_error(vm, "packed view was invalidated by removal");
    }
    *out = packed->sequence ? length_of(packed) : packed->layout->field_count;
    return ATOM_OK;
}

AtomStatus packed_data(AtomVM *vm, AtomValue value, unsigned char **bytes, size_t *size)
{
    if (value.type != ATOM_PACKED)
    {
        return atom_error(vm, "expected packed storage");
    }
    Packed *packed = (Packed *)value.as.object;
    if (!valid(packed))
    {
        return atom_error(vm, "packed view was invalidated by removal");
    }
    *bytes = packed->storage->data + packed->offset;
    *size = length_of(packed) * packed->layout->size;
    return ATOM_OK;
}

AtomStatus packed_clear(AtomVM *vm, AtomValue input)
{
    unsigned char *bytes = NULL;
    size_t size = 0;
    AtomStatus status = packed_data(vm, input, &bytes, &size);
    if (status == ATOM_OK)
    {
        memset(bytes, 0, size);
    }
    return status;
}

AtomStatus packed_copy(AtomVM *vm, AtomValue input, AtomValue *out)
{
    unsigned char *bytes = NULL;
    size_t size = 0;
    AtomStatus status = packed_data(vm, input, &bytes, &size);
    if (status != ATOM_OK)
    {
        return status;
    }
    Packed *packed = (Packed *)input.as.object;
    status = allocate(packed->layout, packed->sequence, length_of(packed), bytes, out);
    if (status == ATOM_OK)
    {
        Packed *copy = (Packed *)out->as.object;
        copy->storage->fixed = packed->owner && packed->storage->fixed;
    }
    return status;
}

AtomStatus packed_from_native(Layout *layout, const void *data, AtomValue *out)
{
    if (!layout->field_count && !layout->elements)
    {
        return packed_scalar_read(layout, data, out);
    }
    AtomStatus status = layout->elements ? allocate(layout->element, true, layout->elements, data, out)
                                         : allocate(layout, false, 1, data, out);
    if (status == ATOM_OK)
    {
        Packed *packed = (Packed *)out->as.object;
        packed->storage->fixed = layout->elements != 0;
    }
    return status;
}

typedef struct
{
    Packed record;
    PackedStorage storage;
    unsigned char data[];
} OwnedNativeRecord;

static const MemDescriptor *owned_record_descriptor(void)
{
    static MemDescriptor descriptor;
    static atomic_bool initialized;
    static atomic_flag lock = ATOMIC_FLAG_INIT;
    if (!atomic_load_explicit(&initialized, memory_order_acquire))
    {
        while (atomic_flag_test_and_set_explicit(&lock, memory_order_acquire))
        {
        }
        if (!atomic_load_explicit(&initialized, memory_order_relaxed))
        {
            // The layout is the only reference outside this allocation.
            GC_word bitmap[MEM_BITMAP_SIZE(OwnedNativeRecord)] = { 0 };
            GC_set_bit(bitmap, GC_WORD_OFFSET(OwnedNativeRecord, record.layout));
            descriptor = mem_descriptor(bitmap, GC_WORD_LEN(OwnedNativeRecord));
            atomic_store_explicit(&initialized, true, memory_order_release);
        }
        atomic_flag_clear_explicit(&lock, memory_order_release);
    }
    return &descriptor;
}

Packed *packed_alloc_flat_native(Layout *layout, size_t alignment)
{
    if (!GC_get_all_interior_pointers() || !alignment || alignment > _Alignof(OwnedNativeRecord) ||
        offsetof(OwnedNativeRecord, data) % alignment || layout->size > SIZE_MAX - sizeof(OwnedNativeRecord))
    {
        return NULL;
    }
    OwnedNativeRecord *allocation =
        mem_alloc_typed(sizeof(*allocation) + layout->size, owned_record_descriptor());
    if (!allocation)
    {
        return NULL;
    }
    // Storage and data are fixed interior pointers into this same allocation.
    allocation->record =
        (Packed){ .layout = layout, .storage = &allocation->storage, .length = 1, .owner = true };
    allocation->storage.data = allocation->data;
    allocation->storage.length = 1;
    allocation->storage.capacity = 1;
    atomic_init(&allocation->storage.pins, 0);
    return &allocation->record;
}

AtomStatus packed_from_flat_native(Layout *layout, const void *data, AtomValue *out)
{
    Packed *record = packed_alloc_flat_native(layout, layout->align);
    if (!record)
    {
        return packed_from_native(layout, data, out);
    }
    memcpy(record->storage->data, data, layout->size);
    *out = value_object(ATOM_PACKED, record);
    return ATOM_OK;
}

AtomStatus atom_packed_bytes(AtomVM *vm, AtomValue packed, void **bytes, size_t *length)
{
    if (!bytes || !length)
    {
        return atom_error(vm, "expected output pointers for packed bytes");
    }
    unsigned char *data = NULL;
    AtomStatus status = packed_data(vm, packed, &data, length);
    if (status == ATOM_OK)
    {
        *bytes = data;
    }
    return status;
}
