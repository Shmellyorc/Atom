#ifndef ATOM_EXTENSION_H
#define ATOM_EXTENSION_H

#include "atom.h"

#ifdef __cplusplus
extern "C" {
#endif

#define ATOM_EXTENSION_ABI 1

#if defined(_WIN32)
# define ATOM_EXTENSION_EXPORT __declspec(dllexport)
#elif defined(__GNUC__) || defined(__clang__)
# define ATOM_EXTENSION_EXPORT __attribute__((visibility("default")))
#else
# define ATOM_EXTENSION_EXPORT
#endif

typedef struct {
    unsigned version;
    AtomStatus (*error)(AtomVM *, const char *);
    AtomStatus (*string)(const char *, size_t, AtomValue *);
    bool (*string_bytes)(AtomValue, const char **, size_t *);
    AtomStatus (*array)(AtomValue *);
    AtomStatus (*dict)(AtomValue *);
    AtomStatus (*get)(AtomVM *, AtomValue, AtomValue, AtomValue *);
    AtomStatus (*set)(AtomVM *, AtomValue, AtomValue, AtomValue);
    AtomStatus (*append)(AtomVM *, AtomValue, AtomValue);
    AtomStatus (*call)(AtomVM *, AtomValue, size_t, const AtomValue *, AtomValue *);
} AtomExtensionAPI;

typedef struct {
    const AtomExtensionAPI *api;
    AtomVM *vm;
    void *context;
    AtomStatus (*function)(void *, const char *, AtomNative, void *);
    AtomStatus (*value)(void *, const char *, AtomValue);
} AtomExtension;

typedef AtomStatus (*AtomExtensionInit)(const AtomExtension *);
ATOM_EXTENSION_EXPORT AtomStatus atom_extension_v1(const AtomExtension *extension);

#ifdef __cplusplus
}
#endif
#endif
