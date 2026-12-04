#include "modules.h"
#include <math.h>
#include <yyjson.h>

#define JSON_DEPTH 256

static AtomStatus from_json(AtomVM *vm, yyjson_val *node, unsigned depth, AtomValue *out)
{
    if (depth >= JSON_DEPTH)
    {
        return atom_error(vm, "JSON nesting limit exceeded");
    }
    if (yyjson_is_null(node))
    {
        *out = atom_null();
    }
    else if (yyjson_is_bool(node))
    {
        *out = atom_bool(yyjson_get_bool(node));
    }
    else if (yyjson_is_sint(node))
    {
        *out = atom_int(yyjson_get_sint(node));
    }
    else if (yyjson_is_uint(node))
    {
        uint64_t integer = yyjson_get_uint(node);
        *out = integer <= INT64_MAX ? atom_int((int64_t)integer) : atom_uint(integer);
    }
    else if (yyjson_is_real(node))
    {
        *out = atom_float(yyjson_get_real(node));
    }
    else if (yyjson_is_str(node))
    {
        return atom_string(yyjson_get_str(node), yyjson_get_len(node), out);
    }
    else if (yyjson_is_arr(node))
    {
        AtomStatus status = table_array_reserve(yyjson_arr_size(node), out);
        yyjson_arr_iter iterator = yyjson_arr_iter_with(node);
        yyjson_val *element;
        while (status == ATOM_OK && (element = yyjson_arr_iter_next(&iterator)))
        {
            AtomValue child;
            status = from_json(vm, element, depth + 1, &child);
            if (status == ATOM_OK)
            {
                status = table_append(vm, *out, child);
            }
        }
        return status;
    }
    else if (yyjson_is_obj(node))
    {
        AtomStatus status = table_new(ATOM_DICT, out);
        yyjson_obj_iter iterator = yyjson_obj_iter_with(node);
        yyjson_val *member;
        while (status == ATOM_OK && (member = yyjson_obj_iter_next(&iterator)))
        {
            AtomValue key;
            status = atom_string(yyjson_get_str(member), yyjson_get_len(member), &key);
            AtomValue *slot;
            if (status == ATOM_OK)
            {
                status = table_insert_text(*out, key, &slot);
            }
            if (status == ATOM_OK)
            {
                if (!slot)
                {
                    return atom_error(vm, "duplicate JSON object key");
                }
                status = from_json(vm, yyjson_obj_iter_get_val(member), depth + 1, slot);
            }
        }
        return status;
    }
    else
    {
        return atom_error(vm, "invalid JSON value");
    }
    return ATOM_OK;
}

