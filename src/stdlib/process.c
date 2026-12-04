#include "process.h"
#include "bytes.h"
#include "task/worker.h"
#include <signal.h>

typedef struct Process Process;
typedef struct
{
    uv_pipe_t pipe;
    Buffer data;
    Process *process;
    bool open;
} ProcessPipe;
struct Process
{
    Process *next;
    uv_loop_t loop;
    uv_process_t child;
    uv_timer_t timer;
    uv_write_t write;
    ProcessPipe input, output, error;
    AtomValue bytes;
    AtomVM *owner;
    int64_t exit_code;
    uint64_t timeout;
    size_t maximum, received;
    int signal, io_error;
    bool exited, finished, closed, binary, spawned;
};

static void pipe_close(ProcessPipe *pipe)
{
    if (!pipe->open)
    {
        return;
    }
    pipe->open = false;
    uv_close((uv_handle_t *)&pipe->pipe, NULL);
}

static void process_exit(uv_process_t *handle, int64_t exit_code, int signal)
{
    Process *process = handle->data;
    process->exit_code = exit_code;
    process->signal = signal;
    process->exited = true;
    uv_close((uv_handle_t *)handle, NULL);
}

static void allocate(uv_handle_t *handle, size_t size, uv_buf_t *out)
{
    (void)handle;
    if (size > 65536)
    {
        size = 65536;
    }
    char *buffer = malloc(size);
    *out = uv_buf_init(buffer, buffer ? (unsigned)size : 0);
}

static void receive(uv_stream_t *stream, ssize_t count, const uv_buf_t *buffer)
{
    ProcessPipe *pipe = stream->data;
    Process *process = pipe->process;
    if (count > 0)
    {
        size_t bytes = (size_t)count;
        if (bytes > process->maximum - process->received)
        {
            process->io_error = UV_EFBIG;
        }
        else if (!buf_write(&pipe->data, buffer->base, bytes))
        {
            process->io_error = UV_ENOMEM;
        }
        else
        {
            process->received += bytes;
        }
    }
    else if (count < 0)
    {
        if (count != UV_EOF)
        {
            process->io_error = (int)count;
        }
        pipe_close(pipe);
    }
    free(buffer->base);
}

static void written(uv_write_t *request, int status)
{
    Process *process = request->data;
    if (status < 0 && status != UV_EPIPE && !process->io_error)
    {
        process->io_error = status;
    }
    process->bytes = atom_null();
    pipe_close(&process->input);
}

static void wake(uv_timer_t *timer)
{
    (void)timer;
}

static int pipe_start(Process *process, ProcessPipe *pipe)
{
    int code = uv_pipe_init(&process->loop, &pipe->pipe, 0);
    if (code < 0)
    {
        return code;
    }
    pipe->open = true;
    pipe->process = process;
    pipe->pipe.data = pipe;
    return 0;
}

static void finish(Process *process, bool abort)
{
    if (process->finished)
    {
        return;
    }
    if (abort && process->spawned && !process->exited)
    {
        uv_process_kill(&process->child, SIGKILL);
    }
    pipe_close(&process->input);
    pipe_close(&process->output);
    pipe_close(&process->error);
    uv_close((uv_handle_t *)&process->timer, NULL);
    uv_run(&process->loop, UV_RUN_DEFAULT);
    uv_loop_close(&process->loop);
    Process **link = &process->owner->processes;
    while (*link && *link != process)
    {
        link = &(*link)->next;
    }
    if (*link)
    {
        *link = process->next;
    }
    process->next = NULL;
    process->finished = true;
}

void process_dispose(AtomVM *vm)
{
    while (vm->processes)
    {
        finish(vm->processes, true);
    }
}

static Process *owned(AtomVM *vm, AtomValue value)
{
    if (value.type == ATOM_PROCESS)
    {
        Process *process = (Process *)value.as.object;
        if (process->owner == vm && !process->closed)
        {
            return process;
        }
    }
    atom_error(vm, "expected an open process owned by this VM");
    return NULL;
}

static AtomStatus arguments(AtomVM *vm, AtomValue input, char ***out)
{
    if (input.type != ATOM_ARRAY)
    {
        return atom_error(vm, "process arguments must be an array");
    }
    Table *array = (Table *)input.as.object;
    if (!array->length || array->length >= SIZE_MAX / sizeof(char *))
    {
        return atom_error(vm, "argument array requires an executable");
    }
    char **arguments = mem_alloc((array->length + 1) * sizeof(*arguments));
    if (!arguments)
    {
        return ATOM_NO_MEMORY;
    }
    for (size_t i = 0; i < array->length; ++i)
    {
        char scratch[5];
        const char *text = file_text(array->items[i], scratch);
        if (!text || (!i && !*text))
        {
            return atom_error(vm, "arguments must be text without embedded NUL");
        }
        arguments[i] = text == scratch ? mem_text(text, strlen(text)) : (char *)text;
        if (!arguments[i])
        {
            return ATOM_NO_MEMORY;
        }
    }
    *out = arguments;
    return ATOM_OK;
}

