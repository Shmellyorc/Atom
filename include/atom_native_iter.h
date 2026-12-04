#ifndef ATOM_NATIVE_ITER_H
#define ATOM_NATIVE_ITER_H

#include "atom_native.h"
#include <string.h>

enum
{
    ATOM_ITER_GENERIC,
    ATOM_ITER_RANGE,
    ATOM_ITER_F64,
    ATOM_ITER_ARRAY
};
enum
{
    ATOM_F64_REPRESENTATION = 10
};

typedef struct AtomNativeIterator
{
    AtomValue iterable;
    size_t index;
    int64_t next, start, end;
    union
    {
        unsigned char *const *data;
        AtomValue *const *items;
    };
    const size_t *length, *generation;
    size_t offset, expected_generation;
    unsigned mode;
} AtomNativeIterator;

ATOM_API bool atom_native_interrupted(const AtomNativeFrame *frame);
ATOM_API unsigned char *atom_native_f64_span(const AtomValue *value, int64_t first, int64_t end);

static inline bool atom_iter_fast(const AtomNativeIterator *iterator)
{
    return iterator->mode == ATOM_ITER_RANGE || iterator->mode == ATOM_ITER_ARRAY ||
           (iterator->mode == ATOM_ITER_F64 &&
            (!iterator->generation || *iterator->generation == iterator->expected_generation));
}

static inline AtomValue atom_iter_key(uint64_t index)
{
    return index <= INT64_MAX ? (AtomValue){ .type = ATOM_INT, .as.integer = (int64_t)index }
                              : (AtomValue){ .type = ATOM_UINT, .as.unsigned_integer = index };
}

static inline bool atom_iter_advance(AtomNativeIterator *iterator, AtomValue *key, AtomValue *value)
{
    if (iterator->mode == ATOM_ITER_RANGE)
    {
        if (iterator->next < iterator->end)
        {
            if (key)
            {
                *key = atom_iter_key((uint64_t)iterator->next - (uint64_t)iterator->start);
            }
            *value = (AtomValue){ .type = ATOM_INT, .as.integer = iterator->next++ };
            return true;
        }
    }
    else if (iterator->index < *iterator->length)
    {
        size_t index = iterator->index++;
        if (key)
        {
            *key = atom_iter_key(index);
        }
        if (iterator->mode == ATOM_ITER_ARRAY)
        {
            *value = (*iterator->items)[index];
        }
        else
        {
            double number;
            memcpy(&number, *iterator->data + iterator->offset + index * sizeof(number), sizeof(number));
            *value =
                (AtomValue){ .type = ATOM_FLOAT, .representation = ATOM_F64_REPRESENTATION, .as.real = number };
        }
        return true;
    }
    if (key)
    {
        *key = (AtomValue){ 0 };
    }
    *value = (AtomValue){ 0 };
    return false;
}

#endif
