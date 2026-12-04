#include "modules.h"

AtomStatus module_text(AtomVM *vm, AtomValue module, const char *name, const char *text)
{
    AtomValue value;
    AtomStatus status = atom_string(text, strlen(text), &value);
    return status == ATOM_OK ? module_value(vm, module, name, value) : status;
}

AtomStatus module_value(AtomVM *vm, AtomValue module, const char *name, AtomValue value)
{
    AtomValue key;
    AtomStatus status = atom_string(name, strlen(name), &key);
    return status == ATOM_OK ? table_store(vm, module, key, value) : status;
}

AtomStatus module_functions(AtomVM *vm, AtomValue module, const NativeEntry *entries, size_t count)
{
    for (size_t i = 0; i < count; ++i)
    {
        AtomValue function;
        AtomStatus status = vm_native(entries[i].function, entries[i].context, &function);
        if (status == ATOM_OK)
        {
            status = module_value(vm, module, entries[i].name, function);
        }
        if (status != ATOM_OK)
        {
            return status;
        }
    }
    return ATOM_OK;
}

static bool requested(const AtomVM *vm, const char *name)
{
    if (!vm->config.modules)
    {
        return true;
    }
    for (size_t i = 0; i < vm->config.module_count; ++i)
    {
        if (!strcmp(vm->config.modules[i], name))
        {
            return true;
        }
    }
    return false;
}

AtomStatus
atom_native_register_module(AtomVM *vm, const char *name, AtomNativeModuleInit initialize, unsigned permission)
{
    if (!requested(vm, name) || (permission == ATOM_MODULE_RESOURCES && !vm->config.load_resource) ||
        (permission == ATOM_MODULE_FILES && !vm->config.allow_files) ||
        (permission == ATOM_MODULE_NETWORK && !vm->config.allow_network) ||
        (permission == ATOM_MODULE_FFI && !vm->config.allow_ffi))
    {
        return ATOM_OK;
    }
    return initialize(vm);
}
