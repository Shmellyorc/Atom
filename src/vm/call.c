#include "frame.h"
#include "stack.h"
#include "task/coroutine.h"
#ifdef ATOM_WITH_JIT
#include "jit/jit.h"
#endif

static AtomStatus closure(const ProgramData *program, const Prototype *proto, AtomValue *out)
{
    size_t count = proto->capture_count;
    Function *fun;
    if (count > (SIZE_MAX - sizeof(*fun)) / sizeof(*fun->captures))
    {
        return ATOM_NO_MEMORY;
    }
    fun = mem_alloc(sizeof(*fun) + count * sizeof(*fun->captures));
    if (!fun)
    {
        return ATOM_NO_MEMORY;
    }
    fun->prototype = proto;
    fun->program = program;
    fun->capture_count = proto->capture_count;
    *out = value_object(ATOM_FUNCTION, fun);
    return ATOM_OK;
}

AtomStatus vm_closure(Frame *frame, unsigned index, AtomValue *out)
{
    const ProgramData *program = frame->function->program;
    const Prototype *proto = program->functions[index];
    AtomStatus status = closure(program, proto, out);
    if (status != ATOM_OK)
    {
        return status;
    }
    Function *fun = (Function *)out->as.object;
    for (size_t i = 0; i < proto->capture_count; ++i)
    {
        Capture cap = proto->captures[i];
        if (cap.parent_cell)
        {
            fun->captures[i] = &frame->cells[cap.slot];
        }
        else
        {
            fun->captures[i] = frame->function->captures[cap.slot];
        }
    }
    return ATOM_OK;
}

AtomStatus vm_native(AtomNative callback, void *context, AtomValue *out)
{
    Function *function = mem_alloc(sizeof(*function));
    if (!function)
    {
        return ATOM_NO_MEMORY;
    }
    function->native = callback;
    function->context = context;
    *out = value_object(ATOM_FUNCTION, function);
    return ATOM_OK;
}

AtomStatus vm_run_frame(AtomVM *vm, Frame *frame, AtomValue *out)
{
    if (!frame->native)
    {
        const Function *function = frame->function;
        if (vm->native_program == function->program)
        {
            frame->native = vm->native_entries[function->prototype->index];
        }
        else if (function->program->native_entries)
        {
            frame->native = function->program->native_entries[function->prototype->index];
        }
#ifdef ATOM_WITH_JIT
        else if (vm->config.jit)
        {
            frame->native = jit_entry(vm, function->prototype, false);
            frame->jit = frame->native != NULL;
        }
#endif
    }
    return frame->native ? vm_native_entry(vm, frame, frame->native, frame->jit, out)
                         : vm_dispatch(vm, frame, out);
}

static const Function *guarded_call_target(const Function *function)
{
    unsigned capture = function->prototype->stack_call_capture;
    if (!capture)
    {
        return NULL;
    }
    AtomValue value = function->captures[capture - 1]->value;
    return value.type == ATOM_FUNCTION ? (const Function *)value.as.object : NULL;
}

static bool can_use_stack(const Function *function)
{
    if (function->prototype->stack_frame_safe)
    {
        return true;
    }
    const Function *target = guarded_call_target(function);
    // A verified self-call or reciprocal pair cannot suspend or rewrite the checked captures.
    return target == function || (target && target->prototype && target->program == function->program &&
                                  guarded_call_target(target) == function);
}

