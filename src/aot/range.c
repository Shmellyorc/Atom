#include "emit.h"

#include <inttypes.h>
#include <stdio.h>

typedef char OperandName[24];

static const char *range_type(AtomType type)
{
    switch (type)
    {
    case ATOM_PACKED:
        return "AtomValue";
    case ATOM_FLOAT:
        return "double";
    default:
        return "int64_t";
    }
}

static void emit_guard(Output *output, size_t pc, const NativeRangePlan *plan)
{
    LINE(output,
         "    AtomNativeIterator *iterators = *f->iterators;\n"
         "    if (!iterators || f->accounting) goto range_end_%zu;\n"
         "    AtomNativeIterator *iterator = iterators + %u;\n"
         "    if (iterator->mode != ATOM_ITER_RANGE || iterator->next >= iterator->end)\n"
         "        goto range_end_%zu;\n",
         pc,
         b_of(plan->head),
         pc);

    for (unsigned i = 0; i < plan->count; ++i)
    {
        const NativeRangeSlot *slot = &plan->slots[i];
        if (slot->entry != ATOM_NULL)
        {
            LINE(output,
                 "    if (r[%u].type != %u || r[%u].representation != 0) goto range_end_%zu;\n",
                 slot->index,
                 slot->entry,
                 slot->index,
                 pc);
        }
    }

    LINE(output,
         "    if (atom_native_interrupted(f)) goto range_end_%zu;\n"
         "    int64_t cursor = iterator->next;\n",
         pc);

    if (plan->packed != UINT8_MAX)
    {
        LINE(output,
             "    unsigned char *storage = atom_native_f64_span(r + %u, cursor, iterator->end);\n"
             "    if (!storage) goto range_end_%zu;\n",
             plan->packed,
             pc);
    }
}

static void emit_locals(Output *output, const NativeRangePlan *plan, OperandName operands[])
{
    for (unsigned i = 0; i < plan->count; ++i)
    {
        const NativeRangeSlot *slot = &plan->slots[i];
        unsigned reg = slot->index;
        const char *type = range_type(slot->type);

        snprintf(operands[reg], sizeof(OperandName), "v%u", reg);
        if (slot->entry == ATOM_NULL)
        {
            LINE(output, "    %s v%u = {0};\n", type, reg);
        }
        else if (slot->type == ATOM_PACKED)
        {
            LINE(output, "    AtomValue v%u = r[%u];\n", reg, reg);
        }
        else
        {
            const char *member = slot->type == ATOM_FLOAT ? "real" : "integer";
            LINE(output, "    %s v%u = r[%u].as.%s;\n", type, reg, reg, member);
        }
    }

    strcpy(operands[c_of(plan->head)], "cursor");
}

static void emit_constant(Output *output, const Prototype *code, unsigned index, size_t result)
{
    AtomValue constant = code->constants[index];
    if (constant.type == ATOM_FLOAT)
    {
        LINE(output, "        double t%zu = constants[%u].as.real;\n", result, index);
    }
    else if (constant.as.integer == INT64_MIN)
    {
        LINE(output, "        int64_t t%zu = INT64_MIN;\n", result);
    }
    else
    {
        LINE(output, "        int64_t t%zu = INT64_C(%" PRId64 ");\n", result, constant.as.integer);
    }
}

static bool range_has_float_addition(const Prototype *code, const NativeRangePlan *plan)
{
    for (size_t i = 0; i < plan->length; ++i)
    {
        Op opcode = op_of(code->code[plan->first + i]);
        if (plan->result[i] == ATOM_FLOAT && (opcode == OP_ADD || opcode == OP_SUB))
        {
            return true;
        }
    }
    return false;
}

