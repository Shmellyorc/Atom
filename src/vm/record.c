#include "frame.h"

static AtomStatus member_chain(AtomVM *vm, AtomValue base, const AtomValue *keys, AtomValue *out)
{
    if (base.type == ATOM_PACKED)
    {
        return packed_chain_get(vm, base, keys, out);
    }
    AtomValue receiver;
    AtomStatus status = value_get(vm, base, keys[0], true, &receiver);
    return status == ATOM_OK ? value_get(vm, receiver, keys[1], true, out) : status;
}

AtomStatus vm_field_access(AtomVM *vm, Frame *frame, Word word)
{
    AtomValue *regs = frame->regs;
    AtomValue *result = &regs[a_of(word)];
    const AtomValue *base = &regs[b_of(word)];
    const AtomValue *key = &regs[c_of(word)];
    Op op = op_of(word);
    if (base->type == VALUE_UNSET || key->type == VALUE_UNSET ||
        (op == OP_TARGET_SET && result->type == VALUE_UNSET))
    {
        return atom_error(vm, "binding has no value yet");
    }
    if (op == OP_MEMBER_CHAIN)
    {
        return member_chain(vm, *base, key, result);
    }
    if (op == OP_MEMBER_TARGET)
    {
        return packed_field_target(vm, *base, *key, &frame->member_target, result);
    }
    Packed *target = &frame->member_target;
    if (op == OP_TARGET_SET)
    {
        AtomStatus status;
        if (target->storage)
        {
            status = packed_set(vm, value_object(ATOM_PACKED, target), *base, *key);
        }
        else
        {
            status = value_set(vm, *result, *base, *key);
        }
        target->storage = NULL;
        return status;
    }
    if (target->storage)
    {
        return packed_get(vm, value_object(ATOM_PACKED, target), *key, result);
    }
    return value_get(vm, *base, *key, false, result);
}

static void update_double(unsigned char *left, const unsigned char *right, Op op)
{
    double a, b;
    memcpy(&a, left, sizeof(a));
    memcpy(&b, right, sizeof(b));
    a = op == OP_RECORD_ADD ? a + b : op == OP_RECORD_SUB ? a - b : a * b;
    memcpy(left, &a, sizeof(a));
}

static void update_span(unsigned char *left, const unsigned char *right, size_t stride, size_t length, Op op)
{
#define APPLY(tag) \
    case tag: \
        for (size_t i = 0; i < length; ++i) \
            update_double(left + i * stride, right + i * stride, tag); \
        break
    switch (op)
    {
        APPLY(OP_RECORD_ADD);
        APPLY(OP_RECORD_SUB);
        APPLY(OP_RECORD_MUL);
    default:
        break;
    }
#undef APPLY
}

int atom_native_record_pair(AtomNativeFrame *native, unsigned receiver, unsigned fields)
{
    const AtomValue *regs = native->frame->regs;
    const AtomValue *keys = native->frame->function->prototype->constants + fields;
    return packed_record_pair(native->vm, regs[receiver], keys, &native->record);
}

AtomStatus vm_record_update(AtomVM *vm, AtomValue base, const AtomValue *keys, Op op)
{
    AtomNativeRecordPair pair;
    if (packed_record_pair(vm, base, keys, &pair))
    {
        update_double(pair.left, pair.right, op);
        return ATOM_OK;
    }

    Packed target, source;
    AtomValue left, right, previous, argument, result;
    AtomStatus status = packed_field_target(vm, base, keys[0], &target, &left);
    if (status != ATOM_OK)
    {
        return status;
    }
    if (target.storage)
    {
        left = value_object(ATOM_PACKED, &target);
    }
    status = value_get(vm, left, keys[1], false, &previous);
    if (status != ATOM_OK)
    {
        return status;
    }
    status = packed_field_target(vm, base, keys[2], &source, &right);
    if (status != ATOM_OK)
    {
        return status;
    }
    if (source.storage)
    {
        right = value_object(ATOM_PACKED, &source);
    }
    status = value_get(vm, right, keys[3], true, &argument);
    Op arithmetic = op == OP_RECORD_ADD ? OP_ADD : op == OP_RECORD_SUB ? OP_SUB : OP_MUL;
    if (status == ATOM_OK)
    {
        status = bytecode_binary(vm, arithmetic, previous, argument, &result);
    }
    return status == ATOM_OK ? value_set(vm, left, keys[1], result) : status;
}

AtomStatus vm_record_batch(AtomVM *vm, Frame *frame, unsigned iterator, unsigned item, unsigned count)
{
    if (vm->profile.enabled || vm->config.instruction_limit || !frame->iterators)
    {
        return ATOM_OK;
    }
    Iterator *iter = &frame->iterators[iterator];
    if (iter->mode != ATOM_ITER_GENERIC)
    {
        return ATOM_OK;
    }
    Packed first;
    size_t end, index = iter->index;
    if (!packed_record_span(iter->iterable, &first, &end) || index >= end)
    {
        return ATOM_OK;
    }

    const Prototype *proto = frame->function->prototype;
    size_t start = frame->pc;
    if (start + count + 3 >= proto->length)
    {
        return ATOM_OK;
    }
    const Word *loop = proto->code + start;
    if (op_of(loop[0]) != OP_NEXT_VALUE || b_of(loop[0]) != iterator || c_of(loop[0]) != item ||
        op_of(loop[1]) != OP_JFALSE || a_of(loop[0]) != a_of(loop[1]) || x_of(loop[1]) != start + count + 3 ||
        op_of(loop[2 + count]) != OP_JUMP || x_of(loop[2 + count]) != start)
    {
        return ATOM_OK;
    }

    struct
    {
        size_t left, right;
        Op op;
    } updates[RECORD_BATCH_MAX];
    unsigned char *base = first.storage->data + first.offset;
    AtomValue cursor = value_object(ATOM_PACKED, &first);
    for (unsigned i = 0; i < count; ++i)
    {
        Word word = loop[i + 2];
        Op op = op_of(word);
        if (op < OP_RECORD_ADD || op > OP_RECORD_MUL || a_of(word) != item)
        {
            return ATOM_OK;
        }
        AtomNativeRecordPair pair;
        if (!packed_record_pair(vm, cursor, proto->constants + x_of(word), &pair))
        {
            return ATOM_OK;
        }
        updates[i].op = op;
        updates[i].left = (size_t)(pair.left - base);
        updates[i].right = (size_t)(pair.right - base);
    }

    // Only the last item is visible after the loop. Allocate that view before modifying any records.
    AtomValue last;
    bool more = false;
    AtomStatus status = packed_next(vm, iter->iterable, index, &last, &more, NULL);
    if (status != ATOM_OK || !more)
    {
        return status;
    }
    size_t stride = first.layout->size;
    do
    {
        size_t length = end - index > 64 ? 64 : end - index;
        unsigned char *chunk = base + index * stride;
        /* Records occupy disjoint bytes. Preserve operation order within each record. */
        for (unsigned i = 0; i < count; ++i)
        {
            update_span(chunk + updates[i].left, chunk + updates[i].right, stride, length, updates[i].op);
        }
        index += length;
    } while (index < end && !atomic_load_explicit(&vm->interrupted, memory_order_relaxed));

    ((Packed *)last.as.object)->offset = first.offset + (index - 1) * stride;
    frame->regs[item] = last;
    iter->index = index;
    return ATOM_OK;
}
