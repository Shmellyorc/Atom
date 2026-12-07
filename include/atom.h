#ifndef ATOM_H
#define ATOM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C"
{
#endif

#if defined(_WIN32) && defined(ATOM_SHARED)
#if defined(ATOM_EXPORTS)
#define ATOM_API __declspec(dllexport)
#else
#define ATOM_API __declspec(dllimport)
#endif
#elif defined(ATOM_EXPORTS) && (defined(__GNUC__) || defined(__clang__))
#define ATOM_API __attribute__((visibility("default")))
#else
#define ATOM_API
#endif

#define ATOM_VERSION "0.3.1"

typedef struct AtomVM AtomVM;
typedef struct AtomProgram AtomProgram;
typedef struct AtomRoot AtomRoot;
typedef struct AtomObject AtomObject;

typedef enum
{
    ATOM_NULL,
    ATOM_BOOL,
    ATOM_INT,
    ATOM_UINT,
    ATOM_FLOAT,
    ATOM_CHAR,
    ATOM_STRING,
    ATOM_ARRAY,
    ATOM_DICT,
    ATOM_TABLE,
    ATOM_RANGE,
    ATOM_FUNCTION,
    ATOM_TYPE,
    ATOM_PACKED,
    ATOM_MODULE,
    ATOM_POINTER,
    ATOM_LIBRARY,
    ATOM_FILE,
    ATOM_COROUTINE,
    ATOM_TASK,
    ATOM_CHANNEL,
    ATOM_SOCKET,
    ATOM_PROCESS,
    ATOM_DATABASE,
    ATOM_LAYOUT
} AtomType;

typedef struct
{
    AtomType type;
    uint8_t representation;
    union
    {
        bool boolean;
        int64_t integer;
        uint64_t unsigned_integer;
        double real;
        uint32_t character;
        AtomObject *object;
    } as;
} AtomValue;

typedef enum
{
    ATOM_OK,
    ATOM_SYNTAX_ERROR,
    ATOM_COMPILE_ERROR,
    ATOM_BYTECODE_ERROR,
    ATOM_RUNTIME_ERROR,
    ATOM_INTERRUPTED,
    ATOM_LIMIT,
    ATOM_NO_MEMORY,
    ATOM_IO_ERROR
} AtomStatus;

typedef struct
{
    AtomStatus status;
    const char *filename;
    uint32_t line;
    uint32_t column;
    const char *message;
    const char *trace;
} AtomDiagnostic;

typedef struct
{
    uint64_t instructions, native_entries, jit_compilations;
    uint64_t jit_entries, aot_entries, native_instructions, runtime_steps;
    bool enabled;
} AtomProfile;

typedef bool (*AtomWrite)(void *context, const char *bytes, size_t length);
typedef AtomStatus (*AtomNative)(
    AtomVM *, void *context, size_t argc, const AtomValue *argv, AtomValue *result);

typedef struct
{
    const char *filename;
    const char *source;
    size_t length;
} AtomSource;

typedef bool (*AtomLoadModule)(void *context, const char *importer, const char *name, AtomSource *source);
typedef void (*AtomReleaseModule)(void *context, const AtomSource *source);
typedef bool (*AtomLoadResource)(void *context, const char *name, const void **bytes, size_t *length);
typedef void *(*AtomNativeAlloc)(void *context, size_t bytes);
typedef void (*AtomNativeFree)(void *context, void *address);

typedef struct
{
    AtomWrite write;
    void *write_context;
    AtomLoadModule load_module;
    AtomReleaseModule release_module;
    void *module_context;
    uint64_t instruction_limit;
    uint32_t call_limit;
    bool core_only;
    bool allow_ffi;
    bool allow_files;
    bool jit;
    bool allow_process;
    bool allow_network;
    size_t argc;
    const char *const *argv;
    AtomLoadResource load_resource;
    void *resource_context;
    bool share_loaders_with_workers;
    const char *const *modules;
    size_t module_count;
    AtomNativeAlloc allocate_native;
    AtomNativeFree free_native;
    void *native_memory_context;
    size_t heap_limit;
} AtomConfig;

ATOM_API AtomVM *atom_vm_new(const AtomConfig *config);
ATOM_API void atom_vm_free(AtomVM *vm);
ATOM_API const AtomDiagnostic *atom_diagnostic(const AtomVM *vm);
ATOM_API AtomStatus atom_error(AtomVM *vm, const char *message);
ATOM_API void atom_interrupt(AtomVM *vm);
ATOM_API void atom_collect(AtomVM *vm);
ATOM_API void atom_set_heap_limit(size_t bytes);
ATOM_API size_t atom_vm_heap_bytes(const AtomVM *vm);
ATOM_API void atom_profile_enable(AtomVM *vm, bool enabled);
ATOM_API bool atom_profile_read(const AtomVM *vm, AtomProfile *profile);
/* Attach each host-created thread before using Atom on it, including the first such caller. */
ATOM_API bool atom_thread_attach(void);
/* Release that thread's Atom resources before detaching. */
ATOM_API void atom_thread_detach(void);
ATOM_API AtomStatus atom_packed_bytes(AtomVM *vm, AtomValue packed, void **bytes, size_t *length);

ATOM_API AtomStatus atom_compile(AtomVM *vm, const AtomSource *source, AtomProgram **program);
ATOM_API AtomStatus atom_decode(AtomVM *vm, const void *bytes, size_t length, AtomProgram **program);
ATOM_API void atom_program_free(AtomProgram *program);
ATOM_API AtomStatus atom_encode(const AtomProgram *program, AtomWrite write, void *context);
ATOM_API AtomStatus atom_disassemble(const AtomProgram *program, AtomWrite write, void *context);
ATOM_API AtomStatus atom_run(AtomVM *vm, const AtomProgram *program, AtomValue *result);
ATOM_API AtomStatus atom_eval(AtomVM *vm, const AtomSource *source, AtomValue *result);
ATOM_API AtomStatus atom_eval_interactive(AtomVM *vm, const AtomSource *source, AtomValue *result);
ATOM_API AtomStatus atom_format_source(AtomVM *vm, const AtomSource *source, AtomWrite write, void *context);
ATOM_API bool atom_source_continues(AtomVM *vm, const AtomSource *source);
ATOM_API AtomStatus atom_write_value(AtomValue value, AtomWrite write, void *context);
ATOM_API AtomStatus
atom_call(AtomVM *vm, AtomValue function, size_t argc, const AtomValue *argv, AtomValue *result);

ATOM_API AtomValue atom_null(void);
ATOM_API AtomValue atom_bool(bool value);
ATOM_API AtomValue atom_int(int64_t value);
ATOM_API AtomValue atom_uint(uint64_t value);
ATOM_API AtomValue atom_float(double value);
ATOM_API AtomStatus atom_char(uint32_t scalar, AtomValue *result);
ATOM_API AtomStatus atom_string(const char *bytes, size_t length, AtomValue *result);
ATOM_API bool atom_string_bytes(AtomValue value, const char **bytes, size_t *length);
ATOM_API AtomStatus atom_array(AtomValue *result);
ATOM_API AtomStatus atom_dict(AtomValue *result);
ATOM_API AtomStatus atom_get(AtomVM *vm, AtomValue collection, AtomValue key, AtomValue *result);
ATOM_API AtomStatus atom_set(AtomVM *vm, AtomValue collection, AtomValue key, AtomValue value);
ATOM_API AtomStatus atom_append(AtomVM *vm, AtomValue collection, AtomValue value);
ATOM_API AtomStatus atom_register(AtomVM *vm, const char *name, AtomNative call, void *context);
ATOM_API AtomStatus atom_register_module(AtomVM *vm, const char *name, AtomValue exports);
ATOM_API AtomStatus atom_module_get(AtomVM *vm, AtomValue module, const char *name, AtomValue *result);

ATOM_API AtomRoot *atom_root_new(AtomValue value);
ATOM_API AtomValue atom_root_get(const AtomRoot *root);
ATOM_API void atom_root_set(AtomRoot *root, AtomValue value);
ATOM_API void atom_root_free(AtomRoot *root);

#ifdef __cplusplus
}
#endif
#endif
