#include "bytecode/bytecode.h"

static const char *const names[] = {
#define ATOM_MODULE(name, permission) #name,
#include "stdlib/catalog.h"
#undef ATOM_MODULE
};

static void imports(const AtomProgram *program, bool *needed)
{
    for (size_t i = 0; i < program->data->count; ++i)
    {
        const Prototype *function = program->data->functions[i];
        for (size_t pc = 0; pc < function->length; ++pc)
        {
            Instruction instruction = instruction_at(function, pc);
            if (instruction.op != OP_IMPORT)
            {
                continue;
            }
            const String *name = (const String *)function->constants[instruction.b].as.object;
            for (size_t j = 0; j < sizeof(names) / sizeof(*names); ++j)
            {
                if (!strcmp(name->bytes, names[j]))
                {
                    needed[j] = true;
                    break;
                }
            }
        }
    }
}

AtomStatus
aot_emit_registry(const AtomProgram *program, const AtomNativePackage *package, AtomWrite write, void *context)
{
    bool needed[sizeof(names) / sizeof(*names)] = { false };
    imports(program, needed);
    for (size_t i = 0; i < package->module_count; ++i)
    {
        imports(package->modules[i], needed);
    }
    Buffer source = { 0 };
    size_t index = 0;
#define ATOM_MODULE(name, permission) \
    if (needed[index++] && !buf_format(&source, "extern AtomStatus " #name "_module(AtomVM *);\n")) return ATOM_NO_MEMORY;
#include "stdlib/catalog.h"
#undef ATOM_MODULE
    if (!buf_format(&source,
                    "\nAtomStatus vm_register_stdlib(AtomVM *vm)\n{\n"
                    "    (void)vm;\n    AtomStatus status = ATOM_OK;\n"))
    {
        return ATOM_NO_MEMORY;
    }
    index = 0;
#define ATOM_MODULE(name, permission) \
    if (needed[index++] && !buf_format(&source, "    if (status == ATOM_OK) " \
        "status = atom_native_register_module(vm, \"" #name "\", " #name "_module, %u);\n", \
        (unsigned)(permission))) return ATOM_NO_MEMORY;
#include "stdlib/catalog.h"
#undef ATOM_MODULE
    if (!buf_format(&source, "    return status;\n}\n"))
    {
        return ATOM_NO_MEMORY;
    }
#ifdef ATOM_WITH_JIT
    if (!buf_format(&source,
                    "\nstruct Prototype;\n"
                    "void jit_free(AtomVM *vm) { (void)vm; }\n"
                    "AtomNativeEntry jit_entry(AtomVM *vm, const struct Prototype *code, bool backedge)\n"
                    "{\n    (void)vm; (void)code; (void)backedge;\n    return NULL;\n}\n"))
    {
        return ATOM_NO_MEMORY;
    }
#endif
    return write(context, source.data, source.length) ? ATOM_OK : ATOM_IO_ERROR;
}
