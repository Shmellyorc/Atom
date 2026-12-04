#include "frame.h"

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

AtomStatus
vm_execute_bound(AtomVM *vm, const Function *function, size_t argc, const AtomValue *args, AtomValue *out)
{
    AtomValue small[16];
    AtomValue *argv = small;
    if (argc >= SIZE_MAX / sizeof(*argv))
    {
        return ATOM_NO_MEMORY;
    }
    ++vm->depth;
    if (argc >= sizeof(small) / sizeof(*small))
    {
        argv = mem_alloc((argc + 1) * sizeof(*argv));
    }
    AtomStatus status = ATOM_NO_MEMORY;
    if (argv)
    {
        argv[0] = function->receiver;
        if (argc)
        {
            memcpy(argv + 1, args, argc * sizeof(*argv));
        }
        status = vm_execute(vm, function->target, argc + 1, argv, out);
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
