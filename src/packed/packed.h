#ifndef ATOM_PACKED_H
#define ATOM_PACKED_H

#include "runtime/runtime.h"
#include <stdatomic.h>

typedef struct Layout Layout;
typedef struct
{
    Layout *layout;
    size_t offset;
} Field;

struct Layout
{
    size_t size, align, field_count;
    Descriptor primitive;
    unsigned depth;
    Layout *element;
    size_t elements;
    AtomValue names;
    Field fields[];
};

typedef struct
{
    unsigned char *data;
    size_t length, capacity, generation;
    atomic_size_t pins;
    bool fixed;
} PackedStorage;

struct Packed
{
    Layout *layout;
    PackedStorage *storage;
    size_t offset, length, generation;
    bool sequence, owner;
};

AtomStatus layout_record(AtomVM *vm, AtomValue descriptor, size_t alignment, Layout **out);
AtomStatus layout_fixed(AtomVM *vm, AtomValue descriptor, size_t count, Layout **out);
bool packed_matches(AtomValue value, const Layout *layout);
AtomStatus layout_resolve(AtomVM *vm, AtomValue descriptor, Layout **out);
bool layout_field(const Layout *layout, AtomValue name, Field *out);
bool layout_equal(const Layout *a, const Layout *b);
AtomStatus packed_create(AtomVM *vm, AtomValue descriptor, bool sequence, size_t length, AtomValue *out);
AtomStatus packed_chain_get(AtomVM *vm, AtomValue input, const AtomValue *keys, AtomValue *out);
bool packed_index_project(AtomVM *vm, AtomValue input, AtomValue index, AtomValue name, AtomValue *out);
AtomStatus packed_get(AtomVM *vm, AtomValue input, AtomValue key, AtomValue *out);
AtomStatus packed_set(AtomVM *vm, AtomValue input, AtomValue key, AtomValue value);
AtomStatus packed_field_target(AtomVM *vm, AtomValue input, AtomValue key, Packed *target, AtomValue *fallback);
AtomStatus packed_next(AtomVM *vm, AtomValue input, size_t index, AtomValue *out, bool *more, Packed **cursor);
bool packed_record_pair(AtomVM *vm, AtomValue input, const AtomValue *keys, AtomNativeRecordPair *pair);
bool packed_record_span(AtomValue input, Packed *first, size_t *count);
AtomStatus packed_append(AtomVM *vm, AtomValue input, AtomValue value);
AtomStatus packed_remove(AtomVM *vm, AtomValue input, AtomValue index, AtomValue *out);
AtomStatus packed_count(AtomVM *vm, AtomValue input, size_t *out);
AtomStatus packed_from_native(Layout *layout, const void *data, AtomValue *out);
Packed *packed_alloc_flat_native(Layout *layout, size_t alignment);
AtomStatus packed_from_flat_native(Layout *layout, const void *data, AtomValue *out);
AtomStatus packed_copy(AtomVM *vm, AtomValue input, AtomValue *out);
AtomStatus packed_clear(AtomVM *vm, AtomValue input);
AtomStatus packed_data(AtomVM *vm, AtomValue value, unsigned char **bytes, size_t *size);
unsigned char *packed_f64_span(const AtomValue *value, int64_t first, int64_t end);
AtomStatus packed_scalar_read(Layout *layout, const unsigned char *data, AtomValue *out);
AtomStatus packed_scalar_write(AtomVM *vm, Layout *layout, unsigned char *data, AtomValue value);

#endif
