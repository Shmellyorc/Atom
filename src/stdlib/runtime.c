#include "modules.h"

typedef struct
{
    Weak *weak;
    AtomType type;
} WeakValue;

const char *atom_platform(void)
{
#if defined(_WIN32)
    return "windows";
#elif defined(__APPLE__)
    return "macos";
#elif defined(__linux__)
    return "linux";
#elif defined(__EMSCRIPTEN__)
    return "emscripten";
#else
    return "unknown";
#endif
}

const char *atom_architecture(void)
{
#if defined(__aarch64__) || defined(_M_ARM64)
    return "arm64";
#elif defined(__x86_64__) || defined(_M_X64)
    return "x86_64";
#elif defined(__wasm32__)
    return "wasm32";
#else
    return "unknown";
#endif
}

static AtomStatus memory(AtomVM *vm, void *ctx, size_t count, const AtomValue *args, AtomValue *out)
{
    (void)ctx;
    (void)args;
    if (count)
    {
        return atom_error(vm, "runtime.memory takes no arguments");
    }
    MemoryStats stats;
    mem_stats(&stats);
    AtomStatus status = table_new(ATOM_DICT, out);
    if (status == ATOM_OK)
    {
        status = module_value(vm, *out, "heap", atom_uint(stats.heap));
    }
    if (status == ATOM_OK)
    {
        status = module_value(vm, *out, "free", atom_uint(stats.free));
    }
    if (status == ATOM_OK)
    {
        status = module_value(vm, *out, "unmapped", atom_uint(stats.unmapped));
    }
    if (status == ATOM_OK)
    {
        status = module_value(vm, *out, "since_collection", atom_uint(stats.since_collection));
    }
    if (status == ATOM_OK)
    {
        status = module_value(vm, *out, "total_allocated", atom_uint(stats.total));
    }
    if (status == ATOM_OK)
    {
        status = module_value(vm, *out, "collections", atom_uint(stats.collections));
    }
    return status;
}

static AtomStatus configure(AtomVM *vm, void *ctx, size_t count, const AtomValue *args, AtomValue *out)
{
    (void)ctx;
    if (count > 1 || (count && args[0].type != ATOM_DICT))
    {
        return atom_error(vm, "runtime.configure expects an optional settings dictionary");
    }
    uint64_t instructions = vm->config.instruction_limit;
    uint32_t calls = vm->config.call_limit;
    if (count)
    {
        size_t cursor = 0;
        AtomValue key, value;
        while (table_next(args[0], &cursor, &key, &value))
        {
            const char *name;
            size_t length;
            if (!atom_string_bytes(key, &name, &length) ||
                (value.type != ATOM_UINT && (value.type != ATOM_INT || value.as.integer <= 0)))
            {
                return atom_error(vm, "runtime limits require a text name and a positive integer");
            }
            uint64_t limit = value.type == ATOM_UINT ? value.as.unsigned_integer : (uint64_t)value.as.integer;
            if (!limit)
            {
                return atom_error(vm, "runtime limits must be positive");
            }
            if (length == 17 && !memcmp(name, "instruction_limit", length))
            {
                if (instructions && limit > instructions)
                {
                    return atom_error(vm, "instruction limit can only be reduced");
                }
                instructions = limit;
            }
            else if (length == 10 && !memcmp(name, "call_limit", length))
            {
                if (limit > calls)
                {
                    return atom_error(vm, "call limit can only be reduced");
                }
                calls = (uint32_t)limit;
            }
            else
            {
                return atom_error(vm, "unknown runtime setting");
            }
        }
    }
    AtomStatus status = table_new(ATOM_DICT, out);
    if (status == ATOM_OK)
    {
        status = module_value(vm, *out, "instruction_limit", atom_uint(instructions));
    }
    if (status == ATOM_OK)
    {
        status = module_value(vm, *out, "call_limit", atom_uint(calls));
    }
    if (status == ATOM_OK && count)
    {
        uint64_t consumed = vm->config.instruction_limit && vm->remaining <= vm->config.instruction_limit
                                ? vm->config.instruction_limit - vm->remaining
                                : 0;
        vm->remaining = consumed < instructions ? instructions - consumed : 0;
        vm->config.instruction_limit = instructions;
        vm->config.call_limit = calls;
    }
    return status;
}

