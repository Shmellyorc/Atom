#ifndef ATOM_AOT_EMIT_H
#define ATOM_AOT_EMIT_H

#include "bytecode/native_range.h"

typedef struct
{
    AtomWrite write;
    void *context;
    Buffer line;
    AtomStatus status;
    size_t encoded_bytes;
} Output;

void aot_flush(Output *output);

#define LINE(out, ...) \
    do \
    { \
        if ((out)->status == ATOM_OK) \
        { \
            if (!buf_format(&(out)->line, __VA_ARGS__)) \
            { \
                (out)->status = ATOM_NO_MEMORY; \
            } \
            aot_flush(out); \
        } \
    } while (0)

void aot_emit_range(Output *output, const Prototype *code, size_t pc, const NativeRangePlan *plan);

#endif
