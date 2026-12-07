#include "compiler/compiler.h"
#include "vm/stack.h"
#ifdef ATOM_WITH_JIT
#include "jit/jit.h"
#endif

struct AtomRoot
{
    AtomValue value;
};

static bool initialize_vm(AtomVM *vm, const AtomConfig *config)
{
    if (config)
    {
        vm->config = *config;
        package_index_config(&vm->config);
        if (config->argc && !config->argv)
        {
            return false;
        }
        if (!!config->allocate_native != !!config->free_native)
        {
            return false;
        }
        if (config->module_count && !config->modules)
        {
            return false;
        }
        if (config->modules)
        {
            size_t count = config->module_count;
            if (count > SIZE_MAX / sizeof(char *))
            {
                return false;
            }
            const char **modules = mem_alloc((count ? count : 1) * sizeof(*modules));
            if (!modules)
            {
                return false;
            }
            for (size_t i = 0; i < count; ++i)
            {
                if (!config->modules[i])
                {
                    return false;
                }
                modules[i] = mem_text(config->modules[i], strlen(config->modules[i]));
                if (!modules[i])
                {
                    return false;
                }
            }
            vm->config.modules = modules;
        }
    }
    if (!vm->config.call_limit)
    {
        vm->config.call_limit = 256;
    }
    atomic_init(&vm->interrupted, false);
    if (table_new(ATOM_DICT, &vm->builtins) != ATOM_OK || vm_register_core(vm) != ATOM_OK ||
        (!vm->config.core_only && vm_register_stdlib(vm) != ATOM_OK))
    {
        return false;
    }
    vm->config.argc = 0;
    vm->config.argv = NULL;
    return true;
}

AtomVM *atom_vm_new(const AtomConfig *config)
{
    mem_init();
    AtomVM *vm = mem_root(sizeof(*vm));
    if (!vm)
    {
        return NULL;
    }
    if (config && config->heap_limit)
    {
        vm->heap = heap_new(config->heap_limit);
        if (!vm->heap)
        {
            mem_free(vm);
            return NULL;
        }
    }
    HeapBudget *saved = heap_enter(vm->heap);
    bool initialized = initialize_vm(vm, config);
    heap_enter(saved);
    if (initialized)
    {
        return vm;
    }
    mem_free(vm);
    return NULL;
}

void atom_vm_free(AtomVM *vm)
{
    if (!vm)
    {
        return;
    }
    if (vm->dispose_workers)
    {
        vm->dispose_workers(vm);
    }
    if (vm->dispose_processes)
    {
        vm->dispose_processes(vm);
    }
    if (vm->dispose_network)
    {
        vm->dispose_network(vm);
    }
    if (vm->dispose_ffi)
    {
        vm->dispose_ffi(vm);
    }
#ifdef ATOM_WITH_JIT
    jit_free(vm);
#endif
    mem_free(vm);
}

size_t atom_vm_heap_bytes(const AtomVM *vm)
{
    return vm ? heap_used(vm->heap) : 0;
}

const AtomDiagnostic *atom_diagnostic(const AtomVM *vm)
{
    return vm ? &vm->diagnostic : NULL;
}

void atom_collect(AtomVM *vm)
{
    if (vm)
    {
        mem_collect();
    }
}

void atom_profile_enable(AtomVM *vm, bool enabled)
{
    if (!vm)
    {
        return;
    }
    if (enabled && !vm->profile.enabled)
    {
        vm->profile = (AtomProfile){ .jit_compilations = vm->profile.jit_compilations };
    }
    vm->profile.enabled = enabled;
}

bool atom_profile_read(const AtomVM *vm, AtomProfile *profile)
{
    if (!vm || !profile)
    {
        return false;
    }
    *profile = vm->profile;
    return true;
}

static AtomStatus finish(AtomVM *vm, AtomStatus status)
{
    if (status != ATOM_OK && vm->diagnostic.status == ATOM_OK)
    {
        vm_fail(vm,
                status,
                NULL,
                (Location){ 0 },
                "%s",
                status == ATOM_NO_MEMORY ? "memory allocation failed" : "operation failed");
    }
    return status;
}

AtomStatus program_handle(AtomVM *vm, ProgramData *data, AtomProgram **out)
{
    AtomProgram *program = mem_root(sizeof(*program));
    if (!program)
    {
        return finish(vm, ATOM_NO_MEMORY);
    }
    program->data = data;
    *out = program;
    return ATOM_OK;
}

static AtomStatus compile_with_budget(AtomVM *vm, const AtomSource *source, bool interactive, AtomProgram **out)
{
    if (!vm || !out)
    {
        return ATOM_COMPILE_ERROR;
    }
    *out = NULL;
    if (!vm->active)
    {
        vm_clear(vm);
    }
    if (!source || (!source->source && source->length))
    {
        return vm_fail(vm, ATOM_COMPILE_ERROR, NULL, (Location){ 0 }, "expected source text");
    }
    AtomSource owned = *source;
    const char *file = source->filename && source->filename[0] ? source->filename : "<source>";
    owned.filename = mem_text(file, strlen(file));
    if (!owned.filename)
    {
        return finish(vm, ATOM_NO_MEMORY);
    }
    if (!owned.source)
    {
        owned.source = "";
    }
    ProgramData *data;
    AtomStatus status = compile_source(vm, &owned, interactive, &data);
    if (status != ATOM_OK)
    {
        return finish(vm, status);
    }
    return program_handle(vm, data, out);
}

