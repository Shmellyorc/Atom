#ifndef ATOM_RUNTIME_H
#define ATOM_RUNTIME_H

#include "common/common.h"
#include "atom_native_collection.h"
#include "atom_native_iter.h"

#define VALUE_UNSET ((AtomType)127)

typedef struct
{
    size_t length, scalars;
    uint64_t hash;
    char bytes[];
} String;

static inline bool string_equal(const String *left, const String *right)
{
    return left == right || (left->hash == right->hash && left->length == right->length &&
                             !memcmp(left->bytes, right->bytes, left->length));
}

typedef struct AtomNativeEntryPair
{
    AtomValue key, value;
} Entry;

enum
{
    TABLE_EMBEDDED_ENTRIES = 2
};

typedef struct TableIndex TableIndex;

typedef AtomNativeTable Table;

typedef struct
{
    int64_t start, end;
} Range;
typedef AtomNativeCell Cell;

typedef struct ProgramData ProgramData;
typedef struct Prototype Prototype;
typedef struct Packed Packed;

typedef struct
{
    const ProgramData *program;
    const Prototype *prototype;
    AtomNative native;
    void *context;
    AtomValue target, receiver;
    size_t capture_count;
    Cell *captures[];
} Function;

typedef AtomNativeIterator Iterator;

typedef enum
{
    D_I8,
    D_I16,
    D_I32,
    D_I64,
    D_U8,
    D_U16,
    D_U32,
    D_U64,
    D_F32,
    D_F64,
    D_BOOL,
    D_CHAR,
    D_STRING,
    D_ARRAY,
    D_DICT,
    D_TABLE,
    D_FUNCTION,
    D_PTR,
    D_CSTRING,
    D_VOID,
    D_NULL,
    D_RANGE,
    D_PACKED,
    D_MODULE,
    D_LIBRARY,
    D_TYPE,
    D_FILE,
    D_COROUTINE,
    D_TASK,
    D_CHANNEL,
    D_SOCKET,
    D_PROCESS,
    D_DATABASE,
    D_LAYOUT,
    D_COUNT
} Descriptor;
_Static_assert(D_F64 + 1 == ATOM_F64_REPRESENTATION, "native f64 representation must match descriptors");

extern const char *const descriptor_names[D_COUNT];

static inline AtomValue value_object(AtomType type, void *object)
{
    return (AtomValue){ .type = type, .as.object = object };
}

static inline bool value_table(AtomValue value)
{
    return value.type == ATOM_ARRAY || value.type == ATOM_DICT || value.type == ATOM_TABLE ||
           value.type == ATOM_MODULE;
}

static inline AtomValue value_unset(void)
{
    return (AtomValue){ .type = VALUE_UNSET };
}
static inline AtomValue value_type(Descriptor type)
{
    return (AtomValue){ .type = ATOM_TYPE, .as.unsigned_integer = (uint64_t)type };
}

static inline AtomValue value_narrow(AtomValue value, Descriptor descriptor)
{
    value.representation = (uint8_t)(descriptor + 1);
    return value;
}

AtomStatus value_string_known(const char *data, size_t length, size_t scalars, AtomValue *out);
AtomStatus value_concat(AtomVM *vm, AtomValue left, AtomValue right, AtomValue *out);
AtomStatus value_text(const char *data, size_t length, bool force_string, AtomValue *out);
bool value_bytes(AtomValue value, char scratch[4], const char **bytes, size_t *length);
bool value_equal(AtomValue a, AtomValue b);
bool value_compare(AtomValue a, AtomValue b, int *order);
static inline bool value_truth(AtomValue value)
{
    return value.type != ATOM_NULL && !(value.type == ATOM_BOOL && !value.as.boolean);
}
const char *value_name(AtomValue value);
uint64_t value_hash(AtomValue value);
AtomStatus value_repr(AtomValue value, Buffer *buffer);
AtomValue value_descriptor(AtomValue value);
AtomStatus value_convert(AtomVM *vm, Descriptor type, AtomValue value, AtomValue *out);

AtomStatus table_new(AtomType type, AtomValue *out);
AtomStatus table_small_dict(AtomValue *out);
AtomStatus table_array_reserve(size_t capacity, AtomValue *out);
AtomStatus table_array_copy(const AtomValue *items, size_t count, AtomValue *out);
bool table_lookup(AtomValue table, AtomValue key, AtomValue *out);
size_t table_read_text_entry(AtomValue dictionary, AtomValue key, AtomValue *out);
bool table_update_text_entry(AtomValue dictionary, AtomValue key, size_t ordinal, AtomValue input);
void table_read_member(AtomVM *vm, AtomValue table, AtomValue key, AtomValue *out);
void table_read_member_ordinal(AtomValue dict, AtomValue key, size_t *ordinal, AtomValue *out);
const Entry *table_ordered_entries(Table *table);
AtomStatus table_store(AtomVM *vm, AtomValue table, AtomValue key, AtomValue value);
// On success, returns a value slot for a new text key, or NULL for an existing key.
AtomStatus table_insert_text(AtomValue dict, AtomValue key, AtomValue **out);
AtomStatus table_append(AtomVM *vm, AtomValue table, AtomValue value);
AtomStatus table_delete(AtomVM *vm, AtomValue table, AtomValue key, AtomValue *out);
void table_clear(AtomValue table);
size_t table_count(AtomValue table);
bool table_next(AtomValue table, size_t *index, AtomValue *key, AtomValue *value);

AtomStatus value_get(AtomVM *vm, AtomValue value, AtomValue key, bool member, AtomValue *out);
AtomStatus value_set(AtomVM *vm, AtomValue value, AtomValue key, AtomValue input);
AtomStatus value_add(AtomVM *vm, AtomValue value, AtomValue input);
AtomStatus value_count(AtomVM *vm, AtomValue value, AtomValue *out);
AtomStatus iterator_begin(AtomVM *vm, AtomValue iterable, Iterator *iterator);
AtomStatus iterator_next_generic(
    AtomVM *vm, Iterator *iterator, AtomValue *key, AtomValue *value, bool *more, Packed **cursor);
static inline AtomStatus
iterator_next(AtomVM *vm, Iterator *iterator, AtomValue *key, AtomValue *value, bool *more)
{
    if (!atom_iter_fast(iterator))
    {
        return iterator_next_generic(vm, iterator, key, value, more, NULL);
    }
    *more = atom_iter_advance(iterator, key, value);
    return ATOM_OK;
}

#endif
