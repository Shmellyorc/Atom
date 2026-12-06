#include "runtime.h"
#include "common/gc_alloc.h"
#include "vm/vm.h"
#include <math.h>

enum
{
    ARRAY_EMBEDDED_ITEMS = 8
};

static void *inline_storage(Table *table)
{
    _Static_assert(sizeof(Table) % _Alignof(AtomValue) == 0, "embedded collection values need alignment");
    return table + 1;
}

struct TableIndex
{
    size_t holes;
    size_t slots[];
};

static bool index_of(AtomValue key, size_t *index)
{
    uint64_t number;
    if (key.type == ATOM_INT && key.as.integer >= 0)
    {
        number = (uint64_t)key.as.integer;
    }
    else if (key.type == ATOM_UINT)
    {
        number = key.as.unsigned_integer;
    }
    else if (key.type == ATOM_FLOAT && key.as.real >= 0 && key.as.real < 0x1p64 &&
             key.as.real == trunc(key.as.real))
    {
        number = (uint64_t)key.as.real;
    }
    else
    {
        return false;
    }
    if (number > SIZE_MAX)
    {
        return false;
    }
    *index = (size_t)number;
    return true;
}

static AtomStatus table_value(AtomType type, Table *table, size_t embedded, AtomValue *out)
{
    if (!table)
    {
        return ATOM_NO_MEMORY;
    }
    if (embedded)
    {
        table->entries = inline_storage(table);
        table->entry_capacity = embedded;
    }
    *out = value_object(type, table);
    return ATOM_OK;
}

AtomStatus table_new(AtomType type, AtomValue *out)
{
    size_t embedded = type == ATOM_ARRAY ? 0 : TABLE_EMBEDDED_ENTRIES;
    Table *table = mem_alloc(sizeof(*table) + embedded * sizeof(Entry));
    return table_value(type, table, embedded, out);
}

typedef struct
{
    Table table;
    Entry entries[TABLE_EMBEDDED_ENTRIES];
} SmallDictionary;

static const MemDescriptor *small_dictionary_descriptor(void)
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
            GC_word bitmap[MEM_BITMAP_SIZE(SmallDictionary)] = { 0 };
            GC_set_bit(bitmap, GC_WORD_OFFSET(SmallDictionary, table.items));
            GC_set_bit(bitmap, GC_WORD_OFFSET(SmallDictionary, table.entries));
            GC_set_bit(bitmap, GC_WORD_OFFSET(SmallDictionary, table.index));
            for (unsigned i = 0; i < TABLE_EMBEDDED_ENTRIES; ++i)
            {
                size_t offset = i * GC_WORD_LEN(Entry);
                GC_set_bit(bitmap, offset + GC_WORD_OFFSET(SmallDictionary, entries[0].key.as));
                GC_set_bit(bitmap, offset + GC_WORD_OFFSET(SmallDictionary, entries[0].value.as));
            }
            descriptor = mem_descriptor(bitmap, GC_WORD_LEN(SmallDictionary));
            atomic_store_explicit(&initialized, true, memory_order_release);
        }
        atomic_flag_clear_explicit(&lock, memory_order_release);
    }
    return &descriptor;
}

AtomStatus table_small_dict(AtomValue *out)
{
    _Static_assert(offsetof(SmallDictionary, entries) == sizeof(Table), "inline entry layout must match");
    Table *table = mem_alloc_typed(sizeof(SmallDictionary), small_dictionary_descriptor());
    return table_value(ATOM_DICT, table, TABLE_EMBEDDED_ENTRIES, out);
}

AtomStatus table_array_reserve(size_t capacity, AtomValue *out)
{
    if (capacity > INT64_MAX || capacity > SIZE_MAX / sizeof(AtomValue))
    {
        return ATOM_NO_MEMORY;
    }
    if (capacity && capacity <= ARRAY_EMBEDDED_ITEMS)
    {
        Table *table = mem_alloc(sizeof(*table) + capacity * sizeof(*table->items));
        if (!table)
        {
            return ATOM_NO_MEMORY;
        }
        table->items = inline_storage(table);
        table->capacity = capacity;
        *out = value_object(ATOM_ARRAY, table);
        return ATOM_OK;
    }
    AtomStatus status = table_new(ATOM_ARRAY, out);
    if (status != ATOM_OK || !capacity)
    {
        return status;
    }
    Table *table = (Table *)out->as.object;
    table->items = mem_alloc(capacity * sizeof(*table->items));
    if (!table->items)
    {
        return ATOM_NO_MEMORY;
    }
    table->capacity = capacity;
    return ATOM_OK;
}