static AtomStatus compile(AtomVM *vm, const AtomSource *source, bool interactive, AtomProgram **out)
{
    HeapBudget *saved = heap_enter(vm ? vm->heap : NULL);
    AtomStatus status = compile_with_budget(vm, source, interactive, out);
    heap_enter(saved);
    return status;
}

AtomStatus atom_compile(AtomVM *vm, const AtomSource *source, AtomProgram **out)
{
    return compile(vm, source, false, out);
}

static AtomStatus eval_interactive(AtomVM *vm, const AtomSource *source, AtomValue *out)
{
    if (!vm)
    {
        return ATOM_RUNTIME_ERROR;
    }
    if (vm->interactive.type != ATOM_DICT)
    {
        AtomValue values, constants;
        AtomStatus status = table_new(ATOM_DICT, &values);
        if (status == ATOM_OK)
        {
            status = table_new(ATOM_DICT, &constants);
        }
        if (status != ATOM_OK)
        {
            return finish(vm, status);
        }
        vm->interactive = values;
        vm->interactive_constants = constants;
    }
    AtomProgram *program;
    AtomStatus status = compile(vm, source, true, &program);
    if (status == ATOM_OK)
    {
        status = atom_run(vm, program, out);
        atom_program_free(program);
    }
    return status;
}

AtomStatus atom_eval_interactive(AtomVM *vm, const AtomSource *source, AtomValue *out)
{
    HeapBudget *saved = heap_enter(vm ? vm->heap : NULL);
    AtomStatus status = eval_interactive(vm, source, out);
    heap_enter(saved);
    return status;
}

AtomStatus atom_write_value(AtomValue value, AtomWrite write, void *context)
{
    if (!write)
    {
        return ATOM_IO_ERROR;
    }
    Buffer output = { 0 };
    AtomStatus status = value_repr(value, &output);
    if (status == ATOM_OK && !write(context, output.data, output.length))
    {
        status = ATOM_IO_ERROR;
    }
    return status;
}

void atom_program_free(AtomProgram *program)
{
    if (program)
    {
        mem_free(program);
    }
}

void vm_begin(AtomVM *vm)
{
    if (vm->active++ == 0)
    {
        vm_clear(vm);
        vm->remaining = vm->config.instruction_limit;
        vm_prepare_stack(vm);
    }
}

void vm_end(AtomVM *vm, AtomStatus status)
{
    if (--vm->active == 0 && status == ATOM_INTERRUPTED)
    {
        atomic_store_explicit(&vm->interrupted, false, memory_order_relaxed);
    }
}

AtomStatus atom_run(AtomVM *vm, const AtomProgram *program, AtomValue *out)
{
    if (!vm || !program)
    {
        return ATOM_RUNTIME_ERROR;
    }
    AtomValue exports, ignored;
    HeapBudget *saved = heap_enter(vm->heap);
    vm_begin(vm);
    AtomStatus status = table_new(ATOM_MODULE, &exports);
    if (status == ATOM_OK)
    {
        status = vm_program(vm, program->data, exports, out ? out : &ignored);
    }
    vm_end(vm, status);
    heap_enter(saved);
    return finish(vm, status);
}

AtomStatus atom_eval(AtomVM *vm, const AtomSource *source, AtomValue *out)
{
    AtomProgram *program;
    AtomStatus status = atom_compile(vm, source, &program);
    if (status == ATOM_OK)
    {
        status = atom_run(vm, program, out);
        atom_program_free(program);
    }
    return status;
}

AtomStatus atom_call(AtomVM *vm, AtomValue function, size_t argc, const AtomValue *argv, AtomValue *out)
{
    if (!vm || (argc && !argv))
    {
        return ATOM_RUNTIME_ERROR;
    }
    AtomValue ignored;
    HeapBudget *saved = heap_enter(vm->heap);
    vm_begin(vm);
    AtomStatus status = vm_execute(vm, function, argc, argv, out ? out : &ignored);
    vm_end(vm, status);
    heap_enter(saved);
    return finish(vm, status);
}

AtomStatus atom_get(AtomVM *vm, AtomValue collection, AtomValue key, AtomValue *out)
{
    HeapBudget *saved = heap_enter(vm ? vm->heap : NULL);
    AtomStatus status = out ? value_get(vm, collection, key, false, out) : ATOM_RUNTIME_ERROR;
    heap_enter(saved);
    return status;
}

