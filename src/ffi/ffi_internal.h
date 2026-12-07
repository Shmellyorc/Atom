#ifndef ATOM_FFI_INTERNAL_H
#define ATOM_FFI_INTERNAL_H

#include "packed/packed.h"
#include "stdlib/modules.h"
#include <ffi.h>

enum
{
    INLINE_FFI_ARGS = 16,
    INLINE_FFI_STACK = 512
};

typedef struct
{
    void *handle;
    AtomValue members;
    unsigned calls;
} Library;

typedef struct NativeCallback NativeCallback;

typedef struct
{
    void *address;
    AtomValue owner;
    PackedStorage *storage;
    AtomNativeFree deallocate;
    void *allocation_context;
    bool owns;
    unsigned calls;
    NativeCallback *callback;
} Pointer;

typedef struct
{
    Descriptor kind;
    Layout *layout;
    ffi_type *abi;
} NativeType;

typedef struct
{
    ffi_cif cif;
    Library *library;
    void (*address)(void);
    NativeType result;
    size_t stack_bytes;
    bool flat_record_result;
    NativeType args[];
} NativeBinding;

typedef struct ForeignCall
{
    AtomVM *vm;
    AtomStatus status;
} ForeignCall;

extern _Thread_local ForeignCall *ffi_active_call;
AtomStatus ffi_open_library(AtomVM *vm, const char *path, void **out);
AtomStatus ffi_find_symbol(AtomVM *vm, void *handle, const char *name, void **out);
AtomStatus ffi_close_library(AtomVM *vm, void *handle);
void ffi_forget_library(AtomVM *vm, const Library *library);
AtomStatus native_callback(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out);
bool native_callback_in_use(const NativeCallback *callback);
void native_callback_release(NativeCallback *callback);
AtomStatus ffi_module(AtomVM *vm);
AtomStatus native_extension_init(AtomVM *vm, Library *library, void *address);
AtomStatus native_type(AtomVM *vm, AtomValue spec, bool result, NativeType *out);
bool ffi_stack_bytes(const ffi_cif *cif, size_t *out);
AtomStatus ffi_record_call(AtomVM *vm,
                           AtomNative native,
                           void *ctx,
                           size_t argc,
                           const AtomValue *argv,
                           AtomValue *out,
                           Packed **cache);
AtomStatus native_call(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out);
AtomStatus native_call_large(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out);
AtomStatus native_pointer(void *address, AtomValue owner, bool owns, PackedStorage *storage, AtomValue *out);
AtomStatus native_pointer_address(AtomVM *vm, AtomValue input, void **address);
AtomStatus native_library_member(AtomVM *vm, AtomValue library, AtomValue key, AtomValue *out);
AtomStatus pointer_alloc(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out);
AtomStatus pointer_free(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out);
AtomStatus pointer_address(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out);

#endif
