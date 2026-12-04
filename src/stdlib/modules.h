#ifndef ATOM_MODULES_H
#define ATOM_MODULES_H

#include "vm/vm.h"

typedef struct
{
    const char *name;
    AtomNative function;
    void *context;
} NativeEntry;

AtomStatus module_functions(AtomVM *vm, AtomValue module, const NativeEntry *entries, size_t count);
const char *atom_platform(void);
const char *atom_architecture(void);
AtomStatus module_text(AtomVM *vm, AtomValue module, const char *name, const char *text);
AtomStatus module_value(AtomVM *vm, AtomValue module, const char *name, AtomValue value);
AtomStatus binary_encodings(AtomVM *vm, AtomValue module);
#define ATOM_MODULE(name, permission) AtomStatus name##_module(AtomVM *vm);
#include "catalog.h"
#undef ATOM_MODULE

#endif
