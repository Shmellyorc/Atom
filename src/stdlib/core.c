#include "modules.h"
#include "task/coroutine.h"
#include "packed/packed.h"
#include "bytecode/bytecode.h"

#ifdef ATOM_WITH_UV
#include "file.h"
#include "net/net.h"
#include "task/worker.h"
#endif

#define NATIVE(name) static AtomStatus name(AtomVM *vm, void *context, size_t count, \
                                          const AtomValue *args, AtomValue *out)

NATIVE(core_print)
{
    (void)context;
    *out = atom_null();
    if (!vm->config.write)
    {
        return atom_error(vm, "console output is disabled by the host");
    }
    Buffer line = { 0 };
    for (size_t i = 0; i < count; ++i)
    {
        if (i && !buf_write(&line, " ", 1))
        {
            return ATOM_NO_MEMORY;
        }
        AtomStatus status = value_repr(args[i], &line);
        if (status != ATOM_OK)
        {
            return status;
        }
    }
    if (!buf_write(&line, "\n", 1))
    {
        return ATOM_NO_MEMORY;
    }
    if (!vm->config.write(vm->config.write_context, line.data, line.length))
    {
        return vm_fail(vm, ATOM_IO_ERROR, NULL, (Location){ 0 }, "console write failed");
    }
    return ATOM_OK;
}

NATIVE(core_count)
{
    (void)context;
    if (count != 1)
    {
        return atom_error(vm, "count expects one value");
    }
    return value_count(vm, args[0], out);
}

NATIVE(core_get)
{
    (void)context;
    if (count < 2 || count > 3)
    {
        return atom_error(vm, "get expects a value, key, and optional default");
    }
    if (count == 3 && value_table(args[0]))
    {
        if (!table_lookup(args[0], args[1], out))
        {
            *out = args[2];
        }
        return ATOM_OK;
    }
    if (count == 3)
    {
        return atom_error(vm, "a default requires a collection");
    }
    return value_get(vm, args[0], args[1], false, out);
}

NATIVE(core_set)
{
    (void)context;
    if (count != 3)
    {
        return atom_error(vm, "set expects a collection, key, and value");
    }
    AtomStatus status = value_set(vm, args[0], args[1], args[2]);
    if (status == ATOM_OK)
    {
        *out = args[2];
    }
    return status;
}

NATIVE(core_add)
{
    (void)context;
    if (count == 2)
    {
        if (args[0].type == ATOM_STRING || args[0].type == ATOM_CHAR)
        {
            return bytecode_binary(vm, OP_ADD, args[0], args[1], out);
        }
        AtomStatus status = value_add(vm, args[0], args[1]);
        if (status == ATOM_OK)
        {
            *out = args[0];
        }
        return status;
    }
    if (count == 3)
    {
        if (args[0].type == ATOM_ARRAY)
        {
            Table *table = (Table *)args[0].as.object;
            if (args[1].type != ATOM_INT || args[1].as.integer < 0 ||
                (uint64_t)args[1].as.integer > table->length)
            {
                return atom_error(vm, "array insertion index is out of bounds");
            }
            size_t index = (size_t)args[1].as.integer;
            AtomStatus status = table_append(vm, args[0], args[2]);
            if (status != ATOM_OK)
            {
                return status;
            }
            memmove(table->items + index + 1,
                    table->items + index,
                    (table->length - index - 1) * sizeof(*table->items));
            table->items[index] = args[2];
        }
        else
        {
            AtomStatus status = value_set(vm, args[0], args[1], args[2]);
            if (status != ATOM_OK)
            {
                return status;
            }
        }
        *out = args[0];
        return ATOM_OK;
    }
    return atom_error(vm, "add expects a collection and value, with an optional key");
}

NATIVE(core_remove)
{
    (void)context;
    if (count == 2 && args[0].type == ATOM_PACKED)
    {
        return packed_remove(vm, args[0], args[1], out);
    }
    if (count != 2 || !value_table(args[0]) || args[0].type == ATOM_MODULE)
    {
        return atom_error(vm, "remove expects a collection and key");
    }
    return table_delete(vm, args[0], args[1], out);
}