AtomStatus table_array_copy(const AtomValue *items, size_t count, AtomValue *out)
{
    AtomStatus status = table_array_reserve(count, out);
    if (status == ATOM_OK && count)
    {
        Table *table = (Table *)out->as.object;
        memcpy(table->items, items, count * sizeof(*items));
        table->length = count;
    }
    return status;
}

AtomStatus atom_array(AtomValue *out)
{
    mem_init();
    return out ? table_new(ATOM_ARRAY, out) : ATOM_RUNTIME_ERROR;
}

AtomStatus atom_dict(AtomValue *out)
{
    mem_init();
    return out ? table_new(ATOM_DICT, out) : ATOM_RUNTIME_ERROR;
}

static bool matches(const Entry *entry, AtomValue key)
{
    if (key.type == ATOM_STRING && entry->key.type == ATOM_STRING)
    {
        return string_equal((const String *)key.as.object, (const String *)entry->key.as.object);
    }

    return value_equal(entry->key, key);
}

static uint64_t key_hash(AtomValue key)
{
    return key.type == ATOM_STRING ? ((const String *)key.as.object)->hash : value_hash(key);
}

static size_t slot_for(const Table *table, AtomValue key)
{
    const size_t *slots = table->index->slots;
    size_t mask = table->slot_capacity - 1;
    size_t slot = (size_t)key_hash(key) & mask;
    while (slots[slot])
    {
        Entry *entry = &table->entries[slots[slot] - 1];
        if (matches(entry, key))
        {
            break;
        }
        slot = (slot + 1) & mask;
    }
    return slot;
}

static void reindex(Table *table)
{
    size_t *slots = table->index->slots;
    memset(slots, 0, table->slot_capacity * sizeof(*slots));
    size_t mask = table->slot_capacity - 1;
    for (size_t i = 0; i < table->used; ++i)
    {
        size_t slot = (size_t)key_hash(table->entries[i].key) & mask;
        while (slots[slot])
        {
            slot = (slot + 1) & mask;
        }
        slots[slot] = i + 1;
    }
}

static void compact_entries(Table *table, bool keep_index)
{
    size_t end = table->used + table->index->holes;
    size_t live = 0;
    for (size_t i = 0; i < end; ++i)
    {
        Entry entry = table->entries[i];
        if (entry.key.type != VALUE_UNSET)
        {
            if (live != i)
            {
                if (keep_index)
                {
                    table->index->slots[slot_for(table, entry.key)] = live + 1;
                }
                table->entries[live] = entry;
            }
            ++live;
        }
    }
    memset(table->entries + live, 0, (end - live) * sizeof(*table->entries));
    table->index->holes = 0;
}

const Entry *table_ordered_entries(Table *table)
{
    if (table->index && table->index->holes)
    {
        compact_entries(table, true);
    }
    return table->entries;
}

static bool dense(AtomValue value)
{
    return value.type == ATOM_ARRAY || value.type == ATOM_TABLE;
}

static size_t linear_entry(const Table *table, AtomValue key)
{
    for (size_t i = 0; i < table->used; ++i)
    {
        if (matches(&table->entries[i], key))
        {
            return i;
        }
    }
    return SIZE_MAX;
}

static size_t entry_for(const Table *table, AtomValue key)
{
    if (table->slot_capacity)
    {
        return table->index->slots[slot_for(table, key)] - 1;
    }

    return linear_entry(table, key);
}

bool table_lookup(AtomValue value, AtomValue key, AtomValue *out)
{
    Table *table = (Table *)value.as.object;
    size_t index;
    if (dense(value) && index_of(key, &index) && index < table->length)
    {
        *out = table->items[index];
        return true;
    }
    if (table->used)
    {
        size_t entry = entry_for(table, key);
        if (entry != SIZE_MAX)
        {
            *out = table->entries[entry].value;
            return true;
        }
    }
    *out = atom_null();
    return false;
}

size_t table_read_text_entry(AtomValue dictionary, AtomValue key, AtomValue *out)
{
    const Table *table = (const Table *)dictionary.as.object;
    size_t ordinal = table->used ? entry_for(table, key) : SIZE_MAX;
    *out = ordinal == SIZE_MAX ? atom_null() : table->entries[ordinal].value;
    return ordinal;
}

bool table_update_text_entry(AtomValue dictionary, AtomValue key, size_t ordinal, AtomValue input)
{
    Table *table = (Table *)dictionary.as.object;
    size_t end = table->used + (table->index ? table->index->holes : 0);
    if (ordinal >= end || !matches(&table->entries[ordinal], key))
    {
        return false;
    }
    table->entries[ordinal].value = input;
    return true;
}

