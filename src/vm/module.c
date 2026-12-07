#include "frame.h"

struct Module
{
    Module *next;
    const char *name;
    AtomValue exports;
    bool loading;
};

static Module *find_module(const AtomVM *vm, const char *name, bool file)
{
    if (file)
    {
        return (Module *)name_index_find(&vm->file_modules, 0, NULL, name);
    }
    for (Module *module = vm->modules; module; module = module->next)
    {
        if (!strcmp(module->name, name))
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
    if (file && !name_index_add(&vm->file_modules, 0, NULL, module->name, module))
    {
        return NULL;
    }
    Module **list = file ? &vm->file_module_list : &vm->modules;
    module->next = *list;
    *list = module;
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
    const AtomNativeModule *native = NULL;
    if (vm->native_module_index.capacity)
    {
        native = name_index_find(&vm->native_module_index, 0, NULL, source->filename);
    }
    else
    {
        for (size_t i = 0; i < vm->native_module_count; ++i)
        {
            if (!strcmp(vm->native_modules[i].name, source->filename))
            {
                native = &vm->native_modules[i];
                break;
            }
        }
    }
    if (native)
    {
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
        for (size_t j = 0; j < data->count; ++j)
        {
            if (data->functions[j]->wide_code && native->functions[j] != atom_native_interpret)
            {
                atom_program_free(*out);
                *out = NULL;
                return vm_fail(
                    vm, ATOM_BYTECODE_ERROR, NULL, (Location){ 0 }, "missing wide interpreter entry");
            }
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
        if (!module)
        {
            return status;
        }
        name_index_remove(&vm->file_modules, 0, NULL, module->name);
        Module **link = &vm->file_module_list;
        while (*link && *link != module)
        {
            link = &(*link)->next;
        }
        if (*link)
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
        Module *matching = find_module(to, module->name, false);
        if (matching)
        {
            *out = matching->exports;
            return true;
        }
    }
    for (const Module *module = from->file_module_list; module; module = module->next)
    {
        if (module->exports.as.object == value.as.object)
        {
            *script = true;
            break;
        }
    }
    return false;
}
#endif
