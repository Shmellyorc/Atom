#include <atom_extension.h>

static AtomStatus repeat(AtomVM *vm, void *context, size_t argc, const AtomValue *args, AtomValue *out)
{
    const AtomExtensionAPI *api = context;
    if (argc != 2 || args[1].type != ATOM_INT || args[1].as.integer < 0 || args[1].as.integer > 10000)
    {
        return api->error(vm, "repeat expects a value and a count from 0 through 10000");
    }
    AtomStatus status = api->array(out);
    for (int64_t i = 0; status == ATOM_OK && i < args[1].as.integer; ++i)
    {
        status = api->append(vm, *out, args[0]);
    }
    return status;
}

ATOM_EXTENSION_EXPORT AtomStatus atom_extension_v1(const AtomExtension *extension)
{
    return extension->function(extension->context, "repeat", repeat, (void *)extension->api);
}
