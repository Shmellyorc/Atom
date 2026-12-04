#ifndef ATOM_NATIVE_FLOW_H
#define ATOM_NATIVE_FLOW_H

#include "bytecode.h"

enum
{
    NATIVE_RESUME = 1,
    NATIVE_BRANCH = 2
};

typedef struct
{
    AtomType register_types[UINT8_MAX + 1];
} NativeFlow;

uint8_t *native_entry_points(const Prototype *code);
bool native_iterator_loop(const Prototype *code, size_t start, size_t *end);
void native_flow_step(NativeFlow *flow, const Prototype *code, Word instruction);

#endif
