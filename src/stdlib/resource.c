#include "bytes.h"

static AtomStatus read_resource(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    (void)ctx;
    const char *name;
    size_t name_length;
    if (argc != 1 || !atom_string_bytes(argv[0], &name, &name_length) || !name_length ||
        memchr(name, 0, name_length))
    {
        return atom_error(vm, "resource.read expects a resource name");
    }
    const void *bytes;
    size_t length;
    if (!vm->config.load_resource(vm->config.resource_context, name, &bytes, &length) || (length && !bytes))
    {
        return atom_error(vm, "application resource was not found");
    }
    return bytes_copy(vm, bytes, length, out);
}

AtomStatus resource_module(AtomVM *vm)
{
    static const NativeEntry entries[] = { { "read", read_resource, NULL } };
    AtomValue module;
    AtomStatus status = table_new(ATOM_DICT, &module);
    if (status == ATOM_OK)
    {
        status = module_functions(vm, module, entries, 1);
    }
    return status == ATOM_OK ? atom_register_module(vm, "resource", module) : status;
}
