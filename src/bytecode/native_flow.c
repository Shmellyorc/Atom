#include "native_flow.h"

uint8_t *native_entry_points(const Prototype *code)
{
    uint8_t *entries = mem_atomic(code->length);
    if (!entries)
    {
        return NULL;
    }
    memset(entries, 0, code->length);
    entries[0] = NATIVE_RESUME;
    for (size_t pc = 0; pc < code->length; ++pc)
    {
        Word instruction = code->code[pc];
        Op op = op_of(instruction);
        if (op == OP_CALL || op == OP_CALL_LIST || op == OP_CALL_METHOD || op == OP_YIELD)
        {
            if (pc + 1 < code->length)
            {
                entries[pc + 1] |= NATIVE_RESUME;
            }
        }
        else if (op == OP_TRY)
        {
            entries[x_of(instruction)] |= NATIVE_RESUME;
        }
        else if (op >= OP_JUMP && op <= OP_JSET)
        {
            entries[x_of(instruction)] |= NATIVE_BRANCH;
        }
    }
    return entries;
}

bool native_iterator_loop(const Prototype *code, size_t start, size_t *end)
{
    if (start + 3 >= code->length)
    {
        return false;
    }
    Word next = code->code[start], test = code->code[start + 1];
    if ((op_of(next) != OP_NEXT && op_of(next) != OP_NEXT_VALUE) || op_of(test) != OP_JFALSE ||
        a_of(next) != a_of(test))
    {
        return false;
    }
    size_t exit = x_of(test);
    if (exit <= start + 3 || exit >= code->length)
    {
        return false;
    }
    Word backedge = code->code[exit - 1];
    if (op_of(backedge) != OP_JUMP || x_of(backedge) != start)
    {
        return false;
    }
    *end = exit;
    return true;
}

bool native_literal_read(const Prototype *code, const uint8_t *entries, size_t pc, NativeLiteralRead *plan)
{
    Word start = code->code[pc];
    unsigned array = a_of(start), count = x_of(start);
    // Keep the fast path small and keep each original instruction on the managed path.
    if (op_of(start) != OP_ARRAY_RESERVE || !count || count > 4 || code->length - pc <= count * 2 + 3)
    {
        return false;
    }
    size_t key = pc + count * 2 + 1;
    unsigned scratch = a_of(code->code[pc + 1]);
    Word access = code->code[key + 1], index = code->code[key];
    if (scratch == array || op_of(index) != OP_LOAD || a_of(index) != scratch || op_of(access) != OP_GET ||
        a_of(access) != array || b_of(access) != array || c_of(access) != scratch)
    {
        return false;
    }
    AtomValue value = code->constants[x_of(index)];
    if (value.type != ATOM_INT || (uint64_t)value.as.integer >= count)
    {
        return false;
    }
    for (size_t pos = pc + 1; pos <= key + 1; ++pos)
    {
        if (entries[pos])
        {
            return false;
        }
    }
    for (size_t pos = pc + 1; pos < key; pos += 2)
    {
        Word init = code->code[pos], append = code->code[pos + 1];
        if (a_of(init) != scratch || op_of(append) != OP_APPEND || a_of(append) != array ||
            b_of(append) != scratch)
        {
            return false;
        }
        if (op_of(init) == OP_LOAD)
        {
            continue;
        }
        if (op_of(init) != OP_READ || b_of(init) == scratch || b_of(init) == array)
        {
            return false;
        }
    }
    *plan = (NativeLiteralRead){
        .key = key, .end = key + 1, .item = (unsigned)value.as.integer, .scratch = scratch
    };
    return true;
}

void native_flow_step(NativeFlow *flow, const Prototype *code, Word instruction)
{
    AtomType *registers = flow->register_types;
    AtomType type = ATOM_NULL;
    Op op = op_of(instruction);
    switch (op)
    {
    case OP_LOAD:
        type = code->constants[x_of(instruction)].type;
        break;
    case OP_MOVE:
    case OP_READ:
        type = registers[b_of(instruction)];
        break;
    case OP_ARRAY:
    case OP_ARRAY_RESERVE:
        type = ATOM_ARRAY;
        break;
    case OP_GET:
    case OP_MEMBER:
    case OP_BUILTIN:
    case OP_LOCAL_GET:
    case OP_SLOT_GET:
    case OP_UP_GET:
    case OP_NULL:
        break;
    case OP_EQ:
    case OP_NE:
    case OP_LT:
    case OP_LE:
    case OP_GT:
    case OP_GE:
    case OP_NOT:
        type = ATOM_BOOL;
        break;
    case OP_ADD:
    case OP_SUB:
    case OP_MUL:
    case OP_MOD:
    case OP_BAND:
    case OP_BOR:
    case OP_BXOR:
    case OP_SHL:
    case OP_SHR:
    {
        AtomType lhs = registers[b_of(instruction)], rhs = registers[c_of(instruction)];
        if (lhs == ATOM_INT && rhs == ATOM_INT)
        {
            type = ATOM_INT;
        }
        else if (op <= OP_MUL && (lhs == ATOM_FLOAT || lhs == ATOM_INT) &&
                 (rhs == ATOM_FLOAT || rhs == ATOM_INT))
        {
            type = ATOM_FLOAT;
        }
        break;
    }
    case OP_SET:
    case OP_SLOT_SET:
    case OP_JFALSE:
    case OP_JTRUE:
    case OP_JNULL:
    case OP_JSET:
        return;
    default:
        // Unmodelled operations can clear several registers or transfer control.
        *flow = (NativeFlow){ 0 };
        return;
    }
    registers[a_of(instruction)] = type;
}
