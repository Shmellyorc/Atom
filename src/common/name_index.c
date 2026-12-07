#include "name_index.h"
#include <xxhash.h>

struct NameIndexEntry
{
    const char *from, *name;
    const void *value;
    uint64_t hash;
    unsigned kind;
};

static uint64_t hash_key(unsigned kind, const char *from, const char *name)
{
    uint64_t seed = from ? XXH64(from, strlen(from), kind) : kind;
    return XXH64(name, strlen(name), seed);
}

static size_t
find_slot(const NameIndex *index, unsigned kind, const char *from, const char *name, uint64_t hash)
{
    size_t mask = index->capacity - 1;
    size_t slot = (size_t)hash & mask;
    for (;;)
    {
        const NameIndexEntry *entry = &index->entries[slot];
        if (!entry->name || (entry->hash == hash && entry->kind == kind && !strcmp(entry->name, name) &&
                             (entry->from == from || (entry->from && from && !strcmp(entry->from, from)))))
        {
            return slot;
        }
        slot = (slot + 1) & mask;
    }
}

static void place(NameIndex *index, NameIndexEntry entry)
{
    size_t slot = find_slot(index, entry.kind, entry.from, entry.name, entry.hash);
    index->entries[slot] = entry;
}

const void *name_index_find(const NameIndex *index, unsigned kind, const char *from, const char *name)
{
    if (!index->capacity)
    {
        return NULL;
    }
    return index->entries[find_slot(index, kind, from, name, hash_key(kind, from, name))].value;
}

// Keep the first value for a key, matching the ordered package reader.
bool name_index_add(NameIndex *index, unsigned kind, const char *from, const char *name, const void *value)
{
    uint64_t hash = hash_key(kind, from, name);
    if (index->capacity && index->entries[find_slot(index, kind, from, name, hash)].name)
    {
        return true;
    }
    if (index->count == index->capacity / 2)
    {
        size_t old = index->capacity;
        if (old > SIZE_MAX / 2)
        {
            return false;
        }
        size_t capacity = old ? old * 2 : 16;
        NameIndexEntry *entries = mem_array(capacity, sizeof(*entries), false);
        if (!entries)
        {
            return false;
        }
        NameIndexEntry *previous = index->entries;
        index->entries = entries;
        index->capacity = capacity;
        for (size_t i = 0; i < old; ++i)
        {
            if (previous[i].name)
            {
                place(index, previous[i]);
            }
        }
        mem_free(previous);
    }
    place(index, (NameIndexEntry){ from, name, value, hash, kind });
    ++index->count;
    return true;
}

void name_index_remove(NameIndex *index, unsigned kind, const char *from, const char *name)
{
    if (!index->capacity)
    {
        return;
    }
    size_t slot = find_slot(index, kind, from, name, hash_key(kind, from, name));
    if (!index->entries[slot].name)
    {
        return;
    }
    index->entries[slot] = (NameIndexEntry){ 0 };
    --index->count;
    // Repair the probe sequence so remaining keys stay reachable after deletion.
    size_t mask = index->capacity - 1;
    for (slot = (slot + 1) & mask; index->entries[slot].name; slot = (slot + 1) & mask)
    {
        NameIndexEntry entry = index->entries[slot];
        index->entries[slot] = (NameIndexEntry){ 0 };
        place(index, entry);
    }
}

void name_index_free(NameIndex *index)
{
    mem_free(index->entries);
    *index = (NameIndex){ 0 };
}
