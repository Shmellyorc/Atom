#ifndef ATOM_NAME_INDEX_H
#define ATOM_NAME_INDEX_H

#include "common.h"

typedef struct NameIndexEntry NameIndexEntry;
typedef struct
{
    NameIndexEntry *entries;
    size_t count, capacity;
} NameIndex;

const void *name_index_find(const NameIndex *index, unsigned kind, const char *from, const char *name);
bool name_index_add(NameIndex *index, unsigned kind, const char *from, const char *name, const void *value);
void name_index_remove(NameIndex *index, unsigned kind, const char *from, const char *name);
void name_index_free(NameIndex *index);

#endif
