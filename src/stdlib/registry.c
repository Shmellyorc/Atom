#include "modules.h"

AtomStatus vm_register_stdlib(AtomVM *vm)
{
    AtomStatus status = ATOM_OK;
#define ATOM_MODULE(name, permission) \
    if (status == ATOM_OK) status = atom_native_register_module(vm, #name, name##_module, permission);
#include "catalog.h"
#undef ATOM_MODULE
    return status;
}