static AtomStatus to_json(AtomVM *vm,
                          yyjson_mut_doc *doc,
                          AtomValue input,
                          AtomObject **parents,
                          unsigned depth,
                          yyjson_mut_val **out)
{
    if (depth >= JSON_DEPTH)
    {
        return atom_error(vm, "JSON nesting limit exceeded");
    }
    switch (input.type)
    {
    case ATOM_NULL:
        *out = yyjson_mut_null(doc);
        break;
    case ATOM_BOOL:
        *out = yyjson_mut_bool(doc, input.as.boolean);
        break;
    case ATOM_INT:
        *out = yyjson_mut_sint(doc, input.as.integer);
        break;
    case ATOM_UINT:
        *out = yyjson_mut_uint(doc, input.as.unsigned_integer);
        break;
    case ATOM_FLOAT:
        if (!isfinite(input.as.real))
        {
            return atom_error(vm, "JSON numbers must be finite");
        }
        *out = yyjson_mut_real(doc, input.as.real);
        break;
    case ATOM_CHAR:
    case ATOM_STRING:
    {
        char scratch[4];
        const char *bytes;
        size_t length;
        if (!value_bytes(input, scratch, &bytes, &length))
        {
            return ATOM_RUNTIME_ERROR;
        }
        *out = yyjson_mut_strncpy(doc, bytes, length);
        break;
    }
    case ATOM_ARRAY:
    case ATOM_DICT:
    {
        for (unsigned i = 0; i < depth; ++i)
        {
            if (parents[i] == input.as.object)
            {
                return atom_error(vm, "JSON cannot represent a cycle");
            }
        }
        parents[depth] = input.as.object;
        bool array = input.type == ATOM_ARRAY;
        *out = array ? yyjson_mut_arr(doc) : yyjson_mut_obj(doc);
        if (!*out)
        {
            return ATOM_NO_MEMORY;
        }
        AtomValue key, child;
        size_t index = 0;
        while (table_next(input, &index, &key, &child))
        {
            yyjson_mut_val *element;
            AtomStatus status = to_json(vm, doc, child, parents, depth + 1, &element);
            if (status != ATOM_OK)
            {
                return status;
            }
            if (array)
            {
                if (!yyjson_mut_arr_append(*out, element))
                {
                    return ATOM_NO_MEMORY;
                }
            }
            else
            {
                char scratch[4];
                const char *bytes;
                size_t length;
                if (!value_bytes(key, scratch, &bytes, &length))
                {
                    return atom_error(vm, "JSON object keys must be text");
                }
                yyjson_mut_val *member = yyjson_mut_strncpy(doc, bytes, length);
                if (!member || !yyjson_mut_obj_add(*out, member, element))
                {
                    return ATOM_NO_MEMORY;
                }
            }
        }
        break;
    }
    default:
        return vm_fail(
            vm, ATOM_RUNTIME_ERROR, NULL, (Location){ 0 }, "JSON cannot represent %s", value_name(input));
    }
    return *out ? ATOM_OK : ATOM_NO_MEMORY;
}

static AtomStatus decode(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    (void)ctx;
    char scratch[4];
    const char *bytes;
    size_t length;
    if (argc != 1 || !value_bytes(argv[0], scratch, &bytes, &length))
    {
        return atom_error(vm, "json.decode expects text");
    }
    yyjson_read_err error;
    yyjson_doc *doc = yyjson_read_opts((char *)bytes, length, YYJSON_READ_NOFLAG, NULL, &error);
    if (!doc)
    {
        return vm_fail(
            vm, ATOM_RUNTIME_ERROR, NULL, (Location){ 0 }, "JSON at byte %zu: %s", error.pos, error.msg);
    }
    AtomStatus status = from_json(vm, yyjson_doc_get_root(doc), 0, out);
    yyjson_doc_free(doc);
    return status;
}

static AtomStatus encode(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    (void)ctx;
    if (argc < 1 || argc > 2 || (argc == 2 && argv[1].type != ATOM_BOOL))
    {
        return atom_error(vm, "json.encode expects a value and optional pretty-print boolean");
    }
    yyjson_mut_doc *doc = yyjson_mut_doc_new(NULL);
    if (!doc)
    {
        return ATOM_NO_MEMORY;
    }
    AtomObject *parents[JSON_DEPTH];
    yyjson_mut_val *root;
    AtomStatus status = to_json(vm, doc, argv[0], parents, 0, &root);
    if (status == ATOM_OK)
    {
        yyjson_mut_doc_set_root(doc, root);
        size_t length;
        yyjson_write_flag flags = argc == 2 && argv[1].as.boolean ? YYJSON_WRITE_PRETTY : YYJSON_WRITE_NOFLAG;
        char *text = yyjson_mut_write(doc, flags, &length);
        status = text ? atom_string(text, length, out) : ATOM_NO_MEMORY;
        free(text);
    }
    yyjson_mut_doc_free(doc);
    return status;
}

AtomStatus json_module(AtomVM *vm)
{
    static const NativeEntry entries[] = { { "encode", encode, NULL }, { "decode", decode, NULL } };
    AtomValue module;
    AtomStatus status = table_new(ATOM_DICT, &module);
    if (status == ATOM_OK)
    {
        status = module_functions(vm, module, entries, sizeof(entries) / sizeof(*entries));
    }
    return status == ATOM_OK ? atom_register_module(vm, "json", module) : status;
}
