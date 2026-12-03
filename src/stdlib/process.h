#ifndef ATOM_PROCESS_H
#define ATOM_PROCESS_H

#include "file.h"

AtomStatus process_spawn(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out);
AtomStatus process_wait(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out);
AtomStatus process_close(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out);
AtomStatus process_kill(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out);
void process_dispose(AtomVM *vm);

#endif
