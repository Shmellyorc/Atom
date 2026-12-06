#include "frame.h"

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

    Table *pair = caller->temporary_array;
    if (!pair)
    {
        AtomValue array;
        if (table_new(ATOM_ARRAY, &array) != ATOM_OK)
        {
            return NULL;
        }
        pair = (Table *)array.as.object;
        // The producer starts with i64 parameters and can only append scalar values.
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
