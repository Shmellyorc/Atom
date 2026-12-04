#include "modules.h"
#include "vm/frame.h"
#include <math.h>

static AtomStatus gather(AtomVM *vm, AtomValue input, AtomValue *out)
{
    AtomStatus status = table_new(ATOM_ARRAY, out);
    return status == ATOM_OK ? vm_spread(vm, *out, input) : status;
}

static AtomStatus sort(AtomVM *vm, void *ctx, size_t count, const AtomValue *args, AtomValue *out)
{
    (void)ctx;
    if (count < 1 || count > 2 || (count == 2 && args[1].type != ATOM_FUNCTION))
    {
        return atom_error(vm, "collection.sort expects a collection and optional comparator");
    }
    AtomStatus status = gather(vm, args[0], out);
    if (status != ATOM_OK)
    {
        return status;
    }
    Table *array = (Table *)out->as.object;
    size_t length = array->length;
    if (length < 2)
    {
        return ATOM_OK;
    }
    AtomValue *target = mem_alloc(length * sizeof(*target));
    if (!target)
    {
        return ATOM_NO_MEMORY;
    }
    AtomValue *source = array->items;
    for (size_t width = 1; width < length; width = width >= length / 2 + length % 2 ? length : width * 2)
    {
        for (size_t start = 0; start < length;)
        {
            size_t mid = length - start < width ? length : start + width;
            size_t end = length - mid < width ? length : mid + width;
            size_t i = start, j = mid, k = start;
            while (i < mid && j < end)
            {
                int order;
                if (count == 2)
                {
                    AtomValue pair[] = { source[i], source[j] }, result;
                    status = vm_execute(vm, args[1], 2, pair, &result);
                    if (status != ATOM_OK)
                    {
                        return status;
                    }
                    if (!value_compare(result, atom_int(0), &order))
                    {
                        return atom_error(vm, "sort comparator must return an ordered number");
                    }
                }
                else if (!value_compare(source[i], source[j], &order))
                {
                    return atom_error(vm, "sort requires comparable values or a comparator");
                }
                target[k++] = order <= 0 ? source[i++] : source[j++];
            }
            while (i < mid)
            {
                target[k++] = source[i++];
            }
            while (j < end)
            {
                target[k++] = source[j++];
            }
            start = end;
        }
        AtomValue *scratch = source;
        source = target;
        target = scratch;
    }
    if (array->items != source)
    {
        array->items = source;
        array->capacity = length;
    }
    return ATOM_OK;
}

static AtomStatus reverse(AtomVM *vm, void *ctx, size_t count, const AtomValue *args, AtomValue *out)
{
    (void)ctx;
    if (count != 1)
    {
        return atom_error(vm, "collection.reverse expects a collection");
    }
    AtomStatus status = gather(vm, args[0], out);
    if (status != ATOM_OK)
    {
        return status;
    }
    Table *array = (Table *)out->as.object;
    for (size_t i = 0; i < array->length / 2; ++i)
    {
        size_t j = array->length - 1 - i;
        AtomValue saved = array->items[i];
        array->items[i] = array->items[j];
        array->items[j] = saved;
    }
    return ATOM_OK;
}

static AtomStatus transform(AtomVM *vm, void *ctx, size_t count, const AtomValue *args, AtomValue *out)
{
    char mode = *(const char *)ctx;
    if (count != (mode == 'r' ? 3u : 2u) || args[1].type != ATOM_FUNCTION)
    {
        return atom_error(vm, "expected a collection and function, with an initial value for reduce");
    }
    Iterator iter;
    AtomStatus status = iterator_begin(vm, args[0], &iter);
    if (status != ATOM_OK)
    {
        return status;
    }
    if (mode == 'r')
    {
        *out = args[2];
    }
    else
    {
        status = table_new(ATOM_ARRAY, out);
    }
    while (status == ATOM_OK)
    {
        AtomValue key, value, result;
        bool more;
        status = iterator_next(vm, &iter, &key, &value, &more);
        if (status != ATOM_OK || !more)
        {
            break;
        }
        if (mode == 'r')
        {
            AtomValue pair[] = { *out, value };
            status = vm_execute(vm, args[1], 2, pair, out);
        }
        else
        {
            status = vm_execute(vm, args[1], 1, &value, &result);
            if (status == ATOM_OK && (mode == 'm' || value_truth(result)))
            {
                status = table_append(vm, *out, mode == 'm' ? result : value);
            }
        }
    }
    return status;
}

