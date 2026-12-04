#ifndef ATOM_NATIVE_RANGE_H
#define ATOM_NATIVE_RANGE_H

#include "bytecode.h"

/* A straight-line range body may be replayed from its last completed iteration. */
enum
{
    NATIVE_RANGE_BODY = 24,
    NATIVE_RANGE_SLOTS = 12
};

typedef struct
{
    unsigned index;
    AtomType entry, type;
    bool written;
} NativeRangeSlot;

typedef struct
{
    NativeRangeSlot slots[NATIVE_RANGE_SLOTS];
    AtomType result[NATIVE_RANGE_BODY];
    Word head, store;
    unsigned count, packed;
    size_t first, length;
} NativeRangePlan;

bool native_range_plan(const Prototype *code, size_t start, const AtomValue *sample, NativeRangePlan *plan);

#endif
