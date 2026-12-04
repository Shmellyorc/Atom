#include "frame.h"

struct Module
{
    Module *next;
    const char *name;
    AtomValue exports;
    bool file, loading;
};

static Module *find_module(const AtomVM *vm, const char *name, bool file)
{
    for (Module *module = vm->modules; module; module = module->next)
    {
        if (module->file == file && !strcmp(module->name, name))
        {
            return module;
        }
    }
    return NULL;
}

static Module *attach_module(AtomVM *vm, const char *name, bool file)
{
    Module *module = mem_alloc(sizeof(*module));
    if (!module)
    {
        return NULL;
    }
    module->name = mem_text(name, strlen(name));
    if (!module->name)
    {
        return NULL;
    }
    module->next = vm->modules;
    module->file = file;
    vm->modules = module;
    return module;
}

AtomStatus atom_register_module(AtomVM *vm, const char *name, AtomValue exports)
{
    if (!vm || !name || !*name || (exports.type != ATOM_DICT && exports.type != ATOM_MODULE))
    {
        return ATOM_RUNTIME_ERROR;
    }
    Module *module = find_module(vm, name, false);
    if (!module)
    {
        module = attach_module(vm, name, false);
    }
    if (!module)
    {
        return ATOM_NO_MEMORY;
    }
    module->exports = value_object(ATOM_MODULE, exports.as.object);
    return ATOM_OK;
}

static void release(AtomVM *vm, const AtomSource *source)
{
    if (vm->config.release_module)
    {
        vm->config.release_module(vm->config.module_context, source);
    }
}

static AtomStatus compile_module(AtomVM *vm, const AtomSource *source, AtomProgram **out)
{
    for (size_t i = 0; i < vm->native_module_count; ++i)
    {
        const AtomNativeModule *native = &vm->native_modules[i];
        if (strcmp(native->name, source->filename))
        {
            continue;
        }
        AtomStatus status = atom_decode(vm, native->bytecode, native->bytecode_size, out);
        if (status != ATOM_OK)
        {
            return status;
        }
        ProgramData *data = (*out)->data;
        if (strcmp(data->filename, source->filename) || data->count != native->function_count)
        {
            atom_program_free(*out);
            *out = NULL;
            return vm_fail(vm, ATOM_BYTECODE_ERROR, NULL, (Location){ 0 }, "incompatible native module");
        }
        data->native_entries = native->functions;
        return ATOM_OK;
    }
    return atom_compile(vm, source, out);
}

AtomStatus vm_import(AtomVM *vm, const char *importer, AtomValue name, bool file, AtomValue *out)
{
    const char *text;
    if (!atom_string_bytes(name, &text, NULL))
    {
        return atom_error(vm, "expected a module name");
    }
    if (!file)
    {
        Module *module = find_module(vm, text, false);
        if (module)
        {
            *out = module->exports;
            return ATOM_OK;
        }
        return vm_fail(vm, ATOM_RUNTIME_ERROR, NULL, (Location){ 0 }, "unknown module '%s'", text);
    }
    if (!vm->config.load_module)
    {
        return atom_error(vm, "file imports are disabled by the host");
    }
    AtomSource source = { 0 };
    if (!vm->config.load_module(vm->config.module_context, importer, text, &source))
    {
        return vm_fail(vm, ATOM_RUNTIME_ERROR, NULL, (Location){ 0 }, "cannot load module '%s'", text);
    }
    if (!source.filename || !*source.filename)
    {
        release(vm, &source);
        return atom_error(vm, "module loader did not provide a canonical filename");
    }
    Module *module = find_module(vm, source.filename, true);
    if (module)
    {
        release(vm, &source);
        if (module->loading)
        {
            return atom_error(vm, "circular module import");
        }
        *out = module->exports;
        return ATOM_OK;
    }
    module = attach_module(vm, source.filename, true);
    AtomStatus status = module ? table_new(ATOM_MODULE, &module->exports) : ATOM_NO_MEMORY;
    if (status == ATOM_OK)
    {
        module->loading = true;
        AtomProgram *program;
        status = compile_module(vm, &source, &program);
        release(vm, &source);
        if (status == ATOM_OK)
        {
            AtomValue ignored;
            status = vm_program(vm, program->data, module->exports, &ignored);
            atom_program_free(program);
        }
    }
    else
    {
        release(vm, &source);
    }
    if (status != ATOM_OK)
    {
        Module **link = &vm->modules;
        while (*link && *link != module)
        {
            link = &(*link)->next;
        }
        if (module && *link)
        {
            *link = module->next;
        }
        return status;
    }
    module->loading = false;
    *out = module->exports;
    return ATOM_OK;
}

#ifdef ATOM_WITH_UV
bool vm_transfer_module(AtomVM *from, AtomVM *to, AtomValue value, bool *script, AtomValue *out)
{
    for (Module *module = from->modules; module; module = module->next)
    {
        if (module->exports.as.object != value.as.object)
        {
            continue;
        }
        if (module->file)
        {
            *script = true;
            return false;
        }
        Module *matching = find_module(to, module->name, false);
        if (matching)
        {
            *out = matching->exports;
            return true;
        }
    }
    return false;
}
#endif
