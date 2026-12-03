#ifndef ATOM_STDLIB_BYTES_H
#define ATOM_STDLIB_BYTES_H

#include "modules.h"

typedef struct {
    const unsigned char *data;
    size_t length;
    char scratch[4];
} ByteSpan;

AtomStatus bytes_read(AtomVM *vm, AtomValue value, ByteSpan *out);
AtomStatus bytes_allocate(AtomVM *vm, size_t length, AtomValue *value, unsigned char **out);
AtomStatus bytes_copy(AtomVM *vm, const void *data, size_t length, AtomValue *out);
bool option(AtomValue options, const char *name, AtomValue *out);

#endif
