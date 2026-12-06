#include "frame.h"
#include "stack.h"

static Table *pair_storage(Frame *caller)
{
    Table *pair = caller->temporary_array;
    if (!pair)
    {
        AtomValue array;
        if (table_new(ATOM_ARRAY, &array) != ATOM_OK)
        {
            return NULL;
        }
        pair = (Table *)array.as.object;
        // The planned producer uses i64 parameters and only appends scalar values.
        pair->items = mem_atomic(2 * sizeof(*pair->items));
        if (!pair->items)
        {
            return NULL;
        }
        pair->capacity = 2;
        caller->temporary_array = pair;
    }
    pair->length = 0;
    return pair;
}

Table *vm_reuse_array_pair(AtomVM *vm, const Frame *frame)
{
    Frame *caller = frame->caller;
    if (!caller)
    {
        return NULL;
    }
    const Prototype *code = caller->function->prototype;
    if (!reuse_array_pair_at(code, caller->current) || vm->coroutine || vm->heap || mem_has_heap_limit())
    {
        return NULL;
    }
    AtomValue target = caller->regs[b_of(code->code[caller->current])];
    if (target.type != ATOM_FUNCTION || target.as.object != (const AtomObject *)frame->function)
    {
        return NULL;
    }
    for (unsigned i = 0; i < frame->function->prototype->parameters; ++i)
    {
        if (frame->regs[i].type != ATOM_INT)
        {
            return NULL;
        }
    }

    return pair_storage(caller);
}

// Speculate on a proven straight-line producer, then commit only scalar values.
bool vm_array_pair_leaf(AtomVM *vm, Frame *caller, const AtomValue *callee, unsigned argc, AtomValue *out)
{
    if (callee->type != ATOM_FUNCTION || vm->profile.enabled || vm->config.instruction_limit ||
        vm->depth >= vm->config.call_limit || vm->coroutine || vm->heap || mem_has_heap_limit() ||
        !vm_stack_available(vm))
    {
        return false;
    }

    const Function *fn = (const Function *)callee->as.object;
    const Prototype *proto = fn->prototype;
    if (!proto || fn->native || fn->target.type == ATOM_FUNCTION || !proto->array_pair_reserve ||
        proto->parameters != argc || proto->registers > 16)
    {
        return false;
    }
    AtomValue regs[16];
    unsigned initialized = 0;
    for (unsigned i = 0; i < argc; ++i)
    {
        if (callee[1 + i].type != ATOM_INT)
        {
            return false;
        }
        regs[i] = callee[1 + i];
        initialized |= 1u << i;
    }
    AtomValue items[2];
    unsigned count = 0;
    for (size_t pc = 0; pc < proto->length; ++pc)
    {
        Word word = proto->code[pc];
        unsigned a = a_of(word), b = b_of(word), c = c_of(word);
        Op op = op_of(word);
        if (op == OP_RETURN)
        {
            if (atomic_load_explicit(&vm->interrupted, memory_order_relaxed))
            {
                return false;
            }
            Table *pair = pair_storage(caller);
            if (!pair)
            {
                return false;
            }
            pair->items[0] = items[0];
            pair->items[1] = items[1];
            pair->length = 2;
            *out = value_object(ATOM_ARRAY, pair);
            return true;
        }
        switch (op)
        {
        case OP_ARRAY_RESERVE:
            continue;
        case OP_APPEND:
        case OP_MOVE:
        case OP_READ:
            if (!(initialized & (1u << b)))
            {
                return false;
            }
            if (op == OP_APPEND)
            {
                items[count++] = regs[b];
                continue;
            }
            regs[a] = regs[b];
            break;
        case OP_LOAD:
            regs[a] = proto->constants[x_of(word)];
            break;
        case OP_NULL:
            regs[a] = atom_null();
            break;
        default:
        {
            int64_t value;
            unsigned needed = (1u << b) | (1u << c);
            if ((initialized & needed) != needed || regs[b].type != ATOM_INT || regs[c].type != ATOM_INT ||
                !integer_arithmetic(op, regs[b].as.integer, regs[c].as.integer, &value))
            {
                return false;
            }
            regs[a] = atom_int(value);
            break;
        }
        }
        initialized |= 1u << a;
    }
    return false;
}

static bool leaf_execution_allowed(AtomVM *vm)
{
    return !vm->profile.enabled && !vm->config.instruction_limit && vm->depth < vm->config.call_limit &&
           !vm->coroutine && !vm->heap && !mem_has_heap_limit() && vm_stack_available(vm);
}

// Evaluate the proven bytecode in order and commit the result only after the final poll.
static bool
evaluate_scalar(AtomVM *vm, const Prototype *proto, const AtomValue *args, unsigned argc, AtomValue *result)
{
    AtomValue regs[16];
    unsigned initialized = 0;
    for (unsigned i = 0; i < argc; ++i)
    {
        if (args[i].type != ATOM_INT)
        {
            return false;
        }
        regs[i] = args[i];
        initialized |= 1u << i;
    }
    for (size_t pc = 0; pc < proto->length; ++pc)
    {
        Word word = proto->code[pc];
        unsigned a = a_of(word), b = b_of(word), c = c_of(word);
        Op op = op_of(word);
        switch (op)
        {
        case OP_RETURN:
            if (atomic_load_explicit(&vm->interrupted, memory_order_relaxed))
            {
                return false;
            }
            if (!(initialized & (1u << a)))
            {
                return false;
            }
            *result = regs[a];
            return true;
        case OP_MOVE:
        case OP_READ:
            if (!(initialized & (1u << b)))
            {
                return false;
            }
            regs[a] = regs[b];
            break;
        case OP_LOAD:
            regs[a] = proto->constants[x_of(word)];
            break;
        case OP_NULL:
            regs[a] = atom_null();
            break;
        default:
        {
            int64_t value;
            unsigned needed = (1u << b) | (1u << c);
            if ((initialized & needed) != needed || regs[b].type != ATOM_INT || regs[c].type != ATOM_INT ||
                !integer_arithmetic(op, regs[b].as.integer, regs[c].as.integer, &value))
            {
                return false;
            }
            regs[a] = atom_int(value);
            break;
        }
        }
        initialized |= 1u << a;
    }
    return false;
}