static void emit_operation(
    Output *output, const Prototype *code, const NativeRangePlan *plan, OperandName operands[], size_t result)
{
    Word instruction = code->code[plan->first + result];
    Op opcode = op_of(instruction);
    AtomType type = plan->result[result];
    const char *left = operands[b_of(instruction)];
    const char *right = operands[c_of(instruction)];

    if (opcode == OP_LOAD)
    {
        emit_constant(output, code, x_of(instruction), result);
    }
    else if (opcode == OP_MOVE || opcode == OP_READ)
    {
        LINE(output, "        %s t%zu = %s;\n", range_type(type), result, left);
    }
    else if (type == ATOM_FLOAT)
    {
        static const char operators[] = { [OP_ADD] = '+', [OP_SUB] = '-', [OP_MUL] = '*' };
        // Atom rounds after each arithmetic instruction. Preserve that boundary
        // on C toolchains that contract a multiplication and an addition.
        const char *qualifier = "";
        if (opcode == OP_MUL && range_has_float_addition(code, plan))
        {
            qualifier = "volatile ";
        }
        LINE(output,
             "        %sdouble t%zu = (double)%s %c (double)%s;\n",
             qualifier,
             result,
             left,
             operators[opcode],
             right);
    }
    else
    {
        static const char *const operations[] = {
            [OP_ADD] = "add",
            [OP_SUB] = "sub",
            [OP_MUL] = "mul",
            [OP_MOD] = "mod",
        };
        LINE(output,
             "        int64_t t%zu;\n"
             "        if (!atom_%s_i64(%s, %s, &t%zu)) break;\n",
             result,
             operations[opcode],
             left,
             right,
             result);
    }

    snprintf(operands[a_of(instruction)], sizeof(OperandName), "t%zu", result);
}

static void emit_parallel_writes(Output *output, const NativeRangePlan *plan, OperandName operands[])
{
    // Preserve sources that still hold the value from the previous iteration.
    for (unsigned i = 0; i < plan->count; ++i)
    {
        const NativeRangeSlot *slot = &plan->slots[i];
        if (slot->written)
        {
            LINE(output,
                 "        %s done%u = %s;\n",
                 range_type(slot->type),
                 slot->index,
                 operands[slot->index]);
        }
    }

    for (unsigned i = 0; i < plan->count; ++i)
    {
        const NativeRangeSlot *slot = &plan->slots[i];
        if (slot->written)
        {
            LINE(output, "        v%u = done%u;\n", slot->index, slot->index);
        }
    }
}

static void emit_registers(Output *output, const NativeRangePlan *plan)
{
    LINE(output, "    if (cursor != iterator->next) {\n        iterator->next = cursor;\n");

    for (unsigned i = 0; i < plan->count; ++i)
    {
        const NativeRangeSlot *slot = &plan->slots[i];
        if (!slot->written)
        {
            continue;
        }

        unsigned reg = slot->index;
        if (slot->type == ATOM_PACKED)
        {
            LINE(output, "        r[%u] = v%u;\n", reg, reg);
        }
        else
        {
            const char *member = slot->type == ATOM_FLOAT ? "real" : "integer";
            LINE(output, "        r[%u] = (AtomValue){.type=%u,.as.%s=v%u};\n", reg, slot->type, member, reg);
        }
    }

    LINE(output, "    }\n");
}

void aot_emit_range(Output *output, const Prototype *code, size_t pc, const NativeRangePlan *plan)
{
    OperandName operands[256];
    LINE(output, "    {\n");
    emit_guard(output, pc, plan);
    emit_locals(output, plan, operands);

    // A failed guard replays the first unfinished iteration in the ordinary path.
    LINE(output,
         "    for (; cursor < iterator->end; ++cursor) {\n"
         "        if (((uint64_t)cursor & 255) == 0 && atom_native_interrupted(f)) break;\n");
    for (size_t i = 0; i < plan->length; ++i)
    {
        emit_operation(output, code, plan, operands, i);
    }
    if (plan->packed != UINT8_MAX)
    {
        LINE(output,
             "        double value = (double)%s;\n"
             "        memcpy(storage + (size_t)cursor * sizeof(value), &value, sizeof(value));\n",
             operands[c_of(plan->store)]);
    }

    emit_parallel_writes(output, plan, operands);
    LINE(output, "    }\n");
    emit_registers(output, plan);
    LINE(output, "range_end_%zu: ;\n    }\n", pc);
}
