#ifndef ATOM_VM_H
#define ATOM_VM_H

#include "runtime/runtime.h"
#include "atom_native.h"
#include "common/name_index.h"
#include <stdatomic.h>

typedef struct Frame Frame;
typedef struct Module Module;
typedef struct
{
    const String *name;
    AtomValue value;
} BuiltinCache;

typedef struct
{
    const struct Layout *record;
    const String *key;
    struct Layout *field;
    size_t offset;
} PackedFieldCache;

typedef struct
{
    const struct Layout *record;
    const AtomObject *keys[4];
    size_t left, right;
} PackedPairCache;

struct AtomVM
{
    AtomConfig config;
    HeapBudget *heap;
    AtomDiagnostic diagnostic;
    AtomValue builtins, interactive, interactive_constants;
    BuiltinCache builtin_cache[16];
    size_t member_offsets[64];
    PackedFieldCache packed_fields[8][2];
    PackedPairCache packed_pairs[8];
    Module *modules, *file_module_list;
    NameIndex file_modules;
    void *ffi_identity;
    struct FfiCallCache *ffi_calls;
    struct Jit *jit;
    AtomProfile profile;
    Frame *frame;
    struct NetLoop *network;
    struct Process *processes;
    struct Worker *workers;
    void (*dispose_network)(AtomVM *vm);
    void (*dispose_processes)(AtomVM *vm);
    void (*dispose_workers)(AtomVM *vm);
    void (*dispose_ffi)(AtomVM *vm);
    AtomStatus (*read_socket)(AtomVM *, size_t, const AtomValue *, AtomValue *);
    AtomStatus (*write_socket)(AtomVM *, size_t, const AtomValue *, AtomValue *);
    struct Coroutine *coroutine;
    void *identity;
    uint32_t coroutine_base, yield_barrier;
    const ProgramData *native_program;
    const AtomNativeEntry *native_entries;
    const AtomNativeModule *native_modules;
    size_t native_module_count;
    NameIndex native_module_index;
    atomic_bool interrupted;
    uint64_t remaining;
    uintptr_t stack_limit;
    uint32_t depth, active;
    AtomValue raised;
    bool has_raised;
    AtomStatus (*ffi_record_call)(
        AtomVM *, AtomNative, void *, size_t, const AtomValue *, AtomValue *, Packed **);
    bool (*debug_step)(void *context, Frame *frame);
    void (*debug_error)(void *context, Frame *frame, const AtomDiagnostic *diagnostic);
    void *debug_context;
    Frame *debug_exception_frames;
    bool debug_exception_reported;
};

static inline void *vm_identity(AtomVM *vm)
{
    if (!vm->identity)
    {
        vm->identity = mem_atomic(1);
    }
    return vm->identity;
}

AtomStatus vm_fail(AtomVM *vm, AtomStatus status, const char *filename, Location loc, const char *format, ...);
AtomStatus vm_raise(AtomVM *vm, AtomValue value);
void vm_clear(AtomVM *vm);
void vm_begin(AtomVM *vm);
void vm_end(AtomVM *vm, AtomStatus status);
AtomStatus vm_execute(AtomVM *vm, AtomValue function, size_t argc, const AtomValue *args, AtomValue *result);
AtomStatus vm_program(AtomVM *vm, const ProgramData *data, AtomValue exports, AtomValue *out);
AtomStatus vm_import(AtomVM *vm, const char *importer, AtomValue name, bool file, AtomValue *out);
AtomStatus vm_register_core(AtomVM *vm);
AtomStatus vm_register_stdlib(AtomVM *vm);
AtomStatus vm_native(AtomNative callback, void *context, AtomValue *out);
AtomStatus vm_member(AtomVM *vm, AtomValue receiver, AtomValue member, AtomValue *out);
void vm_trace(AtomVM *vm);

#endif
