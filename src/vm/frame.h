#ifndef ATOM_FRAME_H
#define ATOM_FRAME_H

#include "vm.h"
#include "bytecode/bytecode.h"
#include "packed/packed.h"

typedef struct
{
    uint32_t target;
    bool cleanup;
} FrameHandler;

struct Frame
{
    Frame *caller;
    const Function *function;
    AtomValue exports;
    AtomValue *regs;
    Cell *cells;
    Iterator *iterators;
    union
    {
        Packed *temporary_record;
        Table *temporary_array;
    };
    size_t pc, current;
    uint32_t coroutine_depth;
    FrameHandler local_handlers[8], *handlers;
    size_t handler_count, handler_capacity;
    AtomValue pending;
    Packed member_target;
    AtomNativeEntry native;
    bool jit;
    bool has_pending, done;
    AtomValue *binding_slots;
};

AtomStatus vm_execute_record(
    AtomVM *vm, AtomValue value, size_t argc, const AtomValue *args, AtomValue *out, Packed **cache);
AtomStatus vm_closure(Frame *frame, unsigned index, AtomValue *out);
AtomStatus vm_method(AtomVM *vm, AtomValue *callee, AtomValue key, AtomValue *receiver);
AtomStatus
vm_execute_bound(AtomVM *vm, const Function *function, size_t argc, const AtomValue *args, AtomValue *out);
AtomStatus vm_execute_method(AtomVM *vm, AtomValue target, size_t argc, const AtomValue *args, AtomValue *out);
AtomStatus vm_native_entry(AtomVM *vm, Frame *frame, AtomNativeEntry entry, bool jit, AtomValue *out);
AtomStatus vm_accept_error(AtomVM *vm, Frame *frame, AtomStatus status);
AtomStatus vm_save_exception(AtomVM *vm, AtomValue *out);
AtomStatus vm_restore_exception(AtomVM *vm, AtomValue value);
size_t vm_debug_binding_count(const Frame *frame);
AtomValue vm_debug_binding_value(const Frame *frame, size_t index);
AtomStatus vm_dispatch(AtomVM *vm, Frame *frame, AtomValue *out);
AtomStatus vm_run_frame(AtomVM *vm, Frame *frame, AtomValue *out);
Table *vm_reuse_array_pair(AtomVM *vm, const Frame *frame);
bool vm_scalar_leaf(AtomVM *vm, const Prototype *proto, unsigned argc, const AtomValue *args, AtomValue *out);
bool vm_array_pair_leaf(AtomVM *vm, Frame *caller, const AtomValue *callee, unsigned argc, AtomValue *out);
AtomStatus vm_spread(AtomVM *vm, AtomValue dest, AtomValue source);
AtomStatus vm_join(AtomVM *vm, AtomValue list, AtomValue *out);
AtomStatus vm_rest(AtomVM *vm, AtomValue source, size_t offset, AtomValue *out);
AtomStatus vm_field_access(AtomVM *vm, Frame *frame, Op op, unsigned a, unsigned b, unsigned c);
AtomStatus vm_record_update(AtomVM *vm, AtomValue base, const AtomValue *keys, Op op);
AtomStatus vm_record_batch(AtomVM *vm, Frame *frame, unsigned iterator, unsigned item, unsigned count);
void vm_sum_f64(AtomVM *vm, Iterator *iterator, AtomValue *sum, AtomValue *item);

#endif
