#ifndef ATOM_NATIVE_FLOW_H
#define ATOM_NATIVE_FLOW_H

#include "bytecode.h"

enum
{
    NATIVE_RESUME = 1,
    NATIVE_BRANCH = 2,
    NATIVE_DICT_UPDATE_SPAN = 48
};

typedef struct
{
    AtomType register_types[UINT8_MAX + 1];
} NativeFlow;

typedef struct
{
    unsigned cell, reg;
    bool load, captured;
} NativeBinding;

typedef struct
{
    size_t key, end;
    unsigned item, scratch;
} NativeLiteralRead;

typedef struct
{
    size_t read;
    uint64_t stores;
} NativeDictUpdate;

// Native emitters provide their entry map. The interpreter may check an
// already-entered GET without changing the original targets of any branch.
static inline bool native_index_projection(
    const Prototype *function, const uint8_t *entries, size_t pc, unsigned *field_slot, unsigned *constant)
{
    if (function->length - pc <= 3 || (entries && (entries[pc + 1] || entries[pc + 2])))
    {
        return false;
    }
    Word index = function->code[pc], name = function->code[pc + 1], member = function->code[pc + 2];
    unsigned destination = a_of(index), field = a_of(name);
    if (op_of(index) != OP_GET || op_of(name) != OP_LOAD || op_of(member) != OP_MEMBER ||
        destination == field || a_of(member) != destination || b_of(member) != destination ||
        c_of(member) != field || function->constants[x_of(name)].type != ATOM_STRING)
    {
        return false;
    }
    *field_slot = field;
    *constant = x_of(name);
    return true;
}

static inline NativeBinding native_binding_operands(Word word)
{
    Op op = op_of(word);
    bool load = op == OP_LOCAL_GET || op == OP_UP_GET;
    return (NativeBinding){ .cell = load ? b_of(word) : a_of(word),
                            .reg = load ? a_of(word) : b_of(word),
                            .load = load,
                            .captured = op == OP_UP_GET || op == OP_UP_SET };
}

uint8_t *native_entry_points(const Prototype *code);
bool native_iterator_loop(const Prototype *code, size_t start, size_t *end);
bool native_literal_read(const Prototype *code, const uint8_t *entries, size_t pc, NativeLiteralRead *plan);
NativeDictUpdate native_dict_update(const Prototype *code, const uint8_t *entries);
void native_flow_step(NativeFlow *flow, const Prototype *code, Word instruction);

#endif
