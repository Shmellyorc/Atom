#ifndef ATOM_JIT_H
#define ATOM_JIT_H

#include "vm/frame.h"

AtomNativeEntry jit_entry(AtomVM *vm, const Prototype *prototype, bool backedge);
void jit_free(AtomVM *vm);

#endif
