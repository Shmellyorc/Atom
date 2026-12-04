#include "frame.h"
#include "task/coroutine.h"
#ifdef ATOM_WITH_JIT
#include "jit/jit.h"
#endif

static AtomStatus closure(const ProgramData *program, const Prototype *proto, AtomValue *out)
{
    Function *fun = mem_alloc(sizeof(*fun) + proto->capture_count * sizeof(*fun->captures));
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

static bool binds_receiver(AtomValue function)
{
    if (function.type != ATOM_FUNCTION)
    {
        return false;
    }
    const Function *target = (const Function *)function.as.object;
    return target->prototype && target->prototype->receiver;
}

AtomStatus vm_member(AtomVM *vm, AtomValue receiver, AtomValue member, AtomValue *out)
{
    if (!value_table(receiver))
    {
        return vm_fail(vm,
                       ATOM_RUNTIME_ERROR,
                       NULL,
                       (Location){ 0 },
                       "cannot access a member of %s",
                       value_name(receiver));
    }
    table_read_member(vm, receiver, member, out);
    if (receiver.type != ATOM_MODULE && binds_receiver(*out))
    {
        Function *bound = mem_alloc(sizeof(*bound));
        if (!bound)
        {
            return ATOM_NO_MEMORY;
        }
        bound->target = *out;
        bound->receiver = receiver;
        *out = value_object(ATOM_FUNCTION, bound);
    }
    return ATOM_OK;
}

AtomStatus vm_method(AtomVM *vm, AtomValue *callee, AtomValue key, AtomValue *receiver)
{
    AtomValue object = *callee;
    *receiver = atom_null();
    if (!value_table(object))
    {
        return value_get(vm, object, key, true, callee);
    }
    table_read_member(vm, object, key, callee);
    if (object.type != ATOM_MODULE && binds_receiver(*callee))
    {
        *receiver = object;
    }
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

static AtomStatus run_frame(
    AtomVM *vm, const Function *function, AtomValue exports, size_t argc, const AtomValue *args, AtomValue *out)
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
    AtomValue small[32];
    Frame *frame = &local_frame;
    AtomValue *regs = small;
    if (suspendable)
    {
        SuspendedFrame *saved = mem_alloc(sizeof(*saved) + proto->registers * sizeof(*regs));
        if (!saved)
        {
            return ATOM_NO_MEMORY;
        }
        frame = &saved->frame;
        regs = saved->regs;
    }
    else if (proto->registers > sizeof(small) / sizeof(*small))
    {
        regs = mem_alloc(proto->registers * sizeof(*regs));
        if (!regs)
        {
            return ATOM_NO_MEMORY;
        }
    }
    Cell *cells = proto->cells ? mem_alloc(proto->cells * sizeof(*cells)) : NULL;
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
            if (proto->parameter_cells[i] != UINT8_MAX)
            {
                cells[proto->parameter_cells[i]].value = regs[i];
            }
        }
    }

    *frame =
        (Frame){ .caller = vm->frame, .function = function, .exports = exports, .regs = regs, .cells = cells };
    if (suspendable)
    {
        frame->coroutine_depth = vm->depth - vm->coroutine_base;
    }
    frame->handlers = frame->local_handlers;
    frame->handler_capacity = sizeof(frame->local_handlers) / sizeof(*frame->local_handlers);
    vm->frame = frame;
    AtomStatus status = vm_run_frame(vm, frame, out);
    if (status != ATOM_OK && status != ATOM_SUSPENDED)
    {
        vm_trace(vm);
    }
    vm->frame = frame->caller;
    return status;
}

AtomStatus vm_execute(AtomVM *vm, AtomValue value, size_t argc, const AtomValue *args, AtomValue *out)
{
    if (value.type != ATOM_FUNCTION)
    {
        return vm_fail(vm, ATOM_RUNTIME_ERROR, NULL, (Location){ 0 }, "cannot call %s", value_name(value));
    }
    if (vm->depth >= vm->config.call_limit)
    {
        return vm_fail(vm, ATOM_LIMIT, NULL, (Location){ 0 }, "call depth limit exceeded");
    }
    Function *func = (Function *)value.as.object;
    ++vm->depth;
    AtomStatus status;
    if (func->target.type == ATOM_FUNCTION)
    {
        AtomValue small[16];
        AtomValue *argv = argc < 16                          ? small
                          : argc >= SIZE_MAX / sizeof(*argv) ? NULL
                                                             : mem_alloc((argc + 1) * sizeof(*argv));
        if (argv)
        {
            argv[0] = func->receiver;
            if (argc)
            {
                memcpy(argv + 1, args, argc * sizeof(*argv));
            }
            status = vm_execute(vm, func->target, argc + 1, argv, out);
        }
        else
        {
            status = ATOM_NO_MEMORY;
        }
    }
    else if (func->native)
    {
        *out = atom_null();
        ++vm->yield_barrier;
        status = func->native(vm, func->context, argc, args, out);
        --vm->yield_barrier;
    }
    else
    {
        status = run_frame(vm, func, atom_null(), argc, args, out);
    }
    --vm->depth;
    return status;
}

AtomStatus vm_execute_method(AtomVM *vm, AtomValue target, size_t argc, const AtomValue *args, AtomValue *out)
{
    // A bound call consumes one depth for the wrapper and another for its target.
    if (vm->depth >= vm->config.call_limit)
    {
        return vm_fail(vm, ATOM_LIMIT, NULL, (Location){ 0 }, "call depth limit exceeded");
    }
    ++vm->depth;
    AtomStatus status = vm_execute(vm, target, argc, args, out);
    --vm->depth;
    return status;
}

AtomStatus vm_program(AtomVM *vm, const ProgramData *data, AtomValue exports, AtomValue *out)
{
    if (vm->depth >= vm->config.call_limit)
    {
        return vm_fail(vm, ATOM_LIMIT, NULL, (Location){ 0 }, "call depth limit exceeded");
    }
    // The module body has no captures and cannot suspend past this call.
    const Function root = { .program = data, .prototype = data->functions[0] };
    ++vm->depth;
    ++vm->yield_barrier;
    AtomStatus status = run_frame(vm, &root, exports, 0, NULL, out);
    --vm->yield_barrier;
    --vm->depth;
    return status;
}
