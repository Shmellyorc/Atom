#include "coroutine.h"
#include "vm/stack.h"

typedef enum
{
    READY,
    RUNNING,
    SUSPENDED,
    RETURNED,
    FAILED,
    CANCELLED
} CoroutineState;

typedef struct Coroutine
{
    void *owner;
    Frame *leaf;
    AtomValue function, result;
    size_t argc;
    CoroutineState state;
    AtomValue args[];
} Coroutine;

static Coroutine *owned(AtomVM *vm, AtomValue value)
{
    if (value.type == ATOM_COROUTINE)
    {
        Coroutine *coroutine = (Coroutine *)value.as.object;
        if (coroutine->owner == vm->identity)
        {
            return coroutine;
        }
    }
    atom_error(vm, "expected a coroutine owned by this VM");
    return NULL;
}

AtomStatus coroutine_create(AtomVM *vm, AtomValue function, size_t argc, const AtomValue *args, AtomValue *out)
{
    if (function.type != ATOM_FUNCTION)
    {
        return atom_error(vm, "coroutine requires a function");
    }
    void *owner = vm_identity(vm);
    if (!owner || argc > (SIZE_MAX - sizeof(Coroutine)) / sizeof(AtomValue))
    {
        return ATOM_NO_MEMORY;
    }
    Coroutine *coroutine = mem_alloc(sizeof(*coroutine) + argc * sizeof(*coroutine->args));
    if (!coroutine)
    {
        return ATOM_NO_MEMORY;
    }
    coroutine->owner = owner;
    coroutine->function = function;
    coroutine->argc = argc;
    if (argc)
    {
        memcpy(coroutine->args, args, argc * sizeof(*args));
    }
    *out = value_object(ATOM_COROUTINE, coroutine);
    return ATOM_OK;
}

AtomStatus coroutine_suspend(AtomVM *vm, Frame *frame, AtomValue value)
{
    if (!vm->coroutine || vm->yield_barrier)
    {
        return atom_error(vm, "yield requires a coroutine with a script-only call stack");
    }
    vm->coroutine->leaf = frame;
    vm->coroutine->result = value;
    return ATOM_SUSPENDED;
}

static AtomStatus resume_frames(AtomVM *vm, Frame *frame, bool cancelling, AtomValue *out)
{
    if (!cancelling && (vm->coroutine_base >= vm->config.call_limit ||
                        frame->coroutine_depth > vm->config.call_limit - vm->coroutine_base))
    {
        return vm_fail(vm, ATOM_LIMIT, NULL, (Location){ 0 }, "coroutine exceeds the remaining call depth");
    }
    AtomStatus status = cancelling ? vm_accept_error(vm, frame, ATOM_CANCELLED) : ATOM_OK;
    AtomValue result = atom_null();
    while (frame)
    {
        vm->frame = frame;
        vm->depth = vm->coroutine_base + frame->coroutine_depth;
        if (status == ATOM_OK)
        {
            status = vm_run_frame(vm, frame, &result);
        }
        if (status == ATOM_SUSPENDED)
        {
            return status;
        }
        if (cancelling && status == ATOM_OK)
        {
            status = ATOM_CANCELLED;
        }
        if (status != ATOM_OK && status != ATOM_CANCELLED)
        {
            vm_trace(vm);
        }
        frame = frame->caller;
        if (!frame)
        {
            break;
        }
        vm->frame = frame;
        if (status == ATOM_OK)
        {
            Instruction call = instruction_at(frame->function->prototype, frame->current);
            frame->regs[call.a] = result;
        }
        else
        {
            status = vm_accept_error(vm, frame, status);
        }
    }
    if (status == ATOM_OK)
    {
        *out = result;
    }
    return status;
}

static AtomStatus run_coroutine(AtomVM *vm, Coroutine *coroutine, bool cancelling, AtomValue *out)
{
    if (!vm_stack_available(vm))
    {
        return vm_stack_error(vm);
    }
    bool initial = coroutine->state == READY;
    Coroutine *saved = vm->coroutine;
    Frame *caller = vm->frame;
    uint32_t base = vm->coroutine_base, barrier = vm->yield_barrier, depth = vm->depth;
    Frame *leaf = coroutine->leaf;
    coroutine->leaf = NULL;
    coroutine->state = RUNNING;
    vm->coroutine = coroutine;
    vm->coroutine_base = depth;
    vm->yield_barrier = cancelling ? 1 : 0;
    vm->frame = NULL;

    AtomStatus status;
    if (initial)
    {
        status = vm_execute(vm, coroutine->function, coroutine->argc, coroutine->args, out);
        coroutine->function = atom_null();
        for (size_t i = 0; i < coroutine->argc; ++i)
        {
            coroutine->args[i] = atom_null();
        }
        coroutine->argc = 0;
    }
    else
    {
        status = resume_frames(vm, leaf, cancelling, out);
    }

    vm->frame = caller;
    vm->depth = depth;
    vm->coroutine = saved;
    vm->coroutine_base = base;
    vm->yield_barrier = barrier;
    if (status == ATOM_SUSPENDED)
    {
        coroutine->state = SUSPENDED;
        *out = coroutine->result;
        coroutine->result = atom_null();
        return ATOM_OK;
    }
    if (status == ATOM_CANCELLED)
    {
        coroutine->state = CANCELLED;
        *out = atom_bool(true);
        return ATOM_OK;
    }
    coroutine->state = status == ATOM_OK ? RETURNED : FAILED;
    return status;
}

AtomStatus coroutine_resume(AtomVM *vm, AtomValue value, AtomValue *out)
{
    Coroutine *coroutine = owned(vm, value);
    if (!coroutine)
    {
        return ATOM_RUNTIME_ERROR;
    }
    if (coroutine->state != READY && coroutine->state != SUSPENDED)
    {
        return atom_error(vm, "coroutine cannot be resumed in its current state");
    }
    return run_coroutine(vm, coroutine, false, out);
}

AtomStatus coroutine_cancel(AtomVM *vm, AtomValue value, AtomValue *out)
{
    Coroutine *coroutine = owned(vm, value);
    if (!coroutine)
    {
        return ATOM_RUNTIME_ERROR;
    }
    if (coroutine->state == RUNNING)
    {
        return atom_error(vm, "cannot cancel the running coroutine");
    }
    if (coroutine->state == SUSPENDED)
    {
        return run_coroutine(vm, coroutine, true, out);
    }
    bool changed = coroutine->state == READY;
    if (changed)
    {
        coroutine->state = CANCELLED;
        coroutine->leaf = NULL;
        coroutine->function = atom_null();
        for (size_t i = 0; i < coroutine->argc; ++i)
        {
            coroutine->args[i] = atom_null();
        }
        coroutine->argc = 0;
    }
    *out = atom_bool(changed);
    return ATOM_OK;
}

AtomStatus coroutine_status(AtomVM *vm, AtomValue value, AtomValue *out)
{
    Coroutine *coroutine = owned(vm, value);
    if (!coroutine)
    {
        return ATOM_RUNTIME_ERROR;
    }
    static const char *const names[] = { "ready", "running", "suspended", "returned", "failed", "cancelled" };
    const char *name = names[coroutine->state];
    return atom_string(name, strlen(name), out);
}
