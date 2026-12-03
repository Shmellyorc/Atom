#ifndef ATOM_FILE_H
#define ATOM_FILE_H

#include "modules.h"
#include <uv.h>

typedef struct {
    uv_file handle;
    int64_t position;
    void *owner;
    bool open, readable, writable, binary, append;
} File;

const char *file_text(AtomValue value, char scratch[5]);
AtomStatus file_error(AtomVM *vm, const char *operation, int error);
AtomStatus file_stat(AtomVM *vm, File *file, uv_stat_t *out);
AtomStatus core_read_file(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out);
AtomStatus core_write_file(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out);
AtomStatus fs_paths(AtomVM *vm, AtomValue module);

#endif
