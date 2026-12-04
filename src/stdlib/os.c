#include "file.h"
#include "process.h"

static AtomStatus current_directory(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    (void)ctx;
    (void)argv;
    if (argc)
    {
        return atom_error(vm, "os.cwd takes no arguments");
    }
    char local[512];
    size_t size = sizeof(local);
    char *path = local;
    int result = uv_cwd(path, &size);
    if (result == UV_ENOBUFS)
    {
        path = mem_atomic(size);
        if (!path)
        {
            return ATOM_NO_MEMORY;
        }
        result = uv_cwd(path, &size);
    }
    if (result < 0)
    {
        return file_error(vm, "working directory", result);
    }
    AtomStatus status = atom_string(path, size, out);
    return status == ATOM_RUNTIME_ERROR ? atom_error(vm, "working directory is not valid UTF-8") : status;
}

static AtomStatus change_directory(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    (void)ctx;
    char scratch[5];
    const char *path = argc == 1 ? file_text(argv[0], scratch) : NULL;
    if (!vm->config.allow_process || !path || !*path)
    {
        return atom_error(vm, "os.chdir expects a path");
    }
    int result = uv_chdir(path);
    if (result < 0)
    {
        return file_error(vm, "change directory", result);
    }
    *out = atom_null();
    return ATOM_OK;
}

static AtomStatus environment(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    bool set = ctx != NULL;
    char scratch[5];
    const char *name = argc == (set ? 2u : 1u) ? file_text(argv[0], scratch) : NULL;
    if (!vm->config.allow_process || !name || !*name || strchr(name, '='))
    {
        return atom_error(vm, "expected an environment variable name");
    }
    if (set)
    {
        char value_scratch[5];
        const char *value = argv[1].type == ATOM_NULL ? NULL : file_text(argv[1], value_scratch);
        if (!value && argv[1].type != ATOM_NULL)
        {
            return atom_error(vm, "expected text or null");
        }
        int result = value ? uv_os_setenv(name, value) : uv_os_unsetenv(name);
        if (result < 0)
        {
            return file_error(vm, "set environment variable", result);
        }
        *out = atom_null();
        return ATOM_OK;
    }
    char local[512];
    size_t size = sizeof(local);
    char *value = local;
    int result = uv_os_getenv(name, value, &size);
    if (result == UV_ENOBUFS)
    {
        value = mem_atomic(size);
        if (!value)
        {
            return ATOM_NO_MEMORY;
        }
        result = uv_os_getenv(name, value, &size);
    }
    if (result == UV_ENOENT)
    {
        *out = atom_null();
        return ATOM_OK;
    }
    if (result < 0)
    {
        return file_error(vm, "read environment variable", result);
    }
    AtomStatus status = atom_string(value, size, out);
    return status == ATOM_RUNTIME_ERROR ? atom_error(vm, "environment value is not valid UTF-8") : status;
}

static AtomStatus exit_process(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    (void)ctx;
    (void)out;
    if (!vm->config.allow_process || argc > 1 ||
        (argc && (argv[0].type != ATOM_INT || argv[0].as.integer < 0 || argv[0].as.integer > 255)))
    {
        return atom_error(vm, "os.exit expects an optional exit code from 0 through 255");
    }
    exit(argc ? (int)argv[0].as.integer : 0);
}

static AtomStatus system_info(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    (void)ctx;
    (void)argv;
    if (argc || !vm->config.allow_process)
    {
        return atom_error(vm, "os.info takes no arguments");
    }
    AtomStatus status = table_new(ATOM_DICT, out);
    if (status == ATOM_OK)
    {
        status = module_value(vm, *out, "cpus", atom_uint(uv_available_parallelism()));
    }
    if (status == ATOM_OK)
    {
        status = module_value(vm, *out, "total_memory", atom_uint(uv_get_total_memory()));
    }
    if (status == ATOM_OK)
    {
        status = module_value(vm, *out, "available_memory", atom_uint(uv_get_available_memory()));
    }
    return status;
}

AtomStatus os_module(AtomVM *vm)
{
    static const NativeEntry entries[] = {
        { "cwd", current_directory, NULL }, { "chdir", change_directory, NULL },
        { "getenv", environment, NULL },    { "setenv", environment, "set" },
        { "exit", exit_process, NULL },     { "info", system_info, NULL },
        { "spawn", process_spawn, NULL },   { "exec", process_spawn, "wait" },
        { "wait", process_wait, NULL },     { "close", process_close, NULL },
        { "kill", process_kill, NULL },
    };
    AtomValue module, args;
    AtomStatus status = table_new(ATOM_DICT, &module);
    if (status == ATOM_OK)
    {
        status = table_new(ATOM_ARRAY, &args);
    }
    for (size_t i = 0; status == ATOM_OK && i < vm->config.argc; ++i)
    {
        AtomValue arg;
        const char *bytes = vm->config.argv[i];
        if (!bytes)
        {
            return atom_error(vm, "missing program argument");
        }
        status = atom_string(bytes, strlen(bytes), &arg);
        if (status == ATOM_OK)
        {
            status = table_append(vm, args, arg);
        }
    }
    if (status == ATOM_OK && vm->config.allow_process)
    {
        status = module_functions(vm, module, entries, sizeof(entries) / sizeof(*entries));
    }
    if (status == ATOM_OK)
    {
        status = module_value(vm, module, "args", args);
    }
    if (status == ATOM_OK)
    {
        status = module_text(vm, module, "platform", atom_platform());
    }
    if (status == ATOM_OK)
    {
        status = module_text(vm, module, "arch", atom_architecture());
    }
    return status == ATOM_OK ? atom_register_module(vm, "os", module) : status;
}