NATIVE(core_clear)
{
    (void)context;
    if (count != 1)
    {
        return atom_error(vm, "clear expects one collection");
    }
    if (args[0].type == ATOM_STRING || args[0].type == ATOM_CHAR)
    {
        return atom_string("", 0, out);
    }
    if (args[0].type == ATOM_PACKED)
    {
        AtomStatus status = packed_clear(vm, args[0]);
        if (status == ATOM_OK)
        {
            *out = args[0];
        }
        return status;
    }
    if (!value_table(args[0]) || args[0].type == ATOM_MODULE)
    {
        return atom_error(vm, "clear expects a mutable collection");
    }
    table_clear(args[0]);
    *out = args[0];
    return ATOM_OK;
}

NATIVE(core_find)
{
    (void)context;
    if (count != 2)
    {
        return atom_error(vm, "find expects a collection and value");
    }
    Iterator iter;
    AtomStatus status = iterator_begin(vm, args[0], &iter);
    *out = atom_null();
    while (status == ATOM_OK)
    {
        AtomValue key, value;
        bool more;
        status = iterator_next(vm, &iter, &key, &value, &more);
        if (status != ATOM_OK || !more)
        {
            break;
        }
        if (value_equal(value, args[1]))
        {
            *out = key;
            break;
        }
    }
    return status;
}

static AtomStatus
copy_value(AtomVM *vm, AtomValue input, bool deep, AtomValue seen, unsigned depth, AtomValue *out)
{
    if (input.type == ATOM_PACKED)
    {
        if (deep && table_lookup(seen, input, out))
        {
            return ATOM_OK;
        }
        AtomStatus status = packed_copy(vm, input, out);
        if (status == ATOM_OK && deep)
        {
            status = table_store(vm, seen, input, *out);
        }
        return status;
    }
    if (!value_table(input) || input.type == ATOM_MODULE)
    {
        *out = input;
        return ATOM_OK;
    }
    if (deep && table_lookup(seen, input, out))
    {
        return ATOM_OK;
    }
    if (depth > 256)
    {
        return atom_error(vm, "collection copy is nested too deeply");
    }
    AtomStatus status = table_new(input.type, out);
    if (status == ATOM_OK && deep)
    {
        status = table_store(vm, seen, input, *out);
    }
    if (status != ATOM_OK)
    {
        return status;
    }
    Table *table = (Table *)input.as.object;
    for (size_t i = 0; i < table->length; ++i)
    {
        AtomValue value = table->items[i];
        if (deep)
        {
            status = copy_value(vm, value, true, seen, depth + 1, &value);
        }
        if (status == ATOM_OK)
        {
            status = table_append(vm, *out, value);
        }
        if (status != ATOM_OK)
        {
            return status;
        }
    }
    const Entry *entries = table_ordered_entries(table);
    for (size_t i = 0; i < table->used; ++i)
    {
        AtomValue key = entries[i].key, value = entries[i].value;
        if (deep)
        {
            status = copy_value(vm, key, true, seen, depth + 1, &key);
        }
        if (status == ATOM_OK && deep)
        {
            status = copy_value(vm, value, true, seen, depth + 1, &value);
        }
        if (status == ATOM_OK)
        {
            status = table_store(vm, *out, key, value);
        }
        if (status != ATOM_OK)
        {
            return status;
        }
    }
    return ATOM_OK;
}

NATIVE(core_copy)
{
    (void)context;
    if (count < 1 || count > 2 || (count == 2 && args[1].type != ATOM_BOOL))
    {
        return atom_error(vm, "copy expects a value and optional boolean for deep copying");
    }
    bool deep = count == 2 && args[1].as.boolean;
    AtomValue seen = atom_null();
    AtomStatus status = deep ? table_new(ATOM_DICT, &seen) : ATOM_OK;
    return status == ATOM_OK ? copy_value(vm, args[0], deep, seen, 0, out) : status;
}

NATIVE(core_assert)
{
    (void)context;
    if (count < 1 || count > 2)
    {
        return atom_error(vm, "assert expects a value and optional error");
    }
    if (!value_truth(args[0]))
    {
        return count == 2 ? vm_raise(vm, args[1]) : atom_error(vm, "assertion failed");
    }
    *out = args[0];
    return ATOM_OK;
}

NATIVE(core_type)
{
    (void)context;
    if (count != 1)
    {
        return atom_error(vm, "type expects one value");
    }
    *out = value_descriptor(args[0]);
    return ATOM_OK;
}

NATIVE(core_convert)
{
    (void)context;
    if (count != 2 || args[0].type != ATOM_TYPE || args[0].as.unsigned_integer >= D_COUNT)
    {
        return atom_error(vm, "convert expects a type descriptor and value");
    }
    return value_convert(vm, (Descriptor)args[0].as.unsigned_integer, args[1], out);
}