static AtomStatus environment(AtomVM *vm, AtomValue input, char ***out)
{
    if (input.type != ATOM_DICT)
    {
        return atom_error(vm, "process environment must be a dictionary");
    }
    size_t length = table_count(input);
    if (length >= SIZE_MAX / sizeof(char *))
    {
        return ATOM_NO_MEMORY;
    }
    char **entries = mem_alloc((length + 1) * sizeof(*entries));
    if (!entries)
    {
        return ATOM_NO_MEMORY;
    }
    size_t index = 0;
    AtomValue key, value;
    while (table_next(input, &index, &key, &value))
    {
        char key_scratch[5], value_scratch[5];
        const char *name = file_text(key, key_scratch), *text = file_text(value, value_scratch);
        if (!name || !*name || strchr(name, '=') || !text)
        {
            return atom_error(vm, "invalid process environment entry");
        }
        Buffer entry = { 0 };
        if (!buf_format(&entry, "%s=%s", name, text))
        {
            return ATOM_NO_MEMORY;
        }
        entries[index - 1] = entry.data;
    }
    *out = entries;
    return ATOM_OK;
}

static AtomStatus spawn(AtomVM *vm, size_t argc, const AtomValue *argv, AtomValue *out)
{
    if (!vm->config.allow_process || argc < 1 || argc > 2 || (argc == 2 && argv[1].type != ATOM_DICT))
    {
        return atom_error(vm, "expected an argument array and optional process options");
    }
    Process *process = mem_alloc(sizeof(*process));
    if (!process)
    {
        return ATOM_NO_MEMORY;
    }
    process->owner = vm;
    process->maximum = 64u * 1024u * 1024u;
    process->timeout = UINT64_MAX;
    uv_process_options_t options = { .exit_cb = process_exit };
    AtomStatus status = arguments(vm, argv[0], &options.args);
    if (status != ATOM_OK)
    {
        return status;
    }
    options.file = options.args[0];
    AtomValue config = argc == 2 ? argv[1] : atom_null(), item;
    char scratch[5];
    if (option(config, "cwd", &item))
    {
        options.cwd = file_text(item, scratch);
        if (!options.cwd || !*options.cwd)
        {
            return atom_error(vm, "invalid process working directory");
        }
    }
    if (option(config, "env", &item))
    {
        status = environment(vm, item, &options.env);
        if (status != ATOM_OK)
        {
            return status;
        }
    }
    if (option(config, "timeout", &item))
    {
        status = task_duration(vm, item, &process->timeout);
        if (status != ATOM_OK)
        {
            return status;
        }
    }
    if (option(config, "binary", &item))
    {
        if (item.type != ATOM_BOOL)
        {
            return atom_error(vm, "binary must be boolean");
        }
        process->binary = item.as.boolean;
    }
    if (option(config, "max_output", &item))
    {
        if (item.type != ATOM_INT || item.as.integer < 0 || (uint64_t)item.as.integer > SIZE_MAX)
        {
            return atom_error(vm, "max_output must be a nonnegative byte count");
        }
        process->maximum = (size_t)item.as.integer;
    }
    ByteSpan input = { 0 };
    if (option(config, "input", &item))
    {
        status = bytes_read(vm, item, &input);
        if (status != ATOM_OK)
        {
            return status;
        }
        if (input.length > UINT_MAX)
        {
            return atom_error(vm, "process input is too large");
        }
        status = bytes_copy(vm, input.data, input.length, &process->bytes);
        if (status != ATOM_OK)
        {
            return status;
        }
        status = bytes_read(vm, process->bytes, &input);
        if (status != ATOM_OK)
        {
            return status;
        }
    }
    int code = uv_loop_init(&process->loop);
    if (code < 0)
    {
        return file_error(vm, "process event loop", code);
    }
    code = uv_timer_init(&process->loop, &process->timer);
    if (code < 0)
    {
        uv_loop_close(&process->loop);
        return file_error(vm, "process timer", code);
    }

    code = input.length ? pipe_start(process, &process->input) : 0;
    if (code == 0)
    {
        code = pipe_start(process, &process->output);
    }
    if (code == 0)
    {
        code = pipe_start(process, &process->error);
    }
    uv_stdio_container_t io[3] = { { 0 } };
    if (process->input.open)
    {
        io[0].flags = UV_CREATE_PIPE | UV_READABLE_PIPE;
        io[0].data.stream = (uv_stream_t *)&process->input.pipe;
    }
    io[1].flags = io[2].flags = UV_CREATE_PIPE | UV_WRITABLE_PIPE;
    io[1].data.stream = (uv_stream_t *)&process->output.pipe;
    io[2].data.stream = (uv_stream_t *)&process->error.pipe;
    options.stdio_count = 3;
    options.stdio = io;
    if (code == 0)
    {
        process->child.data = process;
        code = uv_spawn(&process->loop, &process->child, &options);
        if (code == 0)
        {
            process->spawned = true;
        }
        else
        {
            uv_close((uv_handle_t *)&process->child, NULL);
        }
    }
    if (code == 0)
    {
        code = uv_read_start(io[1].data.stream, allocate, receive);
    }
    if (code == 0)
    {
        code = uv_read_start(io[2].data.stream, allocate, receive);
    }
    if (code == 0 && input.length)
    {
        uv_buf_t bytes = uv_buf_init((char *)input.data, (unsigned)input.length);
        process->write.data = process;
        code = uv_write(&process->write, io[0].data.stream, &bytes, 1, written);
    }
    if (code < 0)
    {
        finish(process, true);
        return file_error(vm, "spawn", code);
    }

    process->next = vm->processes;
    vm->processes = process;
    vm->dispose_processes = process_dispose;
    *out = value_object(ATOM_PROCESS, process);
    return ATOM_OK;
}

