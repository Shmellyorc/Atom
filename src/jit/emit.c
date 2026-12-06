#include "emit.h"
#include "bytecode/native_flow.h"
#include "range.h"

AtomNativeEntry
jit_compile(MIR_context_t context, uint64_t serial, const Prototype *code, const AtomValue *sample)
{
    MIR_label_t *labels = mem_atomic(code->length * sizeof(*labels));
    MIR_op_t *branches = mem_atomic((code->length + 1) * sizeof(*branches));
    uint8_t *entries = native_entry_points(code);
    if (!labels || !branches || !entries)
    {
        return NULL;
    }
    char module_name[48];
    snprintf(module_name, sizeof(module_name), "atom_%llu", (unsigned long long)serial);
    MIR_module_t module = MIR_new_module(context, module_name);
    MIR_type_t result_type = MIR_T_I32;
    MIR_item_t step_proto =
        MIR_new_proto(context, "frame_step", 1, &result_type, 2, MIR_T_P, "frame", MIR_T_U32, "pc");
    MIR_item_t step = MIR_new_import(context, "atom_next");
    MIR_item_t tick = MIR_new_import(context, "atom_tick");
    MIR_item_t fixed_proto = MIR_new_proto(context,
                                           "fixed_call",
                                           1,
                                           &result_type,
                                           5,
                                           MIR_T_P,
                                           "frame",
                                           MIR_T_U32,
                                           "pc",
                                           MIR_T_P,
                                           "destination",
                                           MIR_T_P,
                                           "callee",
                                           MIR_T_U32,
                                           "argc");
    MIR_item_t fixed_call = MIR_new_import(
        context, code->native_flags & NATIVE_SCALAR_CALLS ? "atom_call_scalar" : "atom_call_fixed");
    MIR_item_t unmetered = MIR_new_import(context, "atom_unmetered");
    MIR_item_t call_plain = MIR_new_import(context, "atom_call_plain");
    MIR_item_t call = MIR_new_import(context, "atom_call");
    MIR_item_t access = MIR_new_import(context, "atom_access");
    MIR_item_t project = MIR_new_import(context, "atom_project_indexed");
    MIR_item_t iterate = MIR_new_import(context, "atom_iterate");
    MIR_item_t pair = MIR_new_import(context, "atom_record_pair");
    MIR_item_t span = MIR_new_import(context, "atom_packed_span");
    MIR_type_t pointer_type = MIR_T_P;
    MIR_item_t span_proto = MIR_new_proto(
        context, "packed_span", 1, &pointer_type, 3, MIR_T_P, "value", MIR_T_I64, "first", MIR_T_I64, "end");
    MIR_item_t pair_proto = MIR_new_proto(context,
                                          "record_pair",
                                          1,
                                          &result_type,
                                          3,
                                          MIR_T_P,
                                          "frame",
                                          MIR_T_U32,
                                          "receiver",
                                          MIR_T_U32,
                                          "fields");
    MIR_item_t function = MIR_new_func(context, "execute", 1, &result_type, 1, MIR_T_P, "frame");
    MIR_func_t f = MIR_get_item_func(context, function);
    MIR_reg_t argument = MIR_reg(context, "frame", f);
    MIR_op_t frame = MIR_new_reg_op(context, argument);
    MIR_op_t next = MIR_new_reg_op(context, MIR_new_func_reg(context, f, MIR_T_I64, "next"));
    MIR_reg_t registers = MIR_new_func_reg(context, f, MIR_T_I64, "registers");
    MIR_reg_t active = MIR_new_func_reg(context, f, MIR_T_I64, "active");
    MIR_reg_t constants = MIR_new_func_reg(context, f, MIR_T_I64, "constants");
    MIR_op_t ir = MIR_new_reg_op(context, MIR_new_func_reg(context, f, MIR_T_I64, "ir"));
    MIR_op_t dr = MIR_new_reg_op(context, MIR_new_func_reg(context, f, MIR_T_D, "dr"));
    MIR_reg_t iterator = MIR_new_func_reg(context, f, MIR_T_I64, "iterator");
    MIR_reg_t pointer = MIR_new_func_reg(context, f, MIR_T_I64, "pointer");
    MIR_op_t it = MIR_new_reg_op(context, iterator), ptr = MIR_new_reg_op(context, pointer);
    MIR_op_t index = MIR_new_reg_op(context, MIR_new_func_reg(context, f, MIR_T_I64, "index"));
    MIR_op_t tag = MIR_new_reg_op(context, MIR_new_func_reg(context, f, MIR_T_I64, "tag"));
    MIR_op_t representation = MIR_new_reg_op(context, MIR_new_func_reg(context, f, MIR_T_I64, "repr"));
    MIR_label_t dispatch = MIR_new_label(context), exit = MIR_new_label(context),
                invalid = MIR_new_label(context);
    MIR_op_t d = MIR_new_label_op(context, dispatch);
    MIR_op_t out = MIR_new_label_op(context, exit);
    MIR_op_t bad = MIR_new_label_op(context, invalid);
    MIR_op_t zero = MIR_new_int_op(context, 0);

    branches[0] = next;
    for (size_t i = 0; i < code->length; ++i)
    {
        labels[i] = MIR_new_label(context);
        branches[i + 1] = MIR_new_label_op(context, labels[i]);
    }

#define APPEND(instruction) MIR_append_insn(context, function, (instruction))
#define INS(op, ...) APPEND(MIR_new_insn(context, MIR_##op, __VA_ARGS__))
#define REF(item) MIR_new_ref_op(context, (item))
#define IMM(value) MIR_new_int_op(context, (int64_t)(value))
#define MEM(base, offset, type) MIR_new_mem_op(context, MIR_T_##type, (offset), (base), 0, 1)
#define REG_FIELD(reg, field, type) MIR_new_mem_op(context, MIR_T_##type, \
    sizeof(AtomValue) * (reg) + offsetof(AtomValue, field), registers, 0, 1)