AtomStatus atom_set(AtomVM *vm, AtomValue collection, AtomValue key, AtomValue value)
{
    HeapBudget *saved = heap_enter(vm ? vm->heap : NULL);
    AtomStatus status = value_set(vm, collection, key, value);
    heap_enter(saved);
    return status;
}

AtomStatus atom_append(AtomVM *vm, AtomValue collection, AtomValue value)
{
    HeapBudget *saved = heap_enter(vm ? vm->heap : NULL);
    AtomStatus status = value_add(vm, collection, value);
    heap_enter(saved);
    return status;
}

AtomStatus atom_register(AtomVM *vm, const char *name, AtomNative call, void *context)
{
    if (!vm || !name || !*name || !call)
    {
        return ATOM_RUNTIME_ERROR;
    }
    HeapBudget *saved = heap_enter(vm->heap);
    AtomValue key, value;
    AtomStatus status = atom_string(name, strlen(name), &key);
    if (status == ATOM_OK)
    {
        status = vm_native(call, context, &value);
    }
    if (status == ATOM_OK)
    {
        status = table_store(vm, vm->builtins, key, value);
        if (status == ATOM_OK)
        {
            memset(vm->builtin_cache, 0, sizeof(vm->builtin_cache));
        }
    }
    heap_enter(saved);
    return status;
}

AtomStatus atom_module_get(AtomVM *vm, AtomValue module, const char *name, AtomValue *out)
{
    if (!name || !out)
    {
        return ATOM_RUNTIME_ERROR;
    }
    HeapBudget *saved = heap_enter(vm ? vm->heap : NULL);
    AtomValue key;
    AtomStatus status = atom_string(name, strlen(name), &key);
    if (status == ATOM_OK)
    {
        status = vm_member(vm, module, key, out);
    }
    heap_enter(saved);
    return status;
}

AtomRoot *atom_root_new(AtomValue value)
{
    mem_init();
    AtomRoot *root = mem_root(sizeof(*root));
    if (root)
    {
        root->value = value;
    }
    return root;
}

AtomValue atom_root_get(const AtomRoot *root)
{
    return root ? root->value : atom_null();
}
void atom_root_set(AtomRoot *root, AtomValue value)
{
    if (root)
    {
        root->value = value;
    }
}
void atom_root_free(AtomRoot *root)
{
    if (root)
    {
        mem_free(root);
    }
}

AtomStatus atom_run_native(AtomVM *vm,
                           const AtomProgram *program,
                           unsigned abi,
                           size_t count,
                           const AtomNativeEntry *functions,
                           AtomValue *out)
{
    if (!vm || !program || !functions || abi != ATOM_NATIVE_ABI || count != program->data->count)
    {
        return vm_fail(vm, ATOM_BYTECODE_ERROR, NULL, (Location){ 0 }, "incompatible native program");
    }
    for (size_t i = 0; i < count; ++i)
    {
        if (!functions[i] || (program->data->functions[i]->wide_code && functions[i] != atom_native_interpret))
        {
            return vm_fail(vm, ATOM_BYTECODE_ERROR, NULL, (Location){ 0 }, "missing native function");
        }
    }
    if (vm->config.share_loaders_with_workers)
    {
        HeapBudget *saved = heap_enter(vm->heap);
        AtomNativeEntry *entries = mem_array(count, sizeof(*entries), false);
        heap_enter(saved);
        if (!entries)
        {
            return finish(vm, ATOM_NO_MEMORY);
        }
        memcpy(entries, functions, count * sizeof(*entries));
        functions = entries;
    }
    const ProgramData *saved_program = vm->native_program;
    const AtomNativeEntry *saved_entries = vm->native_entries;
    vm->native_program = program->data;
    vm->native_entries = functions;
    AtomStatus status = atom_run(vm, program, out);
    vm->native_program = saved_program;
    vm->native_entries = saved_entries;
    return status;
}

bool atom_set_native_modules(AtomVM *vm, unsigned abi, const AtomNativeModule *modules, size_t count)
{
    if (!vm || abi != ATOM_NATIVE_ABI || vm->active || (count && !modules))
    {
        return false;
    }
    for (size_t i = 0; i < count; ++i)
    {
        const AtomNativeModule *module = &modules[i];
        if (!module->name || !module->bytecode || !module->bytecode_size || !module->functions ||
            !module->function_count)
        {
            return false;
        }
        for (size_t j = 0; j < module->function_count; ++j)
        {
            if (!module->functions[j])
            {
                return false;
            }
        }
    }
    NameIndex index = { 0 };
    if (count >= 32)
    {
        HeapBudget *saved = heap_enter(vm->heap);
        bool ok = true;
        for (size_t i = 0; i < count && ok; ++i)
        {
            ok = name_index_add(&index, 0, NULL, modules[i].name, &modules[i]);
        }
        if (!ok)
        {
            name_index_free(&index);
            heap_enter(saved);
            return false;
        }
        heap_enter(saved);
    }
    vm->native_modules = modules;
    vm->native_module_count = count;
    vm->native_module_index = index;
    return true;
}