NATIVE(core_create)
{
    (void)context;
    if (count >= 2 && args[0].type == ATOM_TYPE && args[0].as.unsigned_integer == D_COROUTINE)
    {
        return coroutine_create(vm, args[1], count - 2, args + 2, out);
    }
    if (count < 1 || count > 2 ||
        (args[0].type != ATOM_TYPE && args[0].type != ATOM_DICT && args[0].type != ATOM_LAYOUT))
    {
        return atom_error(vm, "create expects a descriptor or layout and optional count");
    }
    if (count == 2)
    {
        if (args[1].type != ATOM_INT || args[1].as.integer < 0 || (uint64_t)args[1].as.integer > SIZE_MAX)
        {
            return atom_error(vm, "packed count must be a nonnegative integer");
        }
        return packed_create(vm, args[0], true, (size_t)args[1].as.integer, out);
    }
    if (args[0].type != ATOM_TYPE || args[0].as.unsigned_integer <= D_CHAR)
    {
        return packed_create(vm, args[0], false, 1, out);
    }
    switch (args[0].as.unsigned_integer)
    {
    case D_ARRAY:
        return table_new(ATOM_ARRAY, out);
    case D_DICT:
        return table_new(ATOM_DICT, out);
    case D_TABLE:
        return table_new(ATOM_TABLE, out);
    default:
        return atom_error(vm, "descriptor cannot create a collection");
    }
}

#ifdef ATOM_WITH_UV
NATIVE(core_read)
{
    if (count && args[0].type == ATOM_SOCKET)
    {
        return vm->read_socket ? vm->read_socket(vm, count, args, out)
                               : atom_error(vm, "expected an open socket owned by the VM");
    }
    if (count && args[0].type == ATOM_CHANNEL)
    {
        uint64_t timeout = UINT64_MAX;
        if (count > 2)
        {
            return atom_error(vm, "channel read expects an optional timeout");
        }
        AtomStatus status = count == 2 ? task_duration(vm, args[1], &timeout) : ATOM_OK;
        bool open;
        return status == ATOM_OK ? channel_receive(vm, args[0], timeout, out, &open) : status;
    }
    return core_read_file(vm, context, count, args, out);
}

NATIVE(core_write)
{
    if (count && args[0].type == ATOM_SOCKET)
    {
        return vm->write_socket ? vm->write_socket(vm, count, args, out)
                                : atom_error(vm, "expected an open socket owned by the VM");
    }
    if (count && args[0].type == ATOM_CHANNEL)
    {
        uint64_t timeout = UINT64_MAX;
        if (count < 2 || count > 3)
        {
            return atom_error(vm, "channel write expects a message and optional timeout");
        }
        AtomStatus status = count == 3 ? task_duration(vm, args[2], &timeout) : ATOM_OK;
        if (status == ATOM_OK)
        {
            status = channel_send(vm, args[0], args[1], timeout);
        }
        if (status == ATOM_OK)
        {
            *out = atom_bool(true);
        }
        return status;
    }
    return core_write_file(vm, context, count, args, out);
}
#endif

AtomStatus vm_register_core(AtomVM *vm)
{
    static const NativeEntry entries[] = {
        { "get", core_get, NULL },         { "set", core_set, NULL },     { "add", core_add, NULL },
        { "remove", core_remove, NULL },   { "find", core_find, NULL },   { "count", core_count, NULL },
        { "copy", core_copy, NULL },       { "clear", core_clear, NULL }, { "create", core_create, NULL },
        { "convert", core_convert, NULL }, { "type", core_type, NULL },   { "print", core_print, NULL },
        { "assert", core_assert, NULL },
    };
    AtomStatus status = module_functions(vm, vm->builtins, entries, sizeof(entries) / sizeof(*entries));
#ifdef ATOM_WITH_UV
    if (status == ATOM_OK)
    {
        status = atom_register(vm, "read", core_read, NULL);
        if (status == ATOM_OK)
        {
            status = atom_register(vm, "write", core_write, NULL);
        }
    }
#endif
    for (unsigned i = 0; i < D_COUNT && status == ATOM_OK; ++i)
    {
        if (i == D_TYPE || i == D_NULL)
        {
            continue;
        }
        status = module_value(vm, vm->builtins, descriptor_names[i], value_type((Descriptor)i));
    }
    return status;
}
