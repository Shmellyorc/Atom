#include "range.h"
#include "bytecode/native_range.h"

static MIR_op_t variable(MIR_context_t ctx, MIR_func_t function, size_t pc, size_t slot, AtomType type)
{
    char name[48];
    snprintf(name, sizeof(name), "range_%zu_%zu", pc, slot);
    return MIR_new_reg_op(ctx, MIR_new_func_reg(ctx, function, type == ATOM_FLOAT ? MIR_T_D : MIR_T_I64, name));
}

MIR_label_t jit_emit_range(MIR_context_t ctx,
                           MIR_item_t function,
                           const Prototype *code,
                           size_t start,
                           const AtomValue *sample,
                           MIR_reg_t argument,
                           MIR_reg_t active,
                           MIR_reg_t registers,
                           MIR_item_t span_proto,
                           MIR_item_t span)
{
    NativeRangePlan plan;
    if (!native_range_plan(code, start, sample, &plan))
    {
        return NULL;
    }
    Word head = plan.head, store = plan.store;
    const Word *body = code->code + plan.first;
    size_t length = plan.length;
    unsigned packed = plan.packed;

#define APPEND(insn) MIR_append_insn(ctx, function, (insn))
#define EMIT(op, ...) APPEND(MIR_new_insn(ctx, MIR_##op, __VA_ARGS__))
#define IMM(n) MIR_new_int_op(ctx, (int64_t)(n))
#define MEM(type, base, displacement) MIR_new_mem_op(ctx, MIR_T_##type, (displacement), (base), 0, 1)
#define FIELD(type, reg, field) MEM(type, registers, (reg) * sizeof(AtomValue) + offsetof(AtomValue, field))
#define LABEL(label) MIR_new_label_op(ctx, (label))
    _Static_assert(sizeof(atomic_bool) == 1, "range polling requires a byte-sized interrupt flag");
    MIR_func_t f = MIR_get_item_func(ctx, function);
    MIR_label_t loop = MIR_new_label(ctx), finish = MIR_new_label(ctx), fallback = MIR_new_label(ctx);
    MIR_op_t original = variable(ctx, f, start, 0, ATOM_INT);
    MIR_op_t cursor = variable(ctx, f, start, 1, ATOM_INT);
    MIR_op_t limit = variable(ctx, f, start, 2, ATOM_INT);
    MIR_op_t iterator = variable(ctx, f, start, 3, ATOM_INT);
    MIR_op_t vm = variable(ctx, f, start, 4, ATOM_INT);
    MIR_op_t check = variable(ctx, f, start, 5, ATOM_INT);
    MIR_op_t storage = variable(ctx, f, start, 6 + NATIVE_RANGE_SLOTS, ATOM_INT);
    MIR_op_t committed[256], current[256];
    AtomType types[256] = { 0 };
    EMIT(BNE, LABEL(fallback), MEM(U8, argument, offsetof(AtomNativeFrame, accounting)), IMM(0));
    EMIT(MOV, iterator, MEM(U64, active, offsetof(Frame, iterators)));
    EMIT(BEQ, LABEL(fallback), iterator, IMM(0));
    if (b_of(head))
    {
        EMIT(ADD, iterator, iterator, IMM(b_of(head) * sizeof(Iterator)));
    }
    EMIT(BNE, LABEL(fallback), MEM(U32, iterator.u.reg, offsetof(Iterator, mode)), IMM(ATOM_ITER_RANGE));
    EMIT(MOV, cursor, MEM(I64, iterator.u.reg, offsetof(Iterator, next)));
    EMIT(MOV, original, cursor);
    EMIT(MOV, limit, MEM(I64, iterator.u.reg, offsetof(Iterator, end)));
    EMIT(BGE, LABEL(fallback), cursor, limit);
    EMIT(MOV, vm, MEM(U64, argument, offsetof(AtomNativeFrame, vm)));
    EMIT(BNE, LABEL(fallback), MEM(U8, vm.u.reg, offsetof(AtomVM, interrupted)), IMM(0));
    for (unsigned i = 0; i < plan.count; ++i)
    {
        NativeRangeSlot slot = plan.slots[i];
        unsigned r = slot.index;
        current[r] = committed[r] = variable(ctx, f, start, 6 + i, slot.type);
        types[r] = slot.entry;
        if (slot.entry == ATOM_NULL)
        {
            continue;
        }
        EMIT(BNE, LABEL(fallback), FIELD(U32, r, type), IMM(slot.entry));
        EMIT(BNE, LABEL(fallback), FIELD(U8, r, representation), IMM(0));
        if (slot.type == ATOM_FLOAT)
        {
            EMIT(DMOV, committed[r], FIELD(D, r, as.real));
        }
        else
        {
            EMIT(MOV, committed[r], FIELD(I64, r, as.integer));
        }
    }
    if (packed != UINT8_MAX)
    {
        EMIT(ADD, check, MIR_new_reg_op(ctx, registers), IMM(packed * sizeof(AtomValue)));
        APPEND(MIR_new_call_insn(
            ctx, 6, MIR_new_ref_op(ctx, span_proto), MIR_new_ref_op(ctx, span), storage, check, cursor, limit));
        EMIT(BEQ, LABEL(fallback), storage, IMM(0));
    }
    APPEND(loop);
    current[c_of(head)] = cursor;
    types[c_of(head)] = ATOM_INT;
    for (size_t i = 0; i < length; ++i)
    {
        Word w = body[i];
        Op op = op_of(w);
        unsigned a = a_of(w), b = b_of(w), c = c_of(w);
        AtomType type = plan.result[i];
        MIR_op_t value;
        if (op == OP_LOAD)
        {
            AtomValue constant = code->constants[x_of(w)];
            value = type == ATOM_FLOAT ? MIR_new_double_op(ctx, constant.as.real) : IMM(constant.as.integer);
        }
        else if (op == OP_READ || op == OP_MOVE)
        {
            value = current[b];
        }
        else
        {
            value = variable(ctx, f, start, 24 + i * 3, type);
            MIR_op_t left = current[b], right = current[c];
            if (type == ATOM_FLOAT)
            {
                if (types[b] == ATOM_INT)
                {
                    left = variable(ctx, f, start, 25 + i * 3, type);
                    EMIT(I2D, left, current[b]);
                }
                if (types[c] == ATOM_INT)
                {
                    right = variable(ctx, f, start, 26 + i * 3, type);
                    EMIT(I2D, right, current[c]);
                }
                MIR_insn_code_t operation = op == OP_ADD ? MIR_DADD : op == OP_SUB ? MIR_DSUB : MIR_DMUL;
                APPEND(MIR_new_insn(ctx, operation, value, left, right));
            }
            else if (op == OP_MOD)
            {
                if (right.mode == MIR_OP_INT && right.u.i == -1)
                {
                    EMIT(MOV, value, IMM(0));
                }
                else
                {
                    if (right.mode != MIR_OP_INT || right.u.i == 0)
                    {
                        EMIT(BEQ, LABEL(finish), right, IMM(0));
                        EMIT(BEQ, LABEL(finish), right, IMM(-1));
                    }
                    EMIT(MOD, value, left, right);
                }
            }
            else
            {
                MIR_insn_code_t operation = op == OP_ADD ? MIR_ADDO : op == OP_SUB ? MIR_SUBO : MIR_MULO;
                APPEND(MIR_new_insn(ctx, operation, value, left, right));
                EMIT(BO, LABEL(finish));
            }
        }
        types[a] = type;
        current[a] = value;
    }
    if (packed != UINT8_MAX)
    {
        unsigned slot = c_of(store);
        MIR_op_t value = current[slot];
        if (types[slot] == ATOM_INT)
        {
            value = variable(ctx, f, start, 7 + NATIVE_RANGE_SLOTS, ATOM_FLOAT);
            EMIT(I2D, value, current[slot]);
        }
        EMIT(DMOV, MIR_new_mem_op(ctx, MIR_T_D, 0, storage.u.reg, cursor.u.reg, sizeof(double)), value);
    }
    /* Resolve moves in parallel: a source can still be the previous value of another slot. */
    MIR_op_t completed[NATIVE_RANGE_SLOTS];
    for (unsigned i = 0; i < plan.count; ++i)
    {
        NativeRangeSlot slot = plan.slots[i];
        if (!slot.written)
        {
            continue;
        }
        completed[i] = variable(ctx, f, start, 24 + NATIVE_RANGE_BODY * 3 + i, slot.type);
        if (slot.type == ATOM_FLOAT)
        {
            EMIT(DMOV, completed[i], current[slot.index]);
        }
        else
        {
            EMIT(MOV, completed[i], current[slot.index]);
        }
    }
    for (unsigned i = 0; i < plan.count; ++i)
    {
        NativeRangeSlot slot = plan.slots[i];
        if (!slot.written)
        {
            continue;
        }
        if (slot.type == ATOM_FLOAT)
        {
            EMIT(DMOV, committed[slot.index], completed[i]);
        }
        else
        {
            EMIT(MOV, committed[slot.index], completed[i]);
        }
    }
    EMIT(ADD, cursor, cursor, IMM(1));
    EMIT(BGE, LABEL(finish), cursor, limit);
    EMIT(AND, check, cursor, IMM(255));
    EMIT(BNE, LABEL(loop), check, IMM(0));
    EMIT(BEQ, LABEL(loop), MEM(U8, vm.u.reg, offsetof(AtomVM, interrupted)), IMM(0));
    APPEND(finish);
    EMIT(BEQ, LABEL(fallback), original, cursor);
    EMIT(MOV, MEM(I64, iterator.u.reg, offsetof(Iterator, next)), cursor);
    for (unsigned i = 0; i < plan.count; ++i)
    {
        NativeRangeSlot slot = plan.slots[i];
        if (!slot.written)
        {
            continue;
        }
        unsigned r = slot.index;
        if (slot.type == ATOM_FLOAT)
        {
            EMIT(DMOV, FIELD(D, r, as.real), committed[r]);
        }
        else
        {
            EMIT(MOV, FIELD(I64, r, as.integer), committed[r]);
        }
        EMIT(MOV, FIELD(U32, r, type), IMM(slot.type));
        EMIT(MOV, FIELD(U8, r, representation), IMM(0));
    }
    APPEND(fallback);
#undef LABEL
#undef FIELD
#undef MEM
#undef IMM
#undef EMIT
#undef APPEND
    return fallback;
}
