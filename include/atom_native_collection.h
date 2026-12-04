#ifndef ATOM_NATIVE_COLLECTION_H
#define ATOM_NATIVE_COLLECTION_H

#include "atom_native.h"

/* Shared storage layout for the runtime and matching generated C. */
typedef struct AtomNativeTable
{
    AtomValue *items;
    size_t length, capacity;
    struct AtomNativeEntryPair *entries;
    size_t used, entry_capacity;
    struct TableIndex *index;
    size_t slot_capacity;
} AtomNativeTable;

static inline AtomValue *atom_native_dense_slot(AtomValue value, AtomValue key)
{
    if ((value.type == ATOM_ARRAY || value.type == ATOM_TABLE) && key.type == ATOM_INT)
    {
        AtomNativeTable *table = (AtomNativeTable *)value.as.object;
        uint64_t index = (uint64_t)key.as.integer;
        if (index < table->length)
        {
            return &table->items[index];
        }
    }
    return NULL;
}

#endif