void table_read_member_ordinal(AtomValue dict, AtomValue key, size_t *ordinal, AtomValue *out)
{
    const Table *table = (const Table *)dict.as.object;
    size_t end = table->used + (table->index ? table->index->holes : 0);
    size_t index = *ordinal;
    if (index >= end || !matches(&table->entries[index], key))
    {
        index = table->used ? entry_for(table, key) : SIZE_MAX;
        *ordinal = index;
    }
    *out = index == SIZE_MAX ? atom_null() : table->entries[index].value;
}

void table_read_member(AtomVM *vm, AtomValue object, AtomValue key, AtomValue *out)
{
    const Table *table = (const Table *)object.as.object;
    if (key.type != ATOM_STRING)
    {
        table_lookup(object, key, out);
        return;
    }
    if (!table->index)
    {
        size_t index = linear_entry(table, key);
        *out = index == SIZE_MAX ? atom_null() : table->entries[index].value;
        return;
    }
    const String *name = (const String *)key.as.object;
    size_t *hint = &vm->member_offsets[name->hash % (sizeof(vm->member_offsets) / sizeof(*hint))];
    size_t index = *hint;
    // The offset is shared by objects with similarly ordered fields. Always
    // match the current key, since deletion, growth or a different object can move it.
    if (index < table->used)
    {
        const Entry *entry = &table->entries[index];
        if (entry->key.type == ATOM_STRING && string_equal(name, (const String *)entry->key.as.object))
        {
            *out = entry->value;
            return;
        }
    }
    index = entry_for(table, key);
    if (index == SIZE_MAX)
    {
        *out = atom_null();
        return;
    }
    *hint = index;
    *out = table->entries[index].value;
}

static void close_slot(Table *table, size_t gap)
{
    size_t *slots = table->index->slots;
    size_t mask = table->slot_capacity - 1;
    for (size_t next = (gap + 1) & mask; slots[next]; next = (next + 1) & mask)
    {
        size_t entry = slots[next] - 1;
        size_t home = (size_t)key_hash(table->entries[entry].key) & mask;
        // Move an entry only if its probe would pass through the gap.
        if (((gap - home) & mask) < ((next - home) & mask))
        {
            slots[gap] = slots[next];
            gap = next;
        }
    }
    slots[gap] = 0;
}

static void erase_associative(Table *table, AtomValue key, AtomValue *out)
{
    size_t index;
    if (table->index)
    {
        size_t slot = slot_for(table, key);
        if (!table->index->slots[slot])
        {
            return;
        }
        index = table->index->slots[slot] - 1;
        close_slot(table, slot);
    }
    else
    {
        index = linear_entry(table, key);
        if (index == SIZE_MAX)
        {
            return;
        }
    }
    if (out)
    {
        *out = table->entries[index].value;
    }
    --table->used;
    if (table->index)
    {
        // Clear both payloads so that deleted keys and values cease to be GC roots.
        table->entries[index] = (Entry){ .key = value_unset() };
        if (++table->index->holes >= table->used)
        {
            table_ordered_entries(table);
        }
        return;
    }
    memmove(
        table->entries + index, table->entries + index + 1, (table->used - index) * sizeof(*table->entries));
    table->entries[table->used] = (Entry){ 0 };
}

AtomStatus table_append(AtomVM *vm, AtomValue value, AtomValue item)
{
    if (!dense(value))
    {
        return atom_error(vm, "expected an array or hybrid table");
    }
    Table *table = (Table *)value.as.object;
    if (table->length >= INT64_MAX)
    {
        return ATOM_NO_MEMORY;
    }
    if (table->length == table->capacity)
    {
        AtomValue *previous = table->items;
        bool embedded = previous == inline_storage(table);
        if (!mem_grow(
                (void **)&table->items, &table->capacity, table->length + 1, sizeof(*table->items), false))
        {
            return ATOM_NO_MEMORY;
        }
        // A conservative root can keep the replaced buffer and its old references alive under a heap budget.
        if (embedded || (previous && vm && vm->heap))
        {
            memset(previous, 0, table->length * sizeof(*previous));
        }
    }
    if (table->used)
    {
        erase_associative(table, atom_int((int64_t)table->length), NULL);
    }
    table->items[table->length++] = item;
    return ATOM_OK;
}

