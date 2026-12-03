#ifndef ATOM_JIT_EMIT_H
#define ATOM_JIT_EMIT_H

#include "jit.h"
#include <mir-gen.h>

AtomNativeEntry jit_compile(MIR_context_t context, uint64_t serial, const Prototype *code, const AtomValue *sample);

#endif
