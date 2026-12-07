#include "worker.h"
#include "bytecode/bytecode.h"
#include "packed/packed.h"

AtomStatus transfer_begin(AtomVM *from, AtomVM *to, Transfer *transfer)
{
    *transfer = (Transfer){ .source = from, .destination = to };
    HeapBudget *saved = to ? heap_enter(to->heap) : NULL;
    AtomStatus status = table_new(ATOM_DICT, &transfer->values);
    if (status == ATOM_OK)
    {
        status = table_new(ATOM_DICT, &transfer->cells);
    }
    if (to)
    {
        heap_enter(saved);
    }
    return status;
}

static AtomStatus clone_value(AtomVM *vm, Transfer *transfer, AtomValue value, unsigned depth, AtomValue *out);

static AtomStatus clone_table(AtomVM *vm, Transfer *transfer, AtomValue value, unsigned depth, AtomValue *out)
{
    AtomStatus status = table_new(value.type, out);
    if (status == ATOM_OK)
    {
        status = table_store(vm, transfer->values, value, *out);
    }
    Table *table = (Table *)value.as.object;
    for (size_t i = 0; status == ATOM_OK && i < table->length; ++i)
    {
        AtomValue item;
        status = clone_value(vm, transfer, table->items[i], depth + 1, &item);
        if (status == ATOM_OK)
        {
            status = table_append(vm, *out, item);
        }
    }
    const Entry *entries = table_ordered_entries(table);
    for (size_t i = 0; status == ATOM_OK && i < table->used; ++i)
    {
        AtomValue key, item;
        status = clone_value(vm, transfer, entries[i].key, depth + 1, &key);
        if (status == ATOM_OK)
        {
            status = clone_value(vm, transfer, entries[i].value, depth + 1, &item);
        }
        if (status == ATOM_OK)
        {
            status = table_store(vm, *out, key, item);
        }
    }
    return status;
}

static AtomStatus clone_cell(AtomVM *vm, Transfer *transfer, Cell *cell, unsigned depth, Cell **out)
{
    AtomValue key = value_object(ATOM_FUNCTION, cell), found;
    if (table_lookup(transfer->cells, key, &found))
    {
        *out = (Cell *)found.as.object;
        return ATOM_OK;
    }
    Cell *result = mem_alloc(sizeof(*result));
    if (!result)
    {
        return ATOM_NO_MEMORY;
    }
    AtomStatus status = table_store(vm, transfer->cells, key, value_object(ATOM_FUNCTION, result));
    if (status == ATOM_OK)
    {
        status = clone_value(vm, transfer, cell->value, depth + 1, &result->value);
    }
    if (status == ATOM_OK)
    {
        *out = result;
    }
    return status;
}

static AtomStatus
clone_function(AtomVM *vm, Transfer *transfer, AtomValue value, unsigned depth, AtomValue *out)
{
    Function *source = (Function *)value.as.object;
    if (source->program && source->program->interactive)
    {
        return atom_error(vm, "interactive closures cannot cross worker boundaries");
    }
    if (source->native)
    {
        return atom_error(vm, "native functions cannot cross worker boundaries");
    }
    if (source->capture_count > (SIZE_MAX - sizeof(Function)) / sizeof(*source->captures))
    {
        return ATOM_NO_MEMORY;
    }
    size_t bytes = sizeof(Function) + source->capture_count * sizeof(*source->captures);
    Function *function = mem_alloc(bytes);
    if (!function)
    {
        return ATOM_NO_MEMORY;
    }
    function->program = source->program;
    function->prototype = source->prototype;
    function->capture_count = source->capture_count;
    *out = value_object(ATOM_FUNCTION, function);
    AtomStatus status = table_store(vm, transfer->values, value, *out);
    if (source->target.type == ATOM_FUNCTION && status == ATOM_OK)
    {
        status = clone_value(vm, transfer, source->target, depth + 1, &function->target);
        if (status == ATOM_OK)
        {
            status = clone_value(vm, transfer, source->receiver, depth + 1, &function->receiver);
        }
    }
    for (size_t i = 0; status == ATOM_OK && i < source->capture_count; ++i)
    {
        status = clone_cell(vm, transfer, source->captures[i], depth + 1, &function->captures[i]);
    }
    return status;
}

static AtomStatus clone_value(AtomVM *vm, Transfer *transfer, AtomValue value, unsigned depth, AtomValue *out)
{
    if (depth > 256)
    {
        return atom_error(vm, "task value is nested too deeply");
    }
    switch (value.type)
    {
    case ATOM_NULL:
    case ATOM_BOOL:
    case ATOM_INT:
    case ATOM_UINT:
    case ATOM_FLOAT:
    case ATOM_CHAR:
    case ATOM_STRING:
    case ATOM_RANGE:
    case ATOM_TYPE:
    case ATOM_CHANNEL:
    case ATOM_LAYOUT:
        *out = value;
        return ATOM_OK;
    default:
        break;
    }
    if (value.type == VALUE_UNSET)
    {
        *out = value;
        return ATOM_OK;
    }
    if (table_lookup(transfer->values, value, out))
    {
        return ATOM_OK;
    }
    switch (value.type)
    {
    case ATOM_ARRAY:
    case ATOM_DICT:
    case ATOM_TABLE:
        return clone_table(vm, transfer, value, depth, out);
    case ATOM_FUNCTION:
        if (!transfer->destination)
        {
            return atom_error(vm, "channels accept data values and channel handles");
        }
        return clone_function(vm, transfer, value, depth, out);
    case ATOM_MODULE:
    {
        if (transfer->source && transfer->destination)
        {
            bool script = false;
            if (vm_transfer_module(transfer->source, transfer->destination, value, &script, out))
            {
                return ATOM_OK;
            }
            if (script)
            {
                return clone_table(vm, transfer, value, depth, out);
            }
        }
        return atom_error(vm, "module cannot cross this task boundary");
    }
    case ATOM_PACKED:
    {
        AtomStatus status = packed_copy(vm, value, out);
        return status == ATOM_OK ? table_store(vm, transfer->values, value, *out) : status;
    }
    default:
        return atom_error(vm, "value cannot cross a task boundary");
    }
}

AtomStatus transfer_value(AtomVM *vm, Transfer *transfer, AtomValue value, AtomValue *out)
{
    AtomVM *destination = transfer->destination;
    HeapBudget *saved = destination ? heap_enter(destination->heap) : NULL;
    AtomStatus status = clone_value(vm, transfer, value, 0, out);
    if (destination)
    {
        heap_enter(saved);
    }
    return status;
}
