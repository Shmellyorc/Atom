#include "modules.h"
#include "task/coroutine.h"
#ifdef ATOM_WITH_UV
#include "task/worker.h"
#endif

static AtomStatus resume(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    (void)ctx;
    if (argc != 1)
    {
        return atom_error(vm, "task.resume expects a coroutine");
    }
    return coroutine_resume(vm, argv[0], out);
}

static AtomStatus cancel(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    (void)ctx;
    if (argc != 1)
    {
        return atom_error(vm, "task.cancel expects one task or coroutine");
    }
#ifdef ATOM_WITH_UV
    if (argv[0].type == ATOM_TASK)
    {
        return worker_cancel(vm, argv[0], out);
    }
#endif
    return coroutine_cancel(vm, argv[0], out);
}

static AtomStatus status_of(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    (void)ctx;
    if (argc != 1)
    {
        return atom_error(vm, "task.status expects one task or coroutine");
    }
#ifdef ATOM_WITH_UV
    if (argv[0].type == ATOM_TASK)
    {
        return worker_status(vm, argv[0], out);
    }
#endif
    return coroutine_status(vm, argv[0], out);
}

#ifdef ATOM_WITH_UV
static AtomStatus spawn(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    (void)ctx;
    if (!argc)
    {
        return atom_error(vm, "task.spawn expects a function");
    }
    return worker_spawn(vm, argv[0], argc - 1, argv + 1, out);
}

static AtomStatus timer(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    (void)ctx;
    if (argc != 1 || argv[0].type == ATOM_NULL)
    {
        return atom_error(vm, "task.after expects a duration in seconds");
    }
    uint64_t duration;
    AtomStatus status = task_duration(vm, argv[0], &duration);
    return status == ATOM_OK ? worker_timer(vm, duration, out) : status;
}

static AtomStatus file_task(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    const char *operation = ctx;
    bool writing = !strcmp(operation, "write");
    if (!vm->config.allow_files || argc < 1 || argc > 2 || (writing && argc != 2) ||
        (argv[0].type != ATOM_STRING && argv[0].type != ATOM_CHAR))
    {
        return atom_error(vm, "expected a file path and an appropriate read mode or write value");
    }
    return worker_spawn_builtin(vm, operation, argc, argv, out);
}

static AtomStatus wait_for(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    (void)ctx;
    if (argc < 1 || argc > 2)
    {
        return atom_error(vm, "task.wait expects a task and optional timeout");
    }
    uint64_t duration = UINT64_MAX;
    AtomStatus status = argc == 2 ? task_duration(vm, argv[1], &duration) : ATOM_OK;
    return status == ATOM_OK ? worker_wait(vm, argv[0], duration, out) : status;
}

static AtomStatus output(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    (void)ctx;
    if (argc != 1)
    {
        return atom_error(vm, "task.output expects one worker");
    }
    return worker_output(vm, argv[0], out);
}

static AtomStatus channel(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    (void)ctx;
    if (argc > 1 || (argc && (argv[0].type != ATOM_INT || argv[0].as.integer <= 0 ||
                              (uint64_t)argv[0].as.integer > SIZE_MAX)))
    {
        return atom_error(vm, "task.channel expects an optional positive capacity");
    }
    return channel_create(vm, argc ? (size_t)argv[0].as.integer : 1, out);
}

static AtomStatus send_message(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    (void)ctx;
    if (argc < 2 || argc > 3)
    {
        return atom_error(vm, "task.send expects a channel, message, and optional timeout");
    }
    uint64_t duration = UINT64_MAX;
    AtomStatus status = argc == 3 ? task_duration(vm, argv[2], &duration) : ATOM_OK;
    if (status == ATOM_OK)
    {
        status = channel_send(vm, argv[0], argv[1], duration);
    }
    if (status == ATOM_OK)
    {
        *out = atom_bool(true);
    }
    return status;
}