static AtomStatus collect(AtomVM *vm, void *ctx, size_t count, const AtomValue *args, AtomValue *out)
{
    (void)ctx;
    (void)args;
    if (count)
    {
        return atom_error(vm, "runtime.collect takes no arguments");
    }
    atom_collect(vm);
    *out = atom_null();
    return ATOM_OK;
}

static AtomStatus dereference(AtomVM *vm, void *ctx, size_t count, const AtomValue *args, AtomValue *out)
{
    (void)args;
    if (count)
    {
        return atom_error(vm, "weak reference takes no arguments");
    }
    WeakValue *reference = ctx;
    AtomObject *target = mem_weak_get(reference->weak);
    *out = target ? value_object(reference->type, target) : atom_null();
    return ATOM_OK;
}

static AtomStatus weak(AtomVM *vm, void *ctx, size_t count, const AtomValue *args, AtomValue *out)
{
    (void)ctx;
    if (count != 1 || (args[0].type < ATOM_STRING || args[0].type == ATOM_TYPE))
    {
        return atom_error(vm, "runtime.weak expects a managed object");
    }
    WeakValue *reference = mem_alloc(sizeof(*reference));
    if (!reference)
    {
        return ATOM_NO_MEMORY;
    }
    reference->type = args[0].type;
    reference->weak = mem_weak(args[0].as.object);
    return reference->weak ? vm_native(dereference, reference, out) : ATOM_NO_MEMORY;
}

static AtomStatus profile(AtomVM *vm, void *ctx, size_t count, const AtomValue *args, AtomValue *out)
{
    (void)ctx;
    if (count > 1 || (count == 1 && args[0].type != ATOM_BOOL))
    {
        return atom_error(vm, "runtime.profile expects an optional boolean");
    }
    if (count)
    {
        atom_profile_enable(vm, args[0].as.boolean);
    }
    AtomProfile profile;
    if (!atom_profile_read(vm, &profile))
    {
        return ATOM_RUNTIME_ERROR;
    }
    AtomStatus status = table_new(ATOM_DICT, out);
    if (status == ATOM_OK)
    {
        status = module_value(vm, *out, "enabled", atom_bool(profile.enabled));
    }
    if (status == ATOM_OK)
    {
        status = module_value(vm, *out, "instructions", atom_uint(profile.instructions));
    }
    if (status == ATOM_OK)
    {
        status = module_value(vm, *out, "native_entries", atom_uint(profile.native_entries));
    }
    if (status == ATOM_OK)
    {
        status = module_value(vm, *out, "jit_compilations", atom_uint(profile.jit_compilations));
    }
    if (status == ATOM_OK)
    {
        status = module_value(vm, *out, "jit_entries", atom_uint(profile.jit_entries));
    }
    if (status == ATOM_OK)
    {
        status = module_value(vm, *out, "aot_entries", atom_uint(profile.aot_entries));
    }
    if (status == ATOM_OK)
    {
        status = module_value(vm, *out, "native_instructions", atom_uint(profile.native_instructions));
    }
    if (status == ATOM_OK)
    {
        status = module_value(vm, *out, "runtime_steps", atom_uint(profile.runtime_steps));
    }
    return status;
}

AtomStatus runtime_module(AtomVM *vm)
{
    const char *names[] = { "version", "platform", "architecture" };
    const char *values[] = { ATOM_VERSION, atom_platform(), atom_architecture() };
    static const NativeEntry entries[] = {
        { "memory", memory, NULL },   { "collect", collect, NULL },     { "weak", weak, NULL },
        { "profile", profile, NULL }, { "configure", configure, NULL },
    };
    AtomValue module;
    AtomStatus status = table_new(ATOM_DICT, &module);
    if (status == ATOM_OK)
    {
        status = module_functions(vm, module, entries, sizeof(entries) / sizeof(*entries));
    }
    for (size_t i = 0; status == ATOM_OK && i < sizeof(names) / sizeof(*names); ++i)
    {
        AtomValue value;
        status = atom_string(values[i], strlen(values[i]), &value);
        if (status == ATOM_OK)
        {
            status = module_value(vm, module, names[i], value);
        }
    }
    return status == ATOM_OK ? atom_register_module(vm, "runtime", module) : status;
}