static AtomStatus run_frame(AtomVM *vm,
                            const Function *function,
                            const AtomValue *exports,
                            size_t argc,
                            const AtomValue *args,
                            AtomValue *out)
{
    const Prototype *proto = function->prototype;
    size_t fixed = proto->parameters - proto->variadic;
    if (argc < proto->required || (!proto->variadic && argc > fixed))
    {
        return vm_fail(vm,
                       ATOM_RUNTIME_ERROR,
                       NULL,
                       (Location){ 0 },
                       "%s received %zu arguments, expected %u to %zu%s",
                       proto->name,
                       argc,
                       proto->required,
                       fixed,
                       proto->variadic ? " or more" : "");
    }

    typedef struct
    {
        Frame frame;
        AtomValue regs[];
    } SuspendedFrame;
    Frame local_frame;
    bool suspendable = vm->coroutine && vm->yield_barrier == 0 && !can_use_stack(function);
    enum
    {
        INLINE_REGISTERS = 32
    };
#if defined(__STDC_NO_VLA__) || defined(_MSC_VER)
    AtomValue small[INLINE_REGISTERS];
#else
    size_t stack_slots = proto->registers;
    if (suspendable || !stack_slots || stack_slots > INLINE_REGISTERS)
    {
        stack_slots = 1;
    }
    AtomValue small[stack_slots];
#endif
    Frame *frame = &local_frame;
    AtomValue *regs = small;
    if (suspendable)
    {
        size_t count = proto->registers;
        if (count > (SIZE_MAX - sizeof(SuspendedFrame)) / sizeof(*regs))
        {
            return ATOM_NO_MEMORY;
        }
        SuspendedFrame *saved = mem_alloc(sizeof(*saved) + count * sizeof(*regs));
        if (!saved)
        {
            return ATOM_NO_MEMORY;
        }
        frame = &saved->frame;
        regs = saved->regs;
    }
    else if (proto->registers > INLINE_REGISTERS)
    {
        regs = mem_array(proto->registers, sizeof(*regs), false);
        if (!regs)
        {
            return ATOM_NO_MEMORY;
        }
    }
    Cell *cells = proto->cells ? mem_array(proto->cells, sizeof(*cells), false) : NULL;
    if (proto->cells && !cells)
    {
        return ATOM_NO_MEMORY;
    }
    size_t passed = argc < fixed ? argc : fixed;
    if (passed == 1)
    {
        regs[0] = args[0];
    }
    else if (passed > 1)
    {
        memcpy(regs, args, passed * sizeof(*regs));
    }
    for (size_t i = passed; i < proto->registers; ++i)
    {
        regs[i] = value_unset();
    }
    if (proto->variadic)
    {
        size_t rest = argc - passed;
        const AtomValue *items = rest ? args + passed : NULL;
        AtomStatus status = table_array_copy(items, rest, &regs[fixed]);
        if (status != ATOM_OK)
        {
            return status;
        }
    }
    if (cells)
    {
        for (unsigned i = 0; i < proto->cells; ++i)
        {
            cells[i].value = value_unset();
        }
        for (unsigned i = 0; i < proto->parameters; ++i)
        {
            if (proto->parameter_cells[i] != UINT32_MAX)
            {
                cells[proto->parameter_cells[i]].value = regs[i];
            }
        }
    }

    frame->caller = vm->frame;
    frame->function = function;
    frame->exports = exports ? *exports : (AtomValue){ 0 };
    frame->regs = regs;
    frame->cells = cells;
    frame->iterators = NULL;
    frame->temporary_record = NULL;
    frame->pc = frame->current = 0;
    frame->coroutine_depth = suspendable ? vm->depth - vm->coroutine_base : 0;
    memset(frame->local_handlers, 0, sizeof(frame->local_handlers));
    frame->handlers = frame->local_handlers;
    frame->handler_count = 0;
    frame->handler_capacity = sizeof(frame->local_handlers) / sizeof(*frame->local_handlers);
    frame->pending = (AtomValue){ 0 };
    // A member target is inactive until its storage is set. Clear its managed references.
    frame->member_target.layout = NULL;
    frame->member_target.storage = NULL;
    frame->native = NULL;
    frame->jit = frame->has_pending = frame->done = false;
    frame->binding_slots = NULL;
    vm->frame = frame;
    AtomStatus status = vm_run_frame(vm, frame, out);
    if (status != ATOM_OK && status != ATOM_SUSPENDED)
    {
        vm_trace(vm);
    }
    vm->frame = frame->caller;
    return status;
}

static AtomStatus
execute(AtomVM *vm, const Function *func, size_t argc, const AtomValue *args, AtomValue *out, Packed **cache)
{
    if (vm->depth >= vm->config.call_limit)
    {
        return vm_fail(vm, ATOM_LIMIT, NULL, (Location){ 0 }, "call depth limit exceeded");
    }
    if (!vm_stack_available(vm))
    {
        return vm_stack_error(vm);
    }
    if (func->target.type == ATOM_FUNCTION)
    {
        return vm_execute_bound(vm, func, argc, args, out);
    }
    ++vm->depth;
    AtomStatus status;
    if (func->native)
    {
        *out = atom_null();
        ++vm->yield_barrier;
        if (cache && vm->ffi_record_call)
        {
            status = vm->ffi_record_call(vm, func->native, func->context, argc, args, out, cache);
        }
        else
        {
            status = func->native(vm, func->context, argc, args, out);
        }
        --vm->yield_barrier;
    }
    else
    {
        status = run_frame(vm, func, NULL, argc, args, out);
    }
    --vm->depth;
    return status;
}

AtomStatus vm_execute(AtomVM *vm, AtomValue value, size_t argc, const AtomValue *args, AtomValue *out)
{
    if (value.type != ATOM_FUNCTION)
    {
        return vm_fail(vm, ATOM_RUNTIME_ERROR, NULL, (Location){ 0 }, "cannot call %s", value_name(value));
    }
    return execute(vm, (const Function *)value.as.object, argc, args, out, NULL);
}

AtomStatus vm_execute_record(
    AtomVM *vm, AtomValue value, size_t argc, const AtomValue *args, AtomValue *out, Packed **cache)
{
    if (value.type != ATOM_FUNCTION)
    {
        return vm_execute(vm, value, argc, args, out);
    }
    return execute(vm, (const Function *)value.as.object, argc, args, out, cache);
}

AtomStatus vm_program(AtomVM *vm, const ProgramData *data, AtomValue exports, AtomValue *out)
{
    if (vm->depth >= vm->config.call_limit)
    {
        return vm_fail(vm, ATOM_LIMIT, NULL, (Location){ 0 }, "call depth limit exceeded");
    }
    if (!vm_stack_available(vm))
    {
        return vm_stack_error(vm);
    }
    // The module body has no captures and cannot suspend past this call.
    const Function root = { .program = data, .prototype = data->functions[0] };
    ++vm->depth;
    ++vm->yield_barrier;
    AtomStatus status = run_frame(vm, &root, &exports, 0, NULL, out);
    --vm->yield_barrier;
    --vm->depth;
    return status;
}