bool vm_scalar_leaf(AtomVM *vm, const Function *function, unsigned argc, const AtomValue *args, AtomValue *out)
{
    const Prototype *proto = function->prototype;
    return proto && (proto->native_flags & NATIVE_SCALAR_LEAF) && proto->parameters == argc &&
           !function->native && function->target.type != ATOM_FUNCTION && leaf_execution_allowed(vm) &&
           evaluate_scalar(vm, proto, args, argc, out);
}

void vm_sum_f64(AtomVM *vm, Iterator *iterator, AtomValue *sum, AtomValue *item)
{
    if (vm->profile.enabled || vm->config.instruction_limit || iterator->mode != ATOM_ITER_F64 ||
        sum->type != ATOM_FLOAT || !atom_iter_fast(iterator))
    {
        return;
    }

    size_t index = iterator->index;
    size_t end = *iterator->length;
    if (index >= end)
    {
        return;
    }

    const unsigned char *data = *iterator->data + iterator->offset;
    double total = sum->as.real, last;
    do
    {
        // The body only adds a primitive. Nothing in the batch can resize the buffer.
        size_t stop = end - index > 256 ? index + 256 : end;
        do
        {
            memcpy(&last, data + index * sizeof(last), sizeof(last));
            total += last;
        } while (++index < stop);
    } while (index < end && !atomic_load_explicit(&vm->interrupted, memory_order_relaxed));

    iterator->index = index;
    *sum = (AtomValue){ .type = ATOM_FLOAT, .as.real = total };
    *item = (AtomValue){ .type = ATOM_FLOAT, .representation = ATOM_F64_REPRESENTATION, .as.real = last };
}

static AtomStatus element_budget(AtomVM *vm)
{
    if (atomic_load_explicit(&vm->interrupted, memory_order_relaxed))
    {
        return ATOM_INTERRUPTED;
    }
    if (vm->config.instruction_limit)
    {
        if (!vm->remaining)
        {
            return ATOM_LIMIT;
        }
        --vm->remaining;
    }
    return ATOM_OK;
}

AtomStatus vm_spread(AtomVM *vm, AtomValue dest, AtomValue source)
{
    if (dest.type != ATOM_ARRAY && dest.type != ATOM_TABLE)
    {
        return atom_error(vm, "spreading requires a sequential destination");
    }
    if (value_table(source) && source.as.object == dest.as.object)
    {
        return atom_error(vm, "cannot spread a collection into itself");
    }
    if (dest.type == ATOM_TABLE && value_table(source))
    {
        Table *table = (Table *)source.as.object;
        for (size_t i = 0; i < table->length; ++i)
        {
            AtomStatus status = element_budget(vm);
            if (status == ATOM_OK)
            {
                status = table_append(vm, dest, table->items[i]);
            }
            if (status != ATOM_OK)
            {
                return status;
            }
        }
        const Entry *entries = table_ordered_entries(table);
        for (size_t i = 0; i < table->used; ++i)
        {
            Entry entry = entries[i];
            AtomStatus status = element_budget(vm);
            if (status == ATOM_OK)
            {
                status = table_store(vm, dest, entry.key, entry.value);
            }
            if (status != ATOM_OK)
            {
                return status;
            }
        }
        return ATOM_OK;
    }
    Iterator iter;
    AtomStatus status = iterator_begin(vm, source, &iter);
    while (status == ATOM_OK)
    {
        AtomValue key, item;
        bool more;
        status = iterator_next(vm, &iter, &key, &item, &more);
        if (status != ATOM_OK || !more)
        {
            break;
        }
        status = element_budget(vm);
        if (status == ATOM_OK)
        {
            status = table_append(vm, dest, item);
        }
    }
    return status;
}

AtomStatus vm_rest(AtomVM *vm, AtomValue source, size_t offset, AtomValue *out)
{
    if (source.type != ATOM_ARRAY && source.type != ATOM_TABLE)
    {
        return atom_error(vm, "rest destructuring requires a sequential collection");
    }
    Table *table = (Table *)source.as.object;
    if (offset > table->length)
    {
        return atom_error(vm, "too few values to destructure");
    }
    AtomStatus status = table_new(ATOM_ARRAY, out);
    for (size_t i = offset; status == ATOM_OK && i < table->length; ++i)
    {
        status = element_budget(vm);
        if (status == ATOM_OK)
        {
            status = table_append(vm, *out, table->items[i]);
        }
    }
    return status;
}

AtomStatus vm_join(AtomVM *vm, AtomValue list, AtomValue *out)
{
    if (list.type != ATOM_ARRAY)
    {
        return atom_error(vm, "text assembly requires an array");
    }
    Table *table = (Table *)list.as.object;
    char local[128];
    Buffer buffer = { .data = local, .capacity = sizeof(local) };
    size_t scalars = 0;
    for (size_t i = 0; i < table->length; ++i)
    {
        AtomValue part = table->items[i];
        if (part.type != ATOM_STRING)
        {
            return atom_error(vm, "text assembly requires strings");
        }
        String *string = (String *)part.as.object;
        if (!buf_write(&buffer, string->bytes, string->length))
        {
            return ATOM_NO_MEMORY;
        }
        scalars += string->scalars;
    }
    return value_string_known(buffer.data, buffer.length, scalars, out);
}
