#include "worker.h"
#include <math.h>

typedef enum
{
    WORKER_RUNNING,
    WORKER_DONE,
    WORKER_FAILED,
    WORKER_CANCELLED
} WorkerState;

typedef struct Worker
{
    struct Worker *next;
    uv_thread_t thread;
    uv_mutex_t mutex;
    uv_cond_t condition;
    AtomVM *vm;
    void *owner;
    bool timer;
    uint64_t started, duration;
    WorkerState state;
    AtomValue function, result;
    AtomDiagnostic diagnostic;
    Buffer console;
    size_t argc;
    AtomValue args[];
} Worker;

AtomStatus task_duration(AtomVM *vm, AtomValue value, uint64_t *out)
{
    if (value.type == ATOM_NULL)
    {
        *out = UINT64_MAX;
        return ATOM_OK;
    }
    double seconds = value.type == ATOM_INT     ? (double)value.as.integer
                     : value.type == ATOM_UINT  ? (double)value.as.unsigned_integer
                     : value.type == ATOM_FLOAT ? value.as.real
                                                : -1;
    double nanos = seconds * 1e9;
    if (!isfinite(nanos) || nanos < 0 || nanos >= 0x1p64)
    {
        return atom_error(vm, "timeout must be a nonnegative duration in seconds");
    }
    *out = (uint64_t)ceil(nanos);
    return ATOM_OK;
}

AtomStatus task_pause(AtomVM *vm, uv_mutex_t *mutex, uv_cond_t *condition, uint64_t start, uint64_t duration)
{
    if (atomic_load_explicit(&vm->interrupted, memory_order_relaxed))
    {
        return ATOM_INTERRUPTED;
    }
    uint64_t elapsed = uv_hrtime() - start;
    if (duration != UINT64_MAX && elapsed >= duration)
    {
        return atom_error(vm, "task operation timed out");
    }
    uint64_t wait = UINT64_C(10000000);
    if (duration != UINT64_MAX && duration - elapsed < wait)
    {
        wait = duration - elapsed;
    }
    int result = uv_cond_timedwait(condition, mutex, wait);
    return result == 0 || result == UV_ETIMEDOUT ? ATOM_OK : atom_error(vm, uv_strerror(result));
}

static bool capture_output(void *context, const char *text, size_t length)
{
    return buf_write(&((Worker *)context)->console, text, length);
}

static void finalize_worker(void *object, void *context)
{
    (void)context;
    Worker *worker = object;
    uv_cond_destroy(&worker->condition);
    uv_mutex_destroy(&worker->mutex);
}

static void run_worker(void *context)
{
    Worker *worker = context;
    bool attached = atom_thread_attach();
    AtomVM *vm = worker->vm;
    AtomValue result = atom_null();
    AtomStatus status =
        attached ? atom_call(vm, worker->function, worker->argc, worker->args, &result) : ATOM_IO_ERROR;
    AtomDiagnostic diagnostic =
        attached ? *atom_diagnostic(vm)
                 : (AtomDiagnostic){ .status = ATOM_IO_ERROR, .message = "cannot attach worker to collector" };
    uv_mutex_lock(&worker->mutex);
    if (attached)
    {
        worker->vm = NULL;
    }
    uv_mutex_unlock(&worker->mutex);
    if (attached)
    {
        atom_vm_free(vm);
    }
    uv_mutex_lock(&worker->mutex);
    worker->result = result;
    worker->diagnostic = diagnostic;
    worker->state = status == ATOM_OK            ? WORKER_DONE
                    : status == ATOM_INTERRUPTED ? WORKER_CANCELLED
                                                 : WORKER_FAILED;
    uv_cond_broadcast(&worker->condition);
    uv_mutex_unlock(&worker->mutex);
    if (attached)
    {
        atom_thread_detach();
    }
}

static void join_worker(Worker **link)
{
    Worker *worker = *link;
    uv_thread_join(&worker->thread);
    if (worker->vm)
    {
        atom_vm_free(worker->vm);
        worker->vm = NULL;
    }
    *link = worker->next;
    worker->next = NULL;
}

static void reap_workers(AtomVM *vm)
{
    for (Worker **link = &vm->workers; *link;)
    {
        Worker *worker = *link;
        uv_mutex_lock(&worker->mutex);
        bool finished = worker->state != WORKER_RUNNING;
        uv_mutex_unlock(&worker->mutex);
        if (finished)
        {
            join_worker(link);
        }
        else
        {
            link = &worker->next;
        }
    }
}

void worker_dispose(AtomVM *vm)
{
    for (Worker *worker = vm->workers; worker; worker = worker->next)
    {
        uv_mutex_lock(&worker->mutex);
        if (worker->state == WORKER_RUNNING)
        {
            atom_interrupt(worker->vm);
        }
        uv_mutex_unlock(&worker->mutex);
    }
    while (vm->workers)
    {
        join_worker(&vm->workers);
    }
}

