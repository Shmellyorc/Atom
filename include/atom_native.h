#ifndef ATOM_NATIVE_H
#define ATOM_NATIVE_H

#include "atom.h"

#ifdef __cplusplus
extern "C"
{
#endif

#define ATOM_NATIVE_ABI 7
#define ATOM_NATIVE_UNSET 127

typedef struct
{
    unsigned char *left, *right;
} AtomNativeRecordPair;

typedef struct AtomNativeFrame
{
    AtomVM *vm;
    struct Frame *frame;
    AtomValue *result;
    struct AtomNativeIterator **iterators;
    AtomNativeRecordPair record;
    bool accounting;
} AtomNativeFrame;
typedef int (*AtomNativeEntry)(AtomNativeFrame *);

typedef struct
{
    AtomValue value;
} AtomNativeCell;

typedef struct
{
    AtomValue *registers;
    const AtomValue *constants;
} AtomNativeEntryValues;

typedef struct
{
    AtomNativeCell *locals;
    AtomNativeCell *const *captures;
} AtomNativeBindings;

/* Returns the current bytecode position. Bindings are optional. The pointers are valid for this entry. */
ATOM_API int
atom_native_entry_state(AtomNativeFrame *frame, AtomNativeEntryValues *values, AtomNativeBindings *bindings);
ATOM_API int atom_native_step(AtomNativeFrame *frame, unsigned pc);
/* Generated entry for a wide prototype, which runs to return or suspension in the VM. */
ATOM_API int atom_native_interpret(AtomNativeFrame *frame);
ATOM_API int atom_native_call(AtomNativeFrame *frame, unsigned pc);
/* For a call site whose instruction plan rules out reuse of a native record result. */
ATOM_API int atom_native_call_plain(AtomNativeFrame *frame, unsigned pc);
/* For an ordinary call with decoded operands and no native record reuse. */
ATOM_API int atom_native_call_fixed(
    AtomNativeFrame *frame, unsigned pc, AtomValue *destination, AtomValue *callee, unsigned argc);
ATOM_API int atom_native_call_scalar(
    AtomNativeFrame *frame, unsigned pc, AtomValue *destination, AtomValue *callee, unsigned argc);
ATOM_API int atom_native_access(AtomNativeFrame *frame, unsigned pc);
ATOM_API int atom_native_index_read(AtomNativeFrame *frame,
                                    unsigned pc,
                                    AtomValue *destination,
                                    const AtomValue *receiver,
                                    const AtomValue *key);
/* Zero selects the original instructions; any other result is the native resume position or status. */
ATOM_API int atom_native_index_project(AtomNativeFrame *frame,
                                       unsigned pc,
                                       AtomValue *destination,
                                       const AtomValue *receiver,
                                       const AtomValue *index,
                                       AtomValue *field_slot,
                                       AtomValue field);
ATOM_API int atom_native_dict_access(AtomNativeFrame *frame, unsigned pc, size_t *ordinal);
ATOM_API int atom_native_member_ordinal(AtomNativeFrame *frame, unsigned pc, size_t *ordinal);
ATOM_API int atom_native_iterate(AtomNativeFrame *frame, unsigned pc);
ATOM_API int atom_native_binding(AtomNativeFrame *frame, unsigned pc);
ATOM_API int atom_native_return(AtomNativeFrame *frame, unsigned pc, AtomValue value);
ATOM_API int atom_native_tick(AtomNativeFrame *frame, unsigned pc);
ATOM_API int atom_native_pc(AtomNativeFrame *frame);
ATOM_API AtomValue *atom_native_registers(AtomNativeFrame *frame);
ATOM_API const AtomValue *atom_native_constants(AtomNativeFrame *frame);
ATOM_API int atom_native_record_pair(AtomNativeFrame *frame, unsigned receiver, unsigned fields);
ATOM_API bool atom_native_unmetered(const AtomNativeFrame *frame);

static inline int atom_native_account(AtomNativeFrame *frame, unsigned pc, bool poll)
{
    return poll || frame->accounting ? atom_native_tick(frame, pc) : 0;
}

ATOM_API AtomStatus atom_run_native(AtomVM *vm,
                                    const AtomProgram *program,
                                    unsigned abi,
                                    size_t count,
                                    const AtomNativeEntry *functions,
                                    AtomValue *out);
typedef struct
{
    const char *name;
    const void *bytecode;
    size_t bytecode_size;
    const AtomNativeEntry *functions;
    size_t function_count;
} AtomNativeModule;
ATOM_API bool atom_set_native_modules(AtomVM *vm, unsigned abi, const AtomNativeModule *modules, size_t count);
#ifdef _WIN32
ATOM_API int atom_windows_main(int (*entry)(int, char **));
#endif
ATOM_API bool atom_file_read(const char *path, char **data, size_t *length);
ATOM_API char *atom_file_canonical(const char *path);
ATOM_API bool atom_file_module_load(void *context, const char *importer, const char *name, AtomSource *source);
ATOM_API void atom_file_module_release(void *context, const AtomSource *source);
typedef struct
{
    size_t count;
    const char *const *directories;
} AtomModulePaths;
ATOM_API bool atom_path_module_load(void *context, const char *importer, const char *name, AtomSource *source);
typedef bool (*AtomImportVisitor)(void *context, const char *importer, const char *name);
ATOM_API bool atom_visit_file_imports(const AtomProgram *program, AtomImportVisitor visitor, void *context);

typedef struct
{
    const void *entry;
    size_t entry_length;
    const unsigned char *records, *end;
} AtomPackage;

enum
{
    ATOM_PACKAGE_EDGE = 1,
    ATOM_PACKAGE_MODULE,
    ATOM_PACKAGE_RESOURCE
};
#define ATOM_PACKAGE_MAGIC "ATOMPKG\1"
ATOM_API bool atom_package_open(AtomPackage *package, const void *data, size_t size);
ATOM_API void atom_package_config(AtomPackage *package, AtomConfig *config);
typedef struct
{
    const void *data;
    size_t size;
    AtomProgram *const *modules;
    size_t module_count;
    bool prune_modules;
} AtomNativePackage;
typedef AtomStatus (*AtomNativeModuleInit)(AtomVM *vm);
enum
{
    ATOM_MODULE_RESOURCES = 1,
    ATOM_MODULE_FILES,
    ATOM_MODULE_NETWORK,
    ATOM_MODULE_FFI
};
ATOM_API AtomStatus atom_native_register_module(AtomVM *vm,
                                                const char *name,
                                                AtomNativeModuleInit initialize,
                                                unsigned permission);
ATOM_API AtomStatus atom_emit_packaged_c(const AtomProgram *program,
                                         const AtomNativePackage *package,
                                         AtomWrite write,
                                         void *context);
ATOM_API AtomStatus atom_emit_c(const AtomProgram *program, AtomWrite write, void *context);

static inline int64_t atom_signed_bits(uint64_t bits)
{
    return bits <= INT64_MAX ? (int64_t)bits : -1 - (int64_t)(UINT64_MAX - bits);
}

static inline int64_t atom_shift_right_i64(int64_t value, unsigned shift)
{
    uint64_t sign = value < 0 ? UINT64_MAX : 0;
    return atom_signed_bits((((uint64_t)value ^ sign) >> shift) ^ sign);
}

static inline bool atom_add_i64(int64_t a, int64_t b, int64_t *result)
{
#if defined(__GNUC__) || defined(__clang__)
    return !__builtin_add_overflow(a, b, result);
#else
    if ((b > 0 && a > INT64_MAX - b) || (b < 0 && a < INT64_MIN - b))
    {
        return false;
    }
    *result = a + b;
    return true;
#endif
}

static inline bool atom_sub_i64(int64_t a, int64_t b, int64_t *result)
{
#if defined(__GNUC__) || defined(__clang__)
    return !__builtin_sub_overflow(a, b, result);
#else
    if ((b < 0 && a > INT64_MAX + b) || (b > 0 && a < INT64_MIN + b))
    {
        return false;
    }
    *result = a - b;
    return true;
#endif
}

static inline bool atom_mul_i64(int64_t a, int64_t b, int64_t *result)
{
#if defined(__GNUC__) || defined(__clang__)
    return !__builtin_mul_overflow(a, b, result);
#else
    uint64_t left = a < 0 ? 0 - (uint64_t)a : (uint64_t)a;
    uint64_t right = b < 0 ? 0 - (uint64_t)b : (uint64_t)b;
    bool negative = (a < 0) != (b < 0);
    uint64_t limit = (uint64_t)INT64_MAX + negative;
    if (right && left > limit / right)
    {
        return false;
    }
    uint64_t magnitude = left * right;
    *result = magnitude > INT64_MAX ? INT64_MIN : negative ? -(int64_t)magnitude : (int64_t)magnitude;
    return true;
#endif
}

static inline bool atom_mod_i64(int64_t a, int64_t b, int64_t *result)
{
    if (b == 0)
    {
        return false;
    }
    *result = b == -1 ? 0 : a % b;
    return true;
}

#ifdef __cplusplus
}
#endif
#endif
