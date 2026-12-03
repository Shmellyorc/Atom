#ifndef ATOM_WORKER_H
#define ATOM_WORKER_H

#include "vm/vm.h"
#include <uv.h>

typedef struct {
    AtomVM *source, *destination;
    AtomValue values, cells;
} Transfer;

AtomStatus transfer_begin(AtomVM *source, AtomVM *destination, Transfer *transfer);
AtomStatus transfer_value(AtomVM *vm, Transfer *transfer, AtomValue value, AtomValue *out);
bool vm_transfer_module(AtomVM *from, AtomVM *to, AtomValue value, bool *script, AtomValue *out);
AtomStatus worker_spawn(AtomVM *vm, AtomValue function, size_t argc, const AtomValue *args, AtomValue *out);
AtomStatus worker_spawn_builtin(AtomVM *vm, const char *name, size_t argc, const AtomValue *args, AtomValue *out);
AtomStatus worker_wait(AtomVM *vm, AtomValue task, uint64_t duration, AtomValue *out);
AtomStatus worker_status(AtomVM *vm, AtomValue task, AtomValue *out);
AtomStatus worker_cancel(AtomVM *vm, AtomValue task, AtomValue *out);
AtomStatus worker_output(AtomVM *vm, AtomValue task, AtomValue *out);
void worker_drain(AtomVM *vm, AtomValue task);
void worker_dispose(AtomVM *vm);
AtomStatus worker_timer(AtomVM *vm, uint64_t duration, AtomValue *out);
AtomStatus channel_create(AtomVM *vm, size_t capacity, AtomValue *out);
AtomStatus channel_send(AtomVM *vm, AtomValue channel, AtomValue item, uint64_t duration);
AtomStatus channel_receive(AtomVM *vm, AtomValue channel, uint64_t duration, AtomValue *out, bool *open);
AtomStatus channel_close(AtomVM *vm, AtomValue channel, AtomValue *out);
AtomStatus task_duration(AtomVM *vm, AtomValue value, uint64_t *out);
AtomStatus task_pause(AtomVM *vm, uv_mutex_t *mutex, uv_cond_t *condition, uint64_t start, uint64_t duration);

#endif