static Worker *owned(AtomVM *vm, AtomValue value)
{
    if (value.type == ATOM_TASK)
    {
        Worker *worker = (Worker *)value.as.object;
        if (worker->owner == vm->identity)
        {
            return worker;
        }
    }
    atom_error(vm, "expected a worker task owned by this VM");
    return NULL;
}

static AtomStatus new_worker(AtomVM *vm, size_t argc, Worker **out)
{
    if (argc > (SIZE_MAX - sizeof(Worker)) / sizeof(AtomValue))
    {
        return ATOM_NO_MEMORY;
    }
    void *owner = vm_identity(vm);
    Worker *worker = mem_alloc(sizeof(*worker) + argc * sizeof(AtomValue));
    if (!worker || !owner)
    {
        return ATOM_NO_MEMORY;
    }
    int result = uv_mutex_init(&worker->mutex);
    if (result < 0)
    {
        return atom_error(vm, uv_strerror(result));
    }
    result = uv_cond_init(&worker->condition);
    if (result < 0)
    {
        uv_mutex_destroy(&worker->mutex);
        return atom_error(vm, uv_strerror(result));
    }
    mem_finalize(worker, finalize_worker);
    worker->owner = owner;
    worker->argc = argc;
    *out = worker;
    return ATOM_OK;
}

AtomStatus worker_timer(AtomVM *vm, uint64_t duration, AtomValue *out)
{
    Worker *worker = NULL;
    AtomStatus status = new_worker(vm, 0, &worker);
    if (status != ATOM_OK)
    {
        return status;
    }
    worker->timer = true;
    worker->started = uv_hrtime();
    worker->duration = duration;
    *out = value_object(ATOM_TASK, worker);
    return ATOM_OK;
}

static uint64_t check_timer(Worker *worker)
{
    if (!worker->timer || worker->state != WORKER_RUNNING)
    {
        return UINT64_MAX;
    }
    uint64_t elapsed = uv_hrtime() - worker->started;
    if (elapsed < worker->duration)
    {
        return worker->duration - elapsed;
    }
    worker->state = WORKER_DONE;
    return 0;
}

static AtomStatus
spawn(AtomVM *vm, AtomValue function, const char *builtin, size_t argc, const AtomValue *args, AtomValue *out)
{
    reap_workers(vm);
    Worker *worker = NULL;
    AtomStatus status = new_worker(vm, argc, &worker);
    if (status != ATOM_OK)
    {
        return status;
    }
    AtomConfig config = {
        .write = capture_output,
        .write_context = worker,
        .core_only = vm->config.core_only,
        .instruction_limit = vm->config.instruction_limit,
        .call_limit = vm->config.call_limit,
        .allow_files = vm->config.allow_files,
        .allow_network = vm->config.allow_network,
        .modules = vm->config.modules,
        .module_count = vm->config.module_count,
        .heap_limit = vm->config.heap_limit,
    };
    if (vm->config.share_loaders_with_workers)
    {
        config.share_loaders_with_workers = true;
        config.load_module = vm->config.load_module;
        config.release_module = vm->config.release_module;
        config.module_context = vm->config.module_context;
        config.load_resource = vm->config.load_resource;
        config.resource_context = vm->config.resource_context;
    }
    AtomVM *child = atom_vm_new(&config);
    if (!child)
    {
        return ATOM_NO_MEMORY;
    }
    if (config.share_loaders_with_workers)
    {
        child->native_program = vm->native_program;
        child->native_entries = vm->native_entries;
        child->native_modules = vm->native_modules;
        child->native_module_count = vm->native_module_count;
        child->native_module_index = vm->native_module_index;
    }
    Transfer transfer;
    status = transfer_begin(vm, child, &transfer);
    if (status == ATOM_OK && builtin)
    {
        AtomValue key;
        status = atom_string(builtin, strlen(builtin), &key);
        if (status == ATOM_OK && !table_lookup(child->builtins, key, &worker->function))
        {
            status = atom_error(vm, "asynchronous operation is unavailable");
        }
    }
    else if (status == ATOM_OK)
    {
        status = transfer_value(vm, &transfer, function, &worker->function);
    }
    for (size_t i = 0; status == ATOM_OK && i < argc; ++i)
    {
        status = transfer_value(vm, &transfer, args[i], worker->args + i);
    }
    if (status != ATOM_OK)
    {
        atom_vm_free(child);
        return status;
    }
    worker->vm = child;
    int result = uv_thread_create(&worker->thread, run_worker, worker);
    if (result < 0)
    {
        atom_vm_free(child);
        return atom_error(vm, uv_strerror(result));
    }
    worker->next = vm->workers;
    vm->workers = worker;
    vm->dispose_workers = worker_dispose;
    *out = value_object(ATOM_TASK, worker);
    return ATOM_OK;
}