static AtomStatus receive(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    (void)ctx;
    if (argc < 1 || argc > 2)
    {
        return atom_error(vm, "task.receive expects a channel and optional timeout");
    }
    uint64_t duration = UINT64_MAX;
    AtomStatus status = argc == 2 ? task_duration(vm, argv[1], &duration) : ATOM_OK;
    AtomValue item;
    bool open;
    if (status == ATOM_OK)
    {
        status = channel_receive(vm, argv[0], duration, &item, &open);
    }
    if (status == ATOM_OK)
    {
        status = table_new(ATOM_DICT, out);
    }
    if (status == ATOM_OK)
    {
        status = module_value(vm, *out, "open", atom_bool(open));
    }
    if (status == ATOM_OK)
    {
        status = module_value(vm, *out, "value", item);
    }
    return status;
}

static AtomStatus close_channel(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    (void)ctx;
    if (argc != 1)
    {
        return atom_error(vm, "task.close expects a channel");
    }
    return channel_close(vm, argv[0], out);
}

static AtomStatus parallel(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    bool group = ctx != NULL;
    size_t required = group ? 1 : 2;
    if (argc < required || argc > required + 1 || argv[0].type != ATOM_ARRAY ||
        (!group && argv[1].type != ATOM_FUNCTION) ||
        (argc > required && (argv[required].type != ATOM_INT || argv[required].as.integer <= 0 ||
                             (uint64_t)argv[required].as.integer > SIZE_MAX)))
    {
        return atom_error(vm,
                          group ? "task.group expects an array of functions and optional worker limit"
                                : "task.parallel expects an array, function, and optional worker limit");
    }
    Table *input = (Table *)argv[0].as.object;
    if (group)
    {
        for (size_t i = 0; i < input->length; ++i)
        {
            if (input->items[i].type != ATOM_FUNCTION)
            {
                return atom_error(vm, "task.group expects script functions");
            }
        }
    }
    size_t limit = argc > required ? (size_t)argv[required].as.integer : uv_available_parallelism();
    if (limit > input->length)
    {
        limit = input->length;
    }
    if (!limit)
    {
        return table_new(ATOM_ARRAY, out);
    }
    AtomValue *tasks = mem_alloc(limit * sizeof(*tasks));
    if (!tasks)
    {
        return ATOM_NO_MEMORY;
    }
    AtomStatus status = table_new(ATOM_ARRAY, out);
    for (size_t offset = 0; offset < input->length && status == ATOM_OK;)
    {
        size_t count = input->length - offset < limit ? input->length - offset : limit;
        size_t started = 0, consumed = 0;
        while (started < count && status == ATOM_OK)
        {
            AtomValue *item = input->items + offset + started;
            status = worker_spawn(vm, group ? *item : argv[1], group ? 0 : 1, item, tasks + started);
            if (status == ATOM_OK)
            {
                ++started;
            }
        }
        while (consumed < started && status == ATOM_OK)
        {
            AtomValue result;
            status = worker_wait(vm, tasks[consumed++], UINT64_MAX, &result);
            if (status == ATOM_OK)
            {
                status = table_append(vm, *out, result);
            }
        }
        if (status != ATOM_OK)
        {
            AtomDiagnostic diagnostic = vm->diagnostic;
            for (size_t i = 0; i < started; ++i)
            {
                AtomValue ignored;
                worker_cancel(vm, tasks[i], &ignored);
            }
            for (size_t i = 0; i < started; ++i)
            {
                worker_drain(vm, tasks[i]);
            }
            vm->diagnostic = diagnostic;
        }
        offset += count;
    }
    return status;
}
#endif

AtomStatus task_module(AtomVM *vm)
{
    static const NativeEntry entries[] = {
        { "resume", resume, NULL },       { "cancel", cancel, NULL },     { "status", status_of, NULL },
#ifdef ATOM_WITH_UV
        { "spawn", spawn, NULL },         { "wait", wait_for, NULL },     { "output", output, NULL },
        { "after", timer, NULL },         { "read", file_task, "read" },  { "write", file_task, "write" },
        { "channel", channel, NULL },     { "send", send_message, NULL }, { "receive", receive, NULL },
        { "close", close_channel, NULL }, { "parallel", parallel, NULL }, { "group", parallel, "group" },
#endif
    };
    AtomValue module;
    AtomStatus status = table_new(ATOM_DICT, &module);
    if (status == ATOM_OK)
    {
        status = module_functions(vm, module, entries, sizeof(entries) / sizeof(*entries));
    }
    return status == ATOM_OK ? atom_register_module(vm, "task", module) : status;
}