static AtomStatus store_associative(Table *table, AtomValue key, AtomValue item, AtomValue **inserted)
{
    size_t slot = 0;
    size_t found;
    if (table->index)
    {
        slot = slot_for(table, key);
        found = table->index->slots[slot] - 1;
    }
    else
    {
        found = linear_entry(table, key);
    }
    if (found != SIZE_MAX)
    {
        if (inserted)
        {
            *inserted = NULL;
        }
        else
        {
            table->entries[found].value = item;
        }
        return ATOM_OK;
    }
    if (table->used >= INT64_MAX)
    {
        return ATOM_NO_MEMORY;
    }
    size_t holes = table->index ? table->index->holes : 0;
    size_t end = table->used + holes;
    if (end == table->entry_capacity && holes && holes >= table->entry_capacity / 8)
    {
        table_ordered_entries(table);
        slot = slot_for(table, key);
        end = table->used;
    }
    if (end == table->entry_capacity)
    {
        bool was_embedded = table->entries == inline_storage(table);
        if (!mem_grow(
                (void **)&table->entries, &table->entry_capacity, end + 1, sizeof(*table->entries), false))
        {
            return ATOM_NO_MEMORY;
        }
        if (was_embedded)
        {
            memset(inline_storage(table), 0, TABLE_EMBEDDED_ENTRIES * sizeof(*table->entries));
        }
    }
    if (table->used >= TABLE_EMBEDDED_ENTRIES && table->used >= table->slot_capacity / 2)
    {
        size_t capacity = table->slot_capacity ? table->slot_capacity : 4;
        if (capacity > (SIZE_MAX - sizeof(TableIndex)) / 2 / sizeof(size_t))
        {
            return ATOM_NO_MEMORY;
        }
        capacity *= 2;
        TableIndex *index = mem_atomic(sizeof(*index) + capacity * sizeof(*index->slots));
        if (!index)
        {
            return ATOM_NO_MEMORY;
        }
        if (table->index && table->index->holes)
        {
            compact_entries(table, false);
            end = table->used;
        }
        index->holes = 0;
        table->index = index;
        table->slot_capacity = capacity;
        reindex(table);
        slot = slot_for(table, key);
    }
    Entry *entry = &table->entries[end];
    *entry = (Entry){ .key = key, .value = item };
    if (inserted)
    {
        *inserted = &entry->value;
    }
    ++table->used;
    if (table->index)
    {
        table->index->slots[slot] = end + 1;
    }
    return ATOM_OK;
}

AtomStatus table_store(AtomVM *vm, AtomValue value, AtomValue key, AtomValue item)
{
    Table *table = (Table *)value.as.object;
    size_t index;
    if (dense(value) && index_of(key, &index))
    {
        if (index < table->length)
        {
            table->items[index] = item;
            return ATOM_OK;
        }
        if (index == table->length && value.type == ATOM_TABLE)
        {
            return table_append(vm, value, item);
        }
    }
    if (value.type == ATOM_ARRAY)
    {
        return atom_error(vm, "array index is out of bounds");
    }
    if (key.type == ATOM_FLOAT && isnan(key.as.real))
    {
        return atom_error(vm, "NaN cannot be a dictionary key");
    }
    return store_associative(table, key, item, NULL);
}

AtomStatus table_insert_text(AtomValue dict, AtomValue key, AtomValue **out)
{
    return store_associative((Table *)dict.as.object, key, atom_null(), out);
}

AtomStatus table_delete(AtomVM *vm, AtomValue value, AtomValue key, AtomValue *out)
{
    Table *table = (Table *)value.as.object;
    size_t index;
    if (dense(value) && index_of(key, &index) && index < table->length)
    {
        *out = table->items[index];
        --table->length;
        memmove(
            table->items + index, table->items + index + 1, (table->length - index) * sizeof(*table->items));
        table->items[table->length] = atom_null();
        return ATOM_OK;
    }
    if (value.type == ATOM_ARRAY)
    {
        return atom_error(vm, "array index is out of bounds");
    }
    *out = atom_null();
    if (table->used)
    {
        erase_associative(table, key, out);
    }
    return ATOM_OK;
}

void table_clear(AtomValue value)
{
    Table *table = (Table *)value.as.object;
    if (table->items == inline_storage(table))
    {
        memset(inline_storage(table), 0, table->capacity * sizeof(*table->items));
    }
    *table = (Table){ 0 };
    if (value.type != ATOM_ARRAY)
    {
        memset(inline_storage(table), 0, TABLE_EMBEDDED_ENTRIES * sizeof(*table->entries));
        table->entries = inline_storage(table);
        table->entry_capacity = TABLE_EMBEDDED_ENTRIES;
    }
}

size_t table_count(AtomValue value)
{
    Table *table = (Table *)value.as.object;
    return table->length + table->used;
}

bool table_next(AtomValue value, size_t *index, AtomValue *key, AtomValue *item)
{
    Table *table = (Table *)value.as.object;
    if (*index < table->length)
    {
        *key = atom_int((int64_t)*index);
        *item = table->items[(*index)++];
        return true;
    }
    size_t entry = *index - table->length;
    if (entry >= table->used)
    {
        return false;
    }
    const Entry *entries = table_ordered_entries(table);
    ++*index;
    *key = entries[entry].key;
    *item = entries[entry].value;
    return true;
}
