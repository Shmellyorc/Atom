#include "native_range.h"

static bool numeric(AtomType type)
{
    return type == ATOM_INT || type == ATOM_FLOAT;
}

static NativeRangeSlot *slot_for(NativeRangePlan *plan, unsigned index)
{
    for (unsigned i = 0; i < plan->count; ++i)
    {
        if (plan->slots[i].index == index)
        {
            return plan->slots + i;
        }
    }
    if (plan->count == NATIVE_RANGE_SLOTS)
    {
        return NULL;
    }
    NativeRangeSlot *slot = plan->slots + plan->count++;
    slot->index = index;
    return slot;
}

static AtomType slot_type(NativeRangeSlot *slot, const AtomValue *sample, AtomType hint)
{
    if (slot->type == ATOM_NULL)
    {
        AtomType observed = sample ? sample[slot->index].type : ATOM_NULL;
        slot->entry = slot->type = numeric(observed) ? observed : hint;
    }
    return slot->type;
}

/* Follow copies within a straight-line body to the slot that supplies a store operand. */
static unsigned copy_source(const Word *body, size_t length, unsigned slot)
{
    while (length)
    {
        Word w = body[--length];
        if (a_of(w) != slot)
        {
            continue;
        }
        if (op_of(w) != OP_MOVE && op_of(w) != OP_READ)
        {
            return UINT8_MAX;
        }
        slot = b_of(w);
    }
    return slot;
}

static AtomType arithmetic_type(NativeRangePlan *plan, Word instruction, const AtomValue *sample)
{
    if (c_of(instruction) == a_of(plan->head))
    {
        return ATOM_NULL;
    }

    NativeRangeSlot *left = slot_for(plan, b_of(instruction));
    NativeRangeSlot *right = slot_for(plan, c_of(instruction));
    if (!left || !right)
    {
        return ATOM_NULL;
    }

    AtomType hint = right->type == ATOM_FLOAT ? ATOM_FLOAT : ATOM_INT;
    AtomType left_type = slot_type(left, sample, hint);
    AtomType right_type = slot_type(right, sample, left_type);
    if (!numeric(left_type) || !numeric(right_type))
    {
        return ATOM_NULL;
    }

    if (left_type == ATOM_INT && right_type == ATOM_INT)
    {
        return ATOM_INT;
    }
    if (op_of(instruction) == OP_MOD)
    {
        return ATOM_NULL;
    }
    return ATOM_FLOAT;
}

static AtomType
instruction_type(NativeRangePlan *plan, const Prototype *code, Word instruction, const AtomValue *sample)
{
    if (op_of(instruction) == OP_LOAD)
    {
        AtomValue constant = code->constants[x_of(instruction)];
        if (constant.representation || !numeric(constant.type))
        {
            return ATOM_NULL;
        }
        return constant.type;
    }
    if (b_of(instruction) == a_of(plan->head))
    {
        return ATOM_NULL;
    }

    switch (op_of(instruction))
    {
    case OP_MOVE:
    case OP_READ:
    {
        NativeRangeSlot *source = slot_for(plan, b_of(instruction));
        if (!source)
        {
            return ATOM_NULL;
        }
        return slot_type(source, sample, ATOM_INT);
    }
    case OP_ADD:
    case OP_SUB:
    case OP_MUL:
    case OP_MOD:
        return arithmetic_type(plan, instruction, sample);
    default:
        return ATOM_NULL;
    }
}

static bool plan_instructions(NativeRangePlan *plan, const Prototype *code, const AtomValue *sample)
{
    unsigned more = a_of(plan->head);
    for (size_t i = 0; i < plan->length; ++i)
    {
        Word instruction = code->code[plan->first + i];
        unsigned target = a_of(instruction);
        if (target == more || target == plan->packed)
        {
            return false;
        }

        NativeRangeSlot *destination = slot_for(plan, target);
        if (!destination)
        {
            return false;
        }
        AtomType type = instruction_type(plan, code, instruction, sample);
        if (type == ATOM_NULL)
        {
            return false;
        }

        plan->result[i] = type;
        destination->type = type;
        destination->written = true;
    }
    return true;
}

static bool stable_entry_types(const NativeRangePlan *plan)
{
    for (unsigned i = 0; i < plan->count; ++i)
    {
        const NativeRangeSlot *slot = &plan->slots[i];
        if (slot->entry != ATOM_NULL && slot->entry != slot->type)
        {
            return false;
        }
    }
    return true;
}

static bool find_body(const Prototype *code, size_t start, NativeRangePlan *plan)
{
    *plan = (NativeRangePlan){ .packed = UINT8_MAX };
    if (start + 4 >= code->length)
    {
        return false;
    }

    plan->head = code->code[start];
    if (op_of(plan->head) != OP_NEXT_VALUE)
    {
        return false;
    }
    Word test = code->code[start + 1];
    if (op_of(test) != OP_JFALSE || a_of(test) != a_of(plan->head))
    {
        return false;
    }

    size_t first = start + 2;
    size_t end = x_of(test);
    if (end <= first + 1 || end >= code->length)
    {
        return false;
    }
    if (end - first - 1 > NATIVE_RANGE_BODY)
    {
        return false;
    }
    Word backedge = code->code[end - 1];
    if (op_of(backedge) != OP_JUMP || x_of(backedge) != start)
    {
        return false;
    }

    plan->first = first;
    plan->length = end - first - 1;
    return true;
}

static bool find_packed_store(const Prototype *code, NativeRangePlan *plan)
{
    const Word *body = code->code + plan->first;
    Word store = body[plan->length - 1];
    if (op_of(store) != OP_SET)
    {
        return true;
    }

    --plan->length;
    unsigned receiver = copy_source(body, plan->length, a_of(store));
    unsigned index = copy_source(body, plan->length, b_of(store));
    unsigned more = a_of(plan->head);
    unsigned item = c_of(plan->head);
    if (receiver == UINT8_MAX || receiver == more || receiver == item)
    {
        return false;
    }
    if (index != item || c_of(store) == more)
    {
        return false;
    }

    plan->store = store;
    plan->packed = receiver;
    return true;
}

bool native_range_plan(const Prototype *code, size_t start, const AtomValue *sample, NativeRangePlan *plan)
{
    if (!find_body(code, start, plan) || !find_packed_store(code, plan))
    {
        return false;
    }

    unsigned item = c_of(plan->head);
    *slot_for(plan, item) = (NativeRangeSlot){ .index = item, .type = ATOM_INT, .written = true };
    if (plan->packed != UINT8_MAX)
    {
        NativeRangeSlot *receiver = slot_for(plan, plan->packed);
        receiver->entry = ATOM_PACKED;
        receiver->type = ATOM_PACKED;
    }

    if (!plan_instructions(plan, code, sample) || !stable_entry_types(plan))
    {
        return false;
    }
    if (plan->packed == UINT8_MAX)
    {
        return true;
    }

    NativeRangeSlot *value = slot_for(plan, c_of(plan->store));
    return value && numeric(slot_type(value, sample, ATOM_FLOAT));
}
