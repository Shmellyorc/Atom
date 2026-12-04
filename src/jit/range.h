#ifndef ATOM_JIT_RANGE_H
#define ATOM_JIT_RANGE_H

#include "jit.h"
#include <mir.h>

MIR_label_t jit_emit_range(MIR_context_t context,
                           MIR_item_t function,
                           const Prototype *code,
                           size_t start,
                           const AtomValue *sample,
                           MIR_reg_t argument,
                           MIR_reg_t active,
                           MIR_reg_t registers,
                           MIR_item_t span_proto,
                           MIR_item_t span);

#endif