AtomStatus worker_spawn(AtomVM *vm, AtomValue function, size_t argc, const AtomValue *args, AtomValue *out)
{
    if (function.type != ATOM_FUNCTION)
    {
        return atom_error(vm, "task.spawn expects a script function");
    }
    return spawn(vm, function, NULL, argc, args, out);
}

AtomStatus
worker_spawn_builtin(AtomVM *vm, const char *name, size_t argc, const AtomValue *args, AtomValue *out)
{
    return spawn(vm, atom_null(), name, argc, args, out);
}

void worker_drain(AtomVM *vm, AtomValue value)
{
    Worker *worker = (Worker *)value.as.object;
    Worker **link = &vm->workers;
    while (*link && *link != worker)
    {
        link = &(*link)->next;
    }
    if (*link)
    {
        join_worker(link);
    }
}

AtomStatus worker_wait(AtomVM *vm, AtomValue value, uint64_t duration, AtomValue *out)
{
    Worker *worker = owned(vm, value);
    if (!worker)
    {
        return ATOM_RUNTIME_ERROR;
    }
    uint64_t start = uv_hrtime();
    AtomStatus status = ATOM_OK;
    uv_mutex_lock(&worker->mutex);
    while (worker->state == WORKER_RUNNING && status == ATOM_OK)
    {
        uint64_t timer = check_timer(worker);
        if (worker->state != WORKER_RUNNING)
        {
            break;
        }
        if (timer < UINT64_C(10000000) && duration == UINT64_MAX)
        {
            if (atomic_load_explicit(&vm->interrupted, memory_order_relaxed))
            {
                status = ATOM_INTERRUPTED;
            }
            else
            {
                int code = uv_cond_timedwait(&worker->condition, &worker->mutex, timer);
                if (code != 0 && code != UV_ETIMEDOUT)
                {
                    status = atom_error(vm, uv_strerror(code));
                }
            }
        }
        else
        {
            status = task_pause(vm, &worker->mutex, &worker->condition, start, duration);
        }
    }
    WorkerState state = worker->state;
    AtomValue result = worker->result;
    AtomDiagnostic diagnostic = worker->diagnostic;
    uv_mutex_unlock(&worker->mutex);
    if (state != WORKER_RUNNING)
    {
        worker_drain(vm, value);
    }
    if (status != ATOM_OK)
    {
        return status;
    }
    if (state == WORKER_CANCELLED)
    {
        return atom_error(vm, "worker was cancelled");
    }
    if (state == WORKER_FAILED)
    {
        status = vm_fail(vm,
                         ATOM_RUNTIME_ERROR,
                         diagnostic.filename,
                         (Location){ diagnostic.line, diagnostic.column },
                         "worker failed: %s",
                         diagnostic.message ? diagnostic.message : "execution failed");
        vm->diagnostic.trace = diagnostic.trace;
        return status;
    }
    Transfer transfer;
    status = transfer_begin(NULL, vm, &transfer);
    return status == ATOM_OK ? transfer_value(vm, &transfer, result, out) : status;
}

AtomStatus worker_status(AtomVM *vm, AtomValue value, AtomValue *out)
{
    Worker *worker = owned(vm, value);
    if (!worker)
    {
        return ATOM_RUNTIME_ERROR;
    }
    static const char *const names[] = { "running", "returned", "failed", "cancelled" };
    uv_mutex_lock(&worker->mutex);
    check_timer(worker);
    const char *name = names[worker->state];
    uv_mutex_unlock(&worker->mutex);
    return atom_string(name, strlen(name), out);
}

AtomStatus worker_cancel(AtomVM *vm, AtomValue value, AtomValue *out)
{
    Worker *worker = owned(vm, value);
    if (!worker)
    {
        return ATOM_RUNTIME_ERROR;
    }
    uv_mutex_lock(&worker->mutex);
    check_timer(worker);
    bool running = worker->state == WORKER_RUNNING;
    if (running && worker->timer)
    {
        worker->state = WORKER_CANCELLED;
    }
    else if (running)
    {
        atom_interrupt(worker->vm);
    }
    uv_mutex_unlock(&worker->mutex);
    *out = atom_bool(running);
    return ATOM_OK;
}

AtomStatus worker_output(AtomVM *vm, AtomValue value, AtomValue *out)
{
    Worker *worker = owned(vm, value);
    if (!worker)
    {
        return ATOM_RUNTIME_ERROR;
    }
    uv_mutex_lock(&worker->mutex);
    check_timer(worker);
    bool running = worker->state == WORKER_RUNNING;
    const char *bytes = running ? NULL : worker->console.data;
    size_t length = running ? 0 : worker->console.length;
    uv_mutex_unlock(&worker->mutex);
    return running ? atom_error(vm, "worker output is available after completion")
                   : atom_string(bytes, length, out);
}