#define ITER(field, type) MIR_new_mem_op(context, MIR_T_##type, offsetof(Iterator, field), iterator, 0, 1)
#define INDIRECT(type) MIR_new_mem_op(context, MIR_T_##type, 0, pointer, 0, 1)
#define COPY_VALUE(dst, at, src, from) do { \
    for (size_t byte = 0; byte < sizeof(AtomValue); byte += 8) { \
        INS(MOV, ir, MEM(src, (from) + byte, U64)); \
        INS(MOV, MEM(dst, (at) + byte, U64), ir); \
    } \
} while (0)
#define BOX(reg, tag_value, rep, bits) do { \
    INS(MOV, REG_FIELD(reg, as.unsigned_integer, U64), (bits)); \
    INS(MOV, REG_FIELD(reg, type, U32), (tag_value)); \
    INS(MOV, REG_FIELD(reg, representation, U8), (rep)); \
} while (0)
#define ACCOUNT_AT(pc, always_poll) do { \
    bool poll = (always_poll) || native_poll_at(code->code[(pc)], (pc)); \
    MIR_label_t done = poll ? NULL : MIR_new_label(context); \
    if (!poll) { \
        INS(BEQ, MIR_new_label_op(context, done), \
            MIR_new_mem_op(context, MIR_T_U8, offsetof(AtomNativeFrame, accounting), argument, 0, 1), zero); \
    } \
    APPEND(MIR_new_call_insn(context, 5, REF(step_proto), REF(tick), next, frame, IMM(pc))); \
    INS(BLT, out, next, zero); \
    if (!poll) APPEND(done); \
} while (0)
#define ACCOUNT() ACCOUNT_AT(i, false)
    _Static_assert(sizeof(AtomValue) == 16 && offsetof(AtomValue, as) == 8 && sizeof(AtomType) == 4,
                   "MIR register loads require Atom's 64-bit value layout");
    INS(MOV, MIR_new_reg_op(context, constants), IMM((uintptr_t)code->constants));
    INS(MOV,
        MIR_new_reg_op(context, active),
        MIR_new_mem_op(context, MIR_T_U64, offsetof(AtomNativeFrame, frame), argument, 0, 1));
    INS(MOV,
        MIR_new_reg_op(context, registers),
        MIR_new_mem_op(context, MIR_T_U64, offsetof(Frame, regs), active, 0, 1));
    INS(MOV, next, MEM(active, offsetof(Frame, pc), U64));
    INS(JMP, d);
    NativeFlow flow = { 0 };
    for (size_t i = 0; i < code->length; ++i)
    {
        APPEND(labels[i]);
        Word word = code->code[i];
        Op op = op_of(word);
        if (entries[i])
        {
            flow = (NativeFlow){ 0 };
        }
        unsigned a = a_of(word), b = b_of(word), c = c_of(word);
        AtomType left_type = flow.register_types[b], right_type = flow.register_types[c];
        AtomType value_type = flow.register_types[a];
        native_flow_step(&flow, code, word);
        if (op == OP_NEXT_VALUE)
        {
            MIR_label_t fallback = jit_emit_range(
                context, function, code, i, sample, argument, active, registers, span_proto, span);
            // Keep the optimized entry in the dispatch table for on-stack replacement.
            // The ordinary loop need not retry the same guard on every backedge.
            if (fallback)
            {
                labels[i] = fallback;
            }
        }
        if (op == OP_JUMP)
        {
            ACCOUNT();
            INS(JMP, MIR_new_label_op(context, labels[x_of(word)]));
            continue;
        }
        if (op == OP_CALL || op == OP_CALL_METHOD)
        {
            bool reuse_result = reuse_ffi_record_at(code, i) || (op == OP_CALL && reuse_array_pair_at(code, i));
            if (op == OP_CALL && !reuse_result)
            {
                // Pass the existing argument window to the same helper as AOT.
                MIR_op_t base = MIR_new_reg_op(context, registers);
                INS(ADD, ptr, base, IMM(a * sizeof(AtomValue)));
                INS(ADD, index, base, IMM(b * sizeof(AtomValue)));
                APPEND(MIR_new_call_insn(
                    context, 8, REF(fixed_proto), REF(fixed_call), next, frame, IMM(i), ptr, index, IMM(c)));
            }
            else
            {
                MIR_item_t entry = reuse_result ? call : call_plain;
                APPEND(MIR_new_call_insn(context, 5, REF(step_proto), REF(entry), next, frame, IMM(i)));
            }
            if (i + 1 < code->length)
            {
                INS(BEQ, branches[i + 2], next, IMM(i + 1));
            }
            INS(JMP, d);
            continue;
        }
        MIR_label_t slow = MIR_new_label(context);
        MIR_op_t slow_path = MIR_new_label_op(context, slow);
        unsigned projection_field, projection_constant;
        if (op == OP_GET && native_index_projection(code, entries, i, &projection_field, &projection_constant))
        {
            MIR_label_t ordinary = MIR_new_label(context);
            INS(BNE, MIR_new_label_op(context, ordinary), REG_FIELD(b, type, U32), IMM(ATOM_PACKED));
            APPEND(MIR_new_call_insn(context, 5, REF(step_proto), REF(project), next, frame, IMM(i)));
            INS(BEQ, branches[i + 4], next, IMM(i + 3));
            INS(BLT, out, next, zero);
            APPEND(ordinary);
        }
        NativeLiteralRead literal;
        if (op == OP_ARRAY_RESERVE && native_literal_read(code, entries, i, &literal))
        {
            APPEND(MIR_new_call_insn(context, 5, REF(step_proto), REF(unmetered), next, frame, IMM(i)));
            INS(BEQ, slow_path, next, zero);

            // Check bindings before taking any of the original steps. Unset reads use the ordinary path.
            for (size_t pos = i + 1; pos < literal.key; pos += 2)
            {
                Word init = code->code[pos];
                if (op_of(init) == OP_READ)
                {
                    INS(BEQ, slow_path, REG_FIELD(b_of(init), type, U32), IMM(VALUE_UNSET));
                }
            }

            // Reserve and append used runtime steps, which poll even without accounting.
            ACCOUNT_AT(i, true);
            for (size_t pos = i + 1; pos < literal.key; pos += 2)
            {
                Word init = code->code[pos];
                bool constant = op_of(init) == OP_LOAD;
                MIR_reg_t base = constant ? constants : registers;
                unsigned slot = constant ? x_of(init) : b_of(init);
                ACCOUNT_AT(pos, false);
                COPY_VALUE(registers, literal.scratch * sizeof(AtomValue), base, slot * sizeof(AtomValue));
                ACCOUNT_AT(pos + 1, true);
            }
            ACCOUNT_AT(literal.key, false);
            COPY_VALUE(registers,
                       literal.scratch * sizeof(AtomValue),
                       constants,
                       x_of(code->code[literal.key]) * sizeof(AtomValue));
            ACCOUNT_AT(literal.end, false);
            // The selected value is still rooted in its original register or constant table.
            Word init = code->code[i + 1 + literal.item * 2];
            bool constant = op_of(init) == OP_LOAD;
            MIR_reg_t base = constant ? constants : registers;
            unsigned slot = constant ? x_of(init) : b_of(init);
            COPY_VALUE(registers, a * sizeof(AtomValue), base, slot * sizeof(AtomValue));
            INS(JMP, branches[literal.end + 2]);
        }
        else if (op == OP_RETURN)
        {
            if (value_type == ATOM_NULL)
            {
                INS(BEQ, slow_path, REG_FIELD(a, type, U32), IMM(VALUE_UNSET));
            }
            ACCOUNT();
            INS(MOV, ptr, MEM(argument, offsetof(AtomNativeFrame, result), U64));
            COPY_VALUE(pointer, 0, registers, a * sizeof(AtomValue));
            INS(MOV, MEM(active, offsetof(Frame, done), U8), IMM(1));
            APPEND(MIR_new_ret_insn(context, 1, IMM(-1)));
        }
        else if (i + 1 < code->length && op >= OP_LOCAL_GET && op <= OP_UP_SET)
        {
            NativeBinding binding = native_binding_operands(word);
            if (binding.captured)
            {
                INS(MOV, ptr, MEM(active, offsetof(Frame, function), U64));
                INS(MOV, ptr, MEM(pointer, offsetof(Function, captures) + binding.cell * sizeof(Cell *), U64));
            }
            else
            {
                INS(MOV, ptr, MEM(active, offsetof(Frame, cells), U64));
                INS(ADD, ptr, ptr, IMM(binding.cell * sizeof(Cell)));
            }
            MIR_op_t type = binding.load ? MEM(pointer, offsetof(Cell, value.type), U32)
                                         : REG_FIELD(binding.reg, type, U32);
            INS(BEQ, slow_path, type, IMM(VALUE_UNSET));
            ACCOUNT();
            if (binding.load)
            {
                COPY_VALUE(registers, binding.reg * sizeof(AtomValue), pointer, offsetof(Cell, value));
            }
            else
            {
                COPY_VALUE(pointer, offsetof(Cell, value), registers, binding.reg * sizeof(AtomValue));
            }
            INS(JMP, branches[i + 2]);
        }
        else if (i + 1 < code->length && (op == OP_GET || op == OP_SET))
        {
            unsigned array = op == OP_GET ? b : a, key = op == OP_GET ? c : b;
            if ((op == OP_GET ? left_type : value_type) != ATOM_ARRAY)
            {
                INS(BNE, slow_path, REG_FIELD(array, type, U32), IMM(ATOM_ARRAY));
            }
            if ((op == OP_GET ? right_type : left_type) != ATOM_INT)
            {
                INS(BNE, slow_path, REG_FIELD(key, type, U32), IMM(ATOM_INT));
            }
            if (op == OP_SET && right_type == ATOM_NULL)
            {
                INS(BEQ, slow_path, REG_FIELD(c, type, U32), IMM(VALUE_UNSET));
            }
            INS(MOV, ptr, REG_FIELD(array, as.object, U64));
            INS(MOV, index, REG_FIELD(key, as.integer, U64));
            INS(UBGE, slow_path, index, MEM(pointer, offsetof(Table, length), U64));
            INS(MOV, ptr, MEM(pointer, offsetof(Table, items), U64));
            INS(MUL, index, index, IMM(sizeof(AtomValue)));
            INS(ADD, ptr, ptr, index);
            ACCOUNT();
            if (op == OP_GET)
            {
                COPY_VALUE(registers, a * sizeof(AtomValue), pointer, 0);
            }
            else
            {
                COPY_VALUE(pointer, 0, registers, c * sizeof(AtomValue));
            }
            INS(JMP, branches[i + 2]);
        }
        else if (i + 1 < code->length && op >= OP_RECORD_ADD && op <= OP_RECORD_MUL)
        {
            APPEND(MIR_new_call_insn(
                context, 6, REF(pair_proto), REF(pair), next, frame, IMM(a), IMM(x_of(word))));
            INS(BEQ, slow_path, next, zero);
            ACCOUNT();
            INS(MOV,
                ptr,
                MIR_new_mem_op(context, MIR_T_U64, offsetof(AtomNativeFrame, record.left), argument, 0, 1));
            INS(MOV,
                it,
                MIR_new_mem_op(context, MIR_T_U64, offsetof(AtomNativeFrame, record.right), argument, 0, 1));
            MIR_op_t other = MIR_new_mem_op(context, MIR_T_D, 0, iterator, 0, 1);
            MIR_insn_code_t real = op == OP_RECORD_ADD ? MIR_DADD : op == OP_RECORD_SUB ? MIR_DSUB : MIR_DMUL;
            char result_name[32];
            snprintf(result_name, sizeof(result_name), "record_%zu", i);
            MIR_op_t result = MIR_new_reg_op(context, MIR_new_func_reg(context, f, MIR_T_D, result_name));
            APPEND(MIR_new_insn(context, real, result, INDIRECT(D), other));
            INS(DMOV, INDIRECT(D), result);
            INS(JMP, branches[i + 2]);
        }
        else if (i + 1 < code->length && (op == OP_NEXT || op == OP_NEXT_VALUE))
        {
            MIR_label_t range = MIR_new_label(context), validated = MIR_new_label(context);
            MIR_label_t end = MIR_new_label(context), store = MIR_new_label(context);
            MIR_op_t empty = MIR_new_label_op(context, end), emit = MIR_new_label_op(context, store);
            INS(MOV, it, MIR_new_mem_op(context, MIR_T_U64, offsetof(Frame, iterators), active, 0, 1));
            INS(BEQ, slow_path, it, zero);
            INS(ADD, it, it, IMM(b * sizeof(Iterator)));
            INS(BEQ, MIR_new_label_op(context, range), ITER(mode, U32), IMM(ATOM_ITER_RANGE));
            INS(BNE, slow_path, ITER(mode, U32), IMM(ATOM_ITER_F64));
            INS(MOV, ptr, ITER(generation, U64));
            INS(BEQ, MIR_new_label_op(context, validated), ptr, zero);
            INS(BNE, slow_path, INDIRECT(U64), ITER(expected_generation, U64));
            APPEND(validated);
            ACCOUNT();
            INS(MOV, index, ITER(index, U64));
            INS(MOV, ptr, ITER(length, U64));
            INS(UBGE, empty, index, INDIRECT(U64));
            INS(MOV, ptr, ITER(data, U64));
            INS(MOV, ptr, INDIRECT(U64));
            INS(ADD, ptr, ptr, ITER(offset, U64));
            INS(MOV, ir, MIR_new_mem_op(context, MIR_T_U64, 0, pointer, index.u.reg, sizeof(double)));
            INS(ADD, ITER(index, U64), index, IMM(1));
            INS(MOV, tag, IMM(ATOM_FLOAT));
            INS(MOV, representation, IMM(ATOM_F64_REPRESENTATION));
            INS(JMP, emit);

            APPEND(range);
            ACCOUNT();
            INS(MOV, ir, ITER(next, I64));
            INS(BGE, empty, ir, ITER(end, I64));
            if (op == OP_NEXT)
            {
                INS(SUB, index, ir, ITER(start, I64));
            }
            INS(ADD, ITER(next, I64), ir, IMM(1));
            INS(MOV, tag, IMM(ATOM_INT));
            INS(MOV, representation, zero);
            APPEND(store);
            BOX(op == OP_NEXT ? c + 1 : c, tag, representation, ir);
            if (op == OP_NEXT)
            {
                MIR_label_t wide = MIR_new_label(context), key = MIR_new_label(context);
                INS(MOV, tag, IMM(ATOM_INT));
                INS(BLT, MIR_new_label_op(context, wide), index, zero);
                INS(JMP, MIR_new_label_op(context, key));
                APPEND(wide);
                INS(MOV, tag, IMM(ATOM_UINT));
                APPEND(key);
                BOX(c, tag, zero, index);
            }
            BOX(a, IMM(ATOM_BOOL), zero, IMM(1));
            INS(JMP, branches[i + 2]);
            APPEND(end);
            if (op == OP_NEXT)
            {
                BOX(c + 1, IMM(ATOM_NULL), zero, zero);
                BOX(c, IMM(ATOM_NULL), zero, zero);
            }
            BOX(a, IMM(ATOM_BOOL), zero, zero);
            INS(JMP, branches[i + 2]);
        }
        else if (i + 1 < code->length && ((op >= OP_ADD && op <= OP_MUL) || op == OP_MOD))
        {
            MIR_label_t floating = op == OP_MOD ? NULL : MIR_new_label(context);
            MIR_op_t floats = floating ? MIR_new_label_op(context, floating) : slow_path;
            MIR_op_t left = REG_FIELD(b, type, U32), right = REG_FIELD(c, type, U32);
            if (left_type != ATOM_INT)
            {
                INS(BNE, floats, left, IMM(ATOM_INT));
            }
            if (right_type != ATOM_INT)
            {
                INS(BNE, floats, right, IMM(ATOM_INT));
            }
            MIR_op_t lhs = REG_FIELD(b, as.integer, I64), rhs = REG_FIELD(c, as.integer, I64);
            if (op == OP_MOD)
            {
                INS(BEQ, slow_path, rhs, zero);
                INS(BEQ, slow_path, rhs, IMM(-1));
                INS(MOD, ir, lhs, rhs);
            }
            else
            {
                MIR_insn_code_t integer = op == OP_ADD ? MIR_ADDO : op == OP_SUB ? MIR_SUBO : MIR_MULO;
                APPEND(MIR_new_insn(context, integer, ir, lhs, rhs));
                INS(BO, slow_path);
            }
            ACCOUNT();
            INS(MOV, REG_FIELD(a, as.integer, I64), ir);
            INS(MOV, REG_FIELD(a, type, U32), IMM(ATOM_INT));
            INS(MOV, REG_FIELD(a, representation, U8), zero);
            INS(JMP, branches[i + 2]);

            if (floating)
            {
                MIR_label_t left_int = MIR_new_label(context), both_real = MIR_new_label(context);
                MIR_label_t store = MIR_new_label(context);
                MIR_op_t write = MIR_new_label_op(context, store);
                MIR_op_t real_lhs = REG_FIELD(b, as.real, D), real_rhs = REG_FIELD(c, as.real, D);
                MIR_insn_code_t real = op == OP_ADD ? MIR_DADD : op == OP_SUB ? MIR_DSUB : MIR_DMUL;
                APPEND(floating);
                INS(BNE, MIR_new_label_op(context, left_int), left, IMM(ATOM_FLOAT));
                INS(BEQ, MIR_new_label_op(context, both_real), right, IMM(ATOM_FLOAT));
                INS(BNE, slow_path, right, IMM(ATOM_INT));
                INS(I2D, dr, rhs);
                APPEND(MIR_new_insn(context, real, dr, real_lhs, dr));
                INS(JMP, write);
                APPEND(left_int);
                INS(BNE, slow_path, left, IMM(ATOM_INT));
                INS(BNE, slow_path, right, IMM(ATOM_FLOAT));
                INS(I2D, dr, lhs);
                APPEND(MIR_new_insn(context, real, dr, dr, real_rhs));
                INS(JMP, write);
                APPEND(both_real);
                APPEND(MIR_new_insn(context, real, dr, real_lhs, real_rhs));
                APPEND(store);
                ACCOUNT();
                INS(DMOV, REG_FIELD(a, as.real, D), dr);
                INS(MOV, REG_FIELD(a, type, U32), IMM(ATOM_FLOAT));
                INS(MOV, REG_FIELD(a, representation, U8), zero);
                INS(JMP, branches[i + 2]);
            }
        }
        else if (i + 1 < code->length && op >= OP_EQ && op <= OP_GE)
        {
            static const MIR_insn_code_t comparisons[] = { MIR_EQ, MIR_NE, MIR_LT, MIR_LE, MIR_GT, MIR_GE };
            if (left_type != ATOM_INT)
            {
                INS(BNE, slow_path, REG_FIELD(b, type, U32), IMM(ATOM_INT));
            }
            if (right_type != ATOM_INT)
            {
                INS(BNE, slow_path, REG_FIELD(c, type, U32), IMM(ATOM_INT));
            }
            ACCOUNT();
            APPEND(MIR_new_insn(context,
                                comparisons[op - OP_EQ],
                                ir,
                                REG_FIELD(b, as.integer, I64),
                                REG_FIELD(c, as.integer, I64)));
            BOX(a, IMM(ATOM_BOOL), zero, ir);
            INS(JMP, branches[i + 2]);
        }
        else if (i + 1 < code->length && op >= OP_BAND && op <= OP_SHR && op != OP_BNOT)
        {
            static const MIR_insn_code_t operations[] = { MIR_AND, MIR_OR, MIR_XOR, 0, MIR_LSH, MIR_RSH };
            if (left_type != ATOM_INT)
            {
                INS(BNE, slow_path, REG_FIELD(b, type, U32), IMM(ATOM_INT));
            }
            if (right_type != ATOM_INT)
            {
                INS(BNE, slow_path, REG_FIELD(c, type, U32), IMM(ATOM_INT));
            }
            MIR_op_t rhs = REG_FIELD(c, as.integer, I64);
            if (op == OP_SHL || op == OP_SHR)
            {
                INS(UBGE, slow_path, rhs, IMM(64));
            }
            ACCOUNT();
            APPEND(MIR_new_insn(context, operations[op - OP_BAND], ir, REG_FIELD(b, as.integer, I64), rhs));
            BOX(a, IMM(ATOM_INT), zero, ir);
            INS(JMP, branches[i + 2]);
        }
        else if (i + 1 < code->length && (op == OP_MOVE || op == OP_READ || op == OP_LOAD || op == OP_NULL))
        {
            if (op == OP_READ && left_type == ATOM_NULL)
            {
                INS(BEQ, slow_path, REG_FIELD(b, type, U32), IMM(VALUE_UNSET));
            }
            ACCOUNT();
            for (size_t at = 0; at < sizeof(AtomValue); at += 8)
            {
                if (op == OP_NULL)
                {
                    INS(MOV, ir, zero);
                }
                else
                {
                    unsigned src = op == OP_LOAD ? x_of(word) : b;
                    MIR_reg_t base = op == OP_LOAD ? constants : registers;
                    INS(MOV, ir, MIR_new_mem_op(context, MIR_T_U64, src * sizeof(AtomValue) + at, base, 0, 1));
                }
                INS(MOV, MIR_new_mem_op(context, MIR_T_U64, a * sizeof(AtomValue) + at, registers, 0, 1), ir);
            }
            INS(JMP, branches[i + 2]);
        }
        else if (i + 1 < code->length && op >= OP_JFALSE && op <= OP_JSET)
        {
            MIR_label_t taken = MIR_new_label(context);
            MIR_op_t take = MIR_new_label_op(context, taken), follow = branches[i + 2];
            MIR_op_t type = REG_FIELD(a, type, U32);
            if (op != OP_JSET && value_type == ATOM_NULL)
            {
                INS(BEQ, slow_path, type, IMM(VALUE_UNSET));
            }
            ACCOUNT();
            if (op == OP_JSET)
            {
                INS(BNE, take, type, IMM(VALUE_UNSET));
            }
            else if (op == OP_JNULL)
            {
                INS(BEQ, take, type, IMM(ATOM_NULL));
            }
            else if (op == OP_JFALSE)
            {
                if (value_type != ATOM_BOOL)
                {
                    INS(BEQ, take, type, IMM(ATOM_NULL));
                    INS(BNE, follow, type, IMM(ATOM_BOOL));
                }
                INS(BEQ, take, REG_FIELD(a, as.boolean, U8), zero);
            }
            else
            {
                if (value_type != ATOM_BOOL)
                {
                    INS(BEQ, follow, type, IMM(ATOM_NULL));
                    INS(BNE, take, type, IMM(ATOM_BOOL));
                }
                INS(BNE, take, REG_FIELD(a, as.boolean, U8), zero);
            }
            INS(JMP, follow);
            APPEND(taken);
            INS(JMP, branches[x_of(word) + 1]);
        }
        APPEND(slow);
        MIR_item_t helper = step;
        if (op == OP_GET || op == OP_MEMBER || op == OP_METHOD || op == OP_SET ||
            (op >= OP_MEMBER_CHAIN && op <= OP_TARGET_SET))
        {
            // Keep native array indexing above and use the shared helper when its guard fails.
            helper = access;
        }
        if (op == OP_NEXT || op == OP_NEXT_VALUE)
        {
            helper = iterate;
        }
        APPEND(MIR_new_call_insn(context, 5, REF(step_proto), REF(helper), next, frame, IMM(i)));
        if (i + 1 < code->length)
        {
            INS(BEQ, branches[i + 2], next, IMM(i + 1));
        }
        if (op >= OP_JFALSE && op <= OP_JSET)
        {
            INS(BEQ, branches[x_of(word) + 1], next, IMM(x_of(word)));
        }
        INS(JMP, d);
    }
    APPEND(dispatch);
    INS(BLT, out, next, zero);
    INS(BGE, bad, next, IMM(code->length));
    for (size_t i = 0; i < code->length; ++i)
    {
        if (!entries[i])
        {
            branches[i + 1] = bad;
        }
    }
    APPEND(MIR_new_insn_arr(context, MIR_SWITCH, code->length + 1, branches));
    APPEND(invalid);
    APPEND(MIR_new_ret_insn(context, 1, IMM(-1 - ATOM_BYTECODE_ERROR)));
    APPEND(exit);
    APPEND(MIR_new_ret_insn(context, 1, next));
#undef BOX
#undef COPY_VALUE
#undef INDIRECT
#undef ITER
#undef ACCOUNT
#undef ACCOUNT_AT
#undef IMM
#undef REG_FIELD
#undef MEM
#undef REF
#undef INS
#undef APPEND

    MIR_finish_func(context);
    MIR_finish_module(context);
    MIR_load_module(context, module);
    MIR_link(context, MIR_set_gen_interface, NULL);
    void *address = MIR_gen(context, function);
    AtomNativeEntry entry;
    _Static_assert(sizeof(entry) == sizeof(address), "MIR requires compatible native code pointers");
    memcpy(&entry, &address, sizeof(address));
    return entry;
}