static AtomStatus projection(AtomVM *vm, void *ctx, size_t count, const AtomValue *args, AtomValue *out)
{
    if (count != 1)
    {
        return atom_error(vm, "expected one collection");
    }
    Iterator iter;
    AtomStatus status = iterator_begin(vm, args[0], &iter);
    if (status == ATOM_OK)
    {
        status = table_new(ATOM_ARRAY, out);
    }
    while (status == ATOM_OK)
    {
        AtomValue key, value;
        bool more;
        status = iterator_next(vm, &iter, &key, &value, &more);
        if (status != ATOM_OK || !more)
        {
            break;
        }
        status = table_append(vm, *out, ctx ? key : value);
    }
    return status;
}

static AtomStatus contains(AtomVM *vm, void *ctx, size_t count, const AtomValue *args, AtomValue *out)
{
    (void)ctx;
    if (count != 2)
    {
        return atom_error(vm, "collection.contains expects a collection and key");
    }
    if (value_table(args[0]))
    {
        AtomValue ignored;
        *out = atom_bool(table_lookup(args[0], args[1], &ignored));
        return ATOM_OK;
    }
    return atom_error(vm, "collection.contains requires an array, dictionary, table, or module");
}

static AtomStatus unique(AtomVM *vm, void *ctx, size_t count, const AtomValue *args, AtomValue *out)
{
    (void)ctx;
    if (count != 1)
    {
        return atom_error(vm, "collection.unique expects one collection");
    }
    Iterator iter;
    AtomValue seen;
    AtomStatus status = iterator_begin(vm, args[0], &iter);
    if (status == ATOM_OK)
    {
        status = table_new(ATOM_ARRAY, out);
    }
    if (status == ATOM_OK)
    {
        status = table_new(ATOM_DICT, &seen);
    }
    while (status == ATOM_OK)
    {
        AtomValue key, value;
        bool more;
        status = iterator_next(vm, &iter, &key, &value, &more);
        if (status != ATOM_OK || !more)
        {
            break;
        }
        bool nan = value.type == ATOM_FLOAT && isnan(value.as.real);
        if (!nan)
        {
            if (table_lookup(seen, value, &key))
            {
                continue;
            }
            status = table_store(vm, seen, value, atom_bool(true));
        }
        if (status == ATOM_OK)
        {
            status = table_append(vm, *out, value);
        }
    }
    return status;
}

static AtomStatus merge(AtomVM *vm, void *ctx, size_t count, const AtomValue *args, AtomValue *out)
{
    (void)ctx;
    if (count < 2)
    {
        return atom_error(vm, "collection.merge expects two or more collections");
    }
    AtomType type = args[0].type;
    for (size_t i = 0; i < count; ++i)
    {
        if (args[i].type != ATOM_ARRAY && args[i].type != ATOM_DICT && args[i].type != ATOM_TABLE)
        {
            return atom_error(vm, "merge requires arrays, dictionaries, or tables");
        }
        if (args[i].type != type)
        {
            type = ATOM_TABLE;
        }
    }
    AtomStatus status = table_new(type, out);
    for (size_t i = 0; status == ATOM_OK && i < count; ++i)
    {
        if (type == ATOM_DICT)
        {
            AtomValue key, value;
            size_t index = 0;
            while (status == ATOM_OK && table_next(args[i], &index, &key, &value))
            {
                status = table_store(vm, *out, key, value);
            }
        }
        else
        {
            status = vm_spread(vm, *out, args[i]);
        }
    }
    return status;
}

AtomStatus collection_module(AtomVM *vm)
{
    static const NativeEntry entries[] = {
        { "sort", sort, NULL },         { "reverse", reverse, NULL },   { "map", transform, "m" },
        { "filter", transform, "f" },   { "reduce", transform, "r" },   { "merge", merge, NULL },
        { "keys", projection, "keys" }, { "values", projection, NULL }, { "contains", contains, NULL },
        { "unique", unique, NULL },
    };
    AtomValue module;
    AtomStatus status = table_new(ATOM_DICT, &module);
    if (status == ATOM_OK)
    {
        status = module_functions(vm, module, entries, sizeof(entries) / sizeof(*entries));
    }
    return status == ATOM_OK ? atom_register_module(vm, "collection", module) : status;
}