static AtomStatus captured(AtomVM *vm, Process *process, Buffer *data, AtomValue *out)
{
    return !process->binary && utf8_count(data->data, data->length, NULL)
               ? atom_string(data->data, data->length, out)
               : bytes_copy(vm, data->data, data->length, out);
}

static AtomStatus wait_process(AtomVM *vm, Process *process, uint64_t timeout, AtomValue *out)
{
    AtomStatus status = ATOM_OK;
    if (!process->finished)
    {
        int code = uv_timer_start(&process->timer, wake, 1, 10);
        if (code < 0)
        {
            finish(process, true);
            return file_error(vm, "process timer", code);
        }
        uint64_t start = uv_hrtime();
        while ((!process->exited || process->output.open || process->error.open) && !process->io_error)
        {
            if (atomic_load_explicit(&vm->interrupted, memory_order_relaxed))
            {
                status = ATOM_INTERRUPTED;
                break;
            }
            if (timeout != UINT64_MAX && uv_hrtime() - start >= timeout)
            {
                status = atom_error(vm, "process timed out");
                break;
            }
            uv_run(&process->loop, UV_RUN_ONCE);
        }
        if (status == ATOM_OK && process->io_error)
        {
            status = file_error(vm, "capture process streams", process->io_error);
        }
        finish(process, status != ATOM_OK);
        if (status != ATOM_OK)
        {
            process->closed = true;
        }
    }
    if (status != ATOM_OK)
    {
        return status;
    }
    AtomValue output, error;
    status = captured(vm, process, &process->output.data, &output);
    if (status == ATOM_OK)
    {
        status = captured(vm, process, &process->error.data, &error);
    }
    if (status == ATOM_OK)
    {
        status = table_new(ATOM_DICT, out);
    }
    if (status == ATOM_OK)
    {
        status = module_value(vm, *out, "code", atom_int(process->exit_code));
    }
    if (status == ATOM_OK)
    {
        status = module_value(vm, *out, "signal", atom_int(process->signal));
    }
    if (status == ATOM_OK)
    {
        status = module_value(vm, *out, "stdout", output);
    }
    if (status == ATOM_OK)
    {
        status = module_value(vm, *out, "stderr", error);
    }
    return status;
}

AtomStatus process_spawn(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    AtomStatus status = spawn(vm, argc, argv, out);
    if (status == ATOM_OK && ctx)
    {
        Process *process = (Process *)out->as.object;
        return wait_process(vm, process, process->timeout, out);
    }
    return status;
}

AtomStatus process_wait(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    (void)ctx;
    if (argc < 1 || argc > 2)
    {
        return atom_error(vm, "os.wait expects a process and optional timeout");
    }
    Process *process = owned(vm, argv[0]);
    if (!process)
    {
        return ATOM_RUNTIME_ERROR;
    }
    uint64_t timeout = process->timeout;
    AtomStatus status = argc == 2 ? task_duration(vm, argv[1], &timeout) : ATOM_OK;
    return status == ATOM_OK ? wait_process(vm, process, timeout, out) : status;
}

AtomStatus process_close(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    (void)ctx;
    if (argc != 1)
    {
        return atom_error(vm, "os.close expects a process");
    }
    Process *process = owned(vm, argv[0]);
    if (!process)
    {
        return ATOM_RUNTIME_ERROR;
    }
    finish(process, true);
    process->closed = true;
    *out = atom_null();
    return ATOM_OK;
}

AtomStatus process_kill(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    (void)ctx;
    if (argc < 1 || argc > 2 || (argc == 2 && argv[1].type != ATOM_BOOL))
    {
        return atom_error(vm, "os.kill expects a process and optional force boolean");
    }
    Process *process = owned(vm, argv[0]);
    if (!process)
    {
        return ATOM_RUNTIME_ERROR;
    }
    if (process->finished || process->exited)
    {
        *out = atom_bool(false);
        return ATOM_OK;
    }
    int code = uv_process_kill(&process->child, argc == 2 && argv[1].as.boolean ? SIGKILL : SIGTERM);
    if (code < 0 && code != UV_ESRCH)
    {
        return file_error(vm, "terminate process", code);
    }
    *out = atom_bool(code == 0);
    return ATOM_OK;
}
