#include "frame.h"
#include "bytecode/native_flow.h"
#include "task/coroutine.h"
#ifdef ATOM_WITH_JIT
#include "jit/jit.h"
#endif
#ifdef ATOM_TEST_FUSION
void atom_test_fused_read(AtomVM *vm, Frame *frame, size_t pc);
#endif

static AtomStatus read_value(AtomVM *vm, AtomValue value, AtomValue *destination)
{
    if (value.type == VALUE_UNSET)
    {
        return atom_error(vm, "binding has no value yet");
    }
    *destination = value;
    return ATOM_OK;
}

static AtomStatus plain_text(AtomValue value, AtomValue *out)
{
    if (value.type == ATOM_STRING)
    {
        *out = value;
        return ATOM_OK;
    }
    Buffer bytes = { 0 };
    AtomStatus status = value_repr(value, &bytes);
    return status == ATOM_OK ? value_text(bytes.data, bytes.length, true, out) : status;
}

static AtomStatus make_range(AtomVM *vm, AtomValue low, AtomValue high, AtomValue *out)
{
    if (low.type != ATOM_INT || high.type != ATOM_INT)
    {
        return atom_error(vm, "range endpoints must be i64");
    }
    Range *range = mem_atomic(sizeof(*range));
    if (!range)
    {
        return ATOM_NO_MEMORY;
    }
    *range = (Range){ low.as.integer, high.as.integer };
    *out = value_object(ATOM_RANGE, range);
    return ATOM_OK;
}

static AtomStatus account_instruction(AtomVM *vm, bool interrupted)
{
    if (interrupted && atomic_exchange_explicit(&vm->interrupted, false, memory_order_acq_rel))
    {
        return vm_fail(vm, ATOM_INTERRUPTED, NULL, (Location){ 0 }, "execution interrupted");
    }
    if (vm->config.instruction_limit)
    {
        if (!vm->remaining)
        {
            return vm_fail(vm, ATOM_LIMIT, NULL, (Location){ 0 }, "instruction limit exceeded");
        }
        --vm->remaining;
    }
    if (vm->profile.enabled)
    {
        ++vm->profile.instructions;
    }
    return ATOM_OK;
}

static inline AtomStatus tick(AtomVM *vm, Frame *frame, size_t pc)
{
    frame->current = pc;
    frame->pc = pc + 1;
    bool interrupted = atomic_load_explicit(&vm->interrupted, memory_order_relaxed);
    // Combine the optional checks into one branch on the normal instruction path.
    if ((uint64_t)interrupted | vm->config.instruction_limit | (uint64_t)vm->profile.enabled)
    {
        return account_instruction(vm, interrupted);
    }
    return ATOM_OK;
}

static inline Packed **ffi_result_cache(AtomVM *vm, Frame *frame, const Prototype *proto, size_t pc)
{
    if (reuse_ffi_record_at(proto, pc) && vm->ffi_record_call && !vm->heap)
    {
        return &frame->temporary_record;
    }
    return NULL;
}

static AtomStatus
call_registers(AtomVM *vm, AtomValue *regs, Op op, unsigned a, unsigned b, unsigned argc, Packed **cache)
{
    if (regs[b].type == VALUE_UNSET)
    {
        return atom_error(vm, "binding has no value yet");
    }
    const AtomValue *args = regs + b + 1;
    for (unsigned i = 0; i < argc; ++i)
    {
        if (args[i].type == VALUE_UNSET)
        {
            return atom_error(vm, "argument has no value yet");
        }
    }
    AtomValue result;
    AtomStatus status;
    if (op == OP_CALL_METHOD && regs[a].type != ATOM_NULL)
    {
        if (regs[a].type == VALUE_UNSET)
        {
            return atom_error(vm, "binding has no value yet");
        }
        AtomValue target = regs[b];
        regs[b] = regs[a];
        status = vm_execute_method(vm, target, argc + 1, regs + b, &result);
    }
    else if (cache)
    {
        status = vm_execute_record(vm, regs[b], argc, args, &result, cache);
    }
    else
    {
        status = vm_execute(vm, regs[b], argc, args, &result);
    }
    if (status == ATOM_OK)
    {
        regs[a] = result;
    }
    return status;
}

static AtomStatus get_registers(AtomVM *vm, AtomValue *registers, Op op, unsigned a, unsigned b, unsigned c)
{
    AtomValue receiver = registers[op == OP_METHOD ? a : b];
    AtomValue key = registers[c];
    if (receiver.type == VALUE_UNSET || key.type == VALUE_UNSET)
    {
        return atom_error(vm, "binding has no value yet");
    }

    if (op == OP_METHOD)
    {
        return vm_method(vm, &registers[a], key, &registers[b]);
    }
    bool member = op == OP_MEMBER;
    return value_get(vm, receiver, key, member, &registers[a]);
}

static AtomStatus set_registers(AtomVM *vm, AtomValue *registers, unsigned a, unsigned b, unsigned c)
{
    AtomValue receiver = registers[a];
    AtomValue key = registers[b];
    AtomValue value = registers[c];
    if (receiver.type == VALUE_UNSET || key.type == VALUE_UNSET || value.type == VALUE_UNSET)
    {
        return atom_error(vm, "binding has no value yet");
    }

    return value_set(vm, receiver, key, value);
}

static AtomStatus read_builtin(AtomVM *vm, const Frame *frame, AtomValue key, AtomValue *out)
{
    if (frame->function->program->interactive && vm->interactive.type == ATOM_DICT &&
        table_lookup(vm->interactive, key, out))
    {
        return ATOM_OK;
    }
    const String *name = (const String *)key.as.object;
    BuiltinCache *cached = &vm->builtin_cache[name->hash % (sizeof(vm->builtin_cache) / sizeof(*cached))];
    if (cached->name == name)
    {
        *out = cached->value;
        return ATOM_OK;
    }
    if (!table_lookup(vm->builtins, key, out))
    {
        return vm_fail(vm, ATOM_RUNTIME_ERROR, NULL, (Location){ 0 }, "unknown name '%s'", name->bytes);
    }
    *cached = (BuiltinCache){ .name = name, .value = *out };
    return ATOM_OK;
}

static inline AtomStatus advance_iterator(
    AtomVM *vm, Frame *frame, unsigned result, unsigned slot, unsigned output, bool indexed, bool single_step)
{
    if (!frame->iterators)
    {
        return atom_error(vm, "uninitialized iterator");
    }
    Iterator *iterator = &frame->iterators[slot];
    AtomValue *regs = frame->regs;
    AtomValue item;
    AtomValue *key = indexed ? &regs[output] : NULL;
    AtomValue *value = indexed ? &regs[output + 1] : &item;
    AtomStatus status = ATOM_OK;
    bool more;
    if (atom_iter_fast(iterator))
    {
        more = atom_iter_advance(iterator, key, value);
    }
    else
    {
        const uint8_t *plan = frame->function->prototype->instruction_plan;
        Packed **cursor = NULL;
        if (!single_step && !vm->heap && plan && iterator->iterable.type == ATOM_PACKED &&
            (plan[frame->current] & PLAN_BORROW_RECORD))
        {
            cursor = &frame->temporary_record;
        }
        status = iterator_next_generic(vm, iterator, key, value, &more, cursor);
        if (cursor && *cursor && !more)
        {
            // The plan proves the backing record is unreachable from script after exhaustion.
            **cursor = (Packed){ 0 };
        }
    }
    if (!indexed && status == ATOM_OK && more)
    {
        regs[output] = item;
    }
    regs[result] = (AtomValue){ .type = ATOM_BOOL, .as.boolean = more };
    return status;
}

static inline bool scalar_call(AtomVM *vm, AtomValue *regs, unsigned dest, unsigned base, unsigned argc)
{
    AtomValue target = regs[base];
    if (target.type != ATOM_FUNCTION)
    {
        return false;
    }
    const Function *function = (const Function *)target.as.object;
    const Prototype *callee = function->prototype;
    return callee && (callee->native_flags & NATIVE_SCALAR_LEAF) && callee->parameters == argc &&
           vm_scalar_leaf(vm, callee, argc, regs + base + 1, regs + dest);
}

#define VM_WORD Word
#define VM_FETCH(proto, pc) ((proto)->code[pc])
#define VM_OPCODE(word) op_of(word)
#define A a_of(word)
#define B b_of(word)
#define C c_of(word)
#define X x_of(word)
#define VM_WIDE false
#define VM_STEP_PARAMETER

#define VM_DISPATCH dispatch_compact
#define VM_SCALAR_CALLS 1
#define VM_ONCE false
#include "dispatch.inc"
#undef VM_SCALAR_CALLS
#undef VM_ONCE
#undef VM_DISPATCH

#define VM_DISPATCH dispatch_compact_step
#define VM_ONCE true
#include "dispatch.inc"
#undef VM_ONCE
#undef VM_DISPATCH

#undef VM_STEP_PARAMETER
#undef VM_WIDE
#undef X
#undef C
#undef B
#undef A
#undef VM_OPCODE
#undef VM_FETCH
#undef VM_WORD

#define VM_WORD Instruction
#define VM_FETCH(proto, pc) ((proto)->wide_code[pc])
#define VM_OPCODE(word) (word).op
#define A (word.a)
#define B (word.b)
#define C (word.c)
#define X B
#define VM_WIDE true
#define VM_STEP_PARAMETER , bool once
#define VM_ONCE once
#define VM_DISPATCH dispatch_wide
#include "dispatch.inc"
#undef VM_DISPATCH
#undef VM_ONCE
#undef VM_STEP_PARAMETER
#undef VM_WIDE
#undef X
#undef C
#undef B
#undef A
#undef VM_OPCODE
#undef VM_FETCH
#undef VM_WORD

AtomStatus vm_accept_error(AtomVM *vm, Frame *frame, AtomStatus status)
{
    frame->member_target.storage = NULL;
    if (status == ATOM_CANCELLED)
    {
        while (frame->handler_count)
        {
            FrameHandler handler = frame->handlers[--frame->handler_count];
            if (!handler.cleanup)
            {
                continue;
            }
            frame->pending = (AtomValue){ .type = VALUE_CANCELLED };
            frame->has_pending = true;
            frame->pc = handler.target;
            return ATOM_OK;
        }
        return status;
    }
    if (status == ATOM_RUNTIME_ERROR && frame->handler_count)
    {
        FrameHandler handler = frame->handlers[frame->handler_count - 1];
        if (handler.cleanup)
        {
            // Finally receives the exception itself. Catch receives only the script-visible value.
            AtomStatus saved = vm_save_exception(vm, &frame->pending);
            if (saved != ATOM_OK)
            {
                return saved;
            }
        }
        else if (vm->has_raised)
        {
            frame->pending = vm->raised;
        }
        else
        {
            const char *message = vm->diagnostic.message ? vm->diagnostic.message : "runtime error";
            AtomStatus made = atom_string(message, strlen(message), &frame->pending);
            if (made != ATOM_OK)
            {
                return made;
            }
        }
        frame->has_pending = true;
        vm_clear(vm);
        --frame->handler_count;
        frame->pc = handler.target;
        return ATOM_OK;
    }
    if (vm->diagnostic.status == ATOM_OK)
    {
        vm_fail(vm,
                status,
                NULL,
                (Location){ 0 },
                "%s",
                status == ATOM_NO_MEMORY     ? "memory allocation failed"
                : status == ATOM_LIMIT       ? "instruction limit exceeded"
                : status == ATOM_INTERRUPTED ? "execution interrupted"
                                             : "operation failed");
    }
    return status;
}

AtomStatus vm_native_entry(AtomVM *vm, Frame *frame, AtomNativeEntry entry, bool jit, AtomValue *out)
{
    AtomNativeFrame native = {
        .vm = vm,
        .frame = frame,
        .result = out,
        .iterators = &frame->iterators,
        .accounting = vm->profile.enabled || vm->config.instruction_limit != 0,
    };
    if (vm->profile.enabled && entry != atom_native_interpret)
    {
        ++vm->profile.native_entries;
        if (jit)
        {
            ++vm->profile.jit_entries;
        }
        else
        {
            ++vm->profile.aot_entries;
        }
    }
    int result = entry(&native);
    if (result == -1 && frame->done)
    {
        return ATOM_OK;
    }
    if (result < -1 && result >= -1 - (int)ATOM_CANCELLED)
    {
        return (AtomStatus)(-result - 1);
    }
    return vm_fail(vm, ATOM_BYTECODE_ERROR, NULL, (Location){ 0 }, "invalid native execution state");
}

AtomStatus vm_dispatch(AtomVM *vm, Frame *frame, AtomValue *out)
{
    bool wide = frame->function->prototype->wide_code != NULL;
    if (vm->debug_step)
    {
        AtomStatus status = ATOM_OK;
        while (status == ATOM_OK && !frame->done)
        {
            if (frame->pc < frame->function->prototype->length && !vm->debug_step(vm->debug_context, frame))
            {
                return ATOM_INTERRUPTED;
            }
            status = wide ? dispatch_wide(vm, frame, out, true) : dispatch_compact_step(vm, frame, out);
        }
        return status;
    }
    return wide ? dispatch_wide(vm, frame, out, false) : dispatch_compact(vm, frame, out);
}

int atom_native_interpret(AtomNativeFrame *native)
{
    if (!native->frame->function->prototype->wide_code)
    {
        return -1 - (int)ATOM_BYTECODE_ERROR;
    }
    return -1 - (int)vm_dispatch(native->vm, native->frame, native->result);
}

int atom_native_step(AtomNativeFrame *native, unsigned pc)
{
    if (native->vm->profile.enabled)
    {
        ++native->vm->profile.runtime_steps;
    }
    native->frame->pc = pc;
    AtomStatus status = dispatch_compact_step(native->vm, native->frame, native->result);
    native->accounting = native->vm->profile.enabled || native->vm->config.instruction_limit != 0;
    if (status != ATOM_OK || native->frame->done)
    {
        return -1 - (int)status;
    }
    return (int)native->frame->pc;
}

static inline int native_call_step(AtomNativeFrame *native, unsigned pc, bool reuse)
{
    AtomVM *vm = native->vm;
    Frame *frame = native->frame;
    if (vm->profile.enabled)
    {
        ++vm->profile.runtime_steps;
    }
    AtomStatus status = tick(vm, frame, pc);
    if (status != ATOM_OK)
    {
        return -1 - (int)status;
    }
    const Prototype *proto = frame->function->prototype;
    Word word = proto->code[pc];
    Packed **cache = reuse ? ffi_result_cache(vm, frame, proto, pc) : NULL;
    if (!reuse || op_of(word) != OP_CALL || !reuse_array_pair_at(proto, pc) ||
        !vm_array_pair_leaf(vm, frame, frame->regs + b_of(word), c_of(word), frame->regs + a_of(word)))
    {
        status = call_registers(vm, frame->regs, op_of(word), a_of(word), b_of(word), c_of(word), cache);
    }
    native->accounting = vm->profile.enabled || vm->config.instruction_limit != 0;
    if (status == ATOM_SUSPENDED)
    {
        return -1 - (int)status;
    }
    if (status != ATOM_OK)
    {
        status = vm_accept_error(vm, frame, status);
    }
    return status == ATOM_OK ? (int)frame->pc : -1 - (int)status;
}

int atom_native_call(AtomNativeFrame *native, unsigned pc)
{
    return native_call_step(native, pc, true);
}

int atom_native_call_plain(AtomNativeFrame *native, unsigned pc)
{
    return native_call_step(native, pc, false);
}

int atom_native_access(AtomNativeFrame *native, unsigned pc)
{
    AtomVM *vm = native->vm;
    Frame *frame = native->frame;
    if (vm->profile.enabled)
    {
        ++vm->profile.runtime_steps;
    }

    AtomStatus status = tick(vm, frame, pc);
    if (status != ATOM_OK)
    {
        return -1 - (int)status;
    }

    Word instruction = frame->function->prototype->code[pc];
    switch (op_of(instruction))
    {
    case OP_SET:
        status = set_registers(vm, frame->regs, a_of(instruction), b_of(instruction), c_of(instruction));
        break;
    case OP_MEMBER_CHAIN:
    case OP_MEMBER_TARGET:
    case OP_TARGET_GET:
    case OP_TARGET_SET:
        status = vm_field_access(
            vm, frame, op_of(instruction), a_of(instruction), b_of(instruction), c_of(instruction));
        break;
    default:
        status = get_registers(
            vm, frame->regs, op_of(instruction), a_of(instruction), b_of(instruction), c_of(instruction));
        break;
    }

    if (status != ATOM_OK)
    {
        status = vm_accept_error(vm, frame, status);
    }
    return status == ATOM_OK ? (int)frame->pc : -1 - (int)status;
}

int atom_native_index_read(AtomNativeFrame *native,
                           unsigned pc,
                           AtomValue *destination,
                           const AtomValue *receiver,
                           const AtomValue *key)
{
    AtomVM *vm = native->vm;
    Frame *frame = native->frame;
    if (vm->profile.enabled)
    {
        ++vm->profile.runtime_steps;
    }
    AtomStatus status = tick(vm, frame, pc);
    if (status != ATOM_OK)
    {
        return -1 - (int)status;
    }
    if (receiver->type == VALUE_UNSET || key->type == VALUE_UNSET)
    {
        status = atom_error(vm, "binding has no value yet");
    }
    else
    {
        status = value_get(vm, *receiver, *key, false, destination);
    }
    if (status != ATOM_OK)
    {
        status = vm_accept_error(vm, frame, status);
    }
    return status == ATOM_OK ? (int)frame->pc : -1 - (int)status;
}

int atom_native_index_project(AtomNativeFrame *native,
                              unsigned pc,
                              AtomValue *destination,
                              const AtomValue *receiver,
                              const AtomValue *index,
                              AtomValue *field_slot,
                              AtomValue field)
{
    AtomVM *vm = native->vm;
    AtomValue projected;
    if (receiver->type != ATOM_PACKED || native->accounting || !atom_native_unmetered(native) ||
        !packed_index_project(vm, *receiver, *index, field, &projected))
    {
        return 0;
    }

    Frame *frame = native->frame;
    AtomStatus status = tick(vm, frame, pc);
    if (status == ATOM_OK && native_poll_at(OP_LOAD, pc + 1))
    {
        status = tick(vm, frame, pc + 1);
    }
    if (status == ATOM_OK)
    {
        *field_slot = field;
        status = tick(vm, frame, pc + 2);
    }
    if (status == ATOM_OK)
    {
        *destination = projected;
    }
    return status == ATOM_OK ? (int)frame->pc : -1 - (int)status;
}

int atom_native_dict_access(AtomNativeFrame *native, unsigned pc, size_t *ordinal)
{
    AtomVM *vm = native->vm;
    Frame *frame = native->frame;
    Word word = frame->function->prototype->code[pc];
    bool read = op_of(word) == OP_GET;
    unsigned a = a_of(word), b = b_of(word), c = c_of(word);
    AtomValue dictionary = frame->regs[read ? b : a];
    AtomValue key = frame->regs[read ? c : b];
    if (read)
    {
        *ordinal = SIZE_MAX;
    }
    if (dictionary.type != ATOM_DICT || key.type != ATOM_STRING ||
        (!read && (frame->regs[c].type == VALUE_UNSET || *ordinal == SIZE_MAX)))
    {
        return atom_native_access(native, pc);
    }
    if (vm->profile.enabled)
    {
        ++vm->profile.runtime_steps;
    }
    AtomStatus status = tick(vm, frame, pc);
    if (status != ATOM_OK)
    {
        return -1 - (int)status;
    }
    if (read)
    {
        *ordinal = table_read_text_entry(dictionary, key, &frame->regs[a]);
    }
    else if (!table_update_text_entry(dictionary, key, *ordinal, frame->regs[c]))
    {
        status = set_registers(vm, frame->regs, a_of(word), b_of(word), c_of(word));
        if (status != ATOM_OK)
        {
            status = vm_accept_error(vm, frame, status);
        }
    }
    return status == ATOM_OK ? (int)frame->pc : -1 - (int)status;
}

int atom_native_member_ordinal(AtomNativeFrame *native, unsigned pc, size_t *ordinal)
{
    AtomVM *vm = native->vm;
    Frame *frame = native->frame;
    if (vm->profile.enabled)
    {
        ++vm->profile.runtime_steps;
    }
    AtomStatus status = tick(vm, frame, pc);
    if (status != ATOM_OK)
    {
        return -1 - (int)status;
    }
    Word word = frame->function->prototype->code[pc];
    AtomValue receiver = frame->regs[b_of(word)], key = frame->regs[c_of(word)], value;
    if (receiver.type == ATOM_DICT && key.type == ATOM_STRING)
    {
        table_read_member_ordinal(receiver, key, ordinal, &value);
        if (value.type != ATOM_FUNCTION)
        {
            frame->regs[a_of(word)] = value;
            return (int)frame->pc;
        }
    }
    status = get_registers(vm, frame->regs, op_of(word), a_of(word), b_of(word), c_of(word));
    if (status != ATOM_OK)
    {
        status = vm_accept_error(vm, frame, status);
    }
    return status == ATOM_OK ? (int)frame->pc : -1 - (int)status;
}

int atom_native_iterate(AtomNativeFrame *native, unsigned pc)
{
    AtomVM *vm = native->vm;
    Frame *frame = native->frame;
    if (vm->profile.enabled)
    {
        ++vm->profile.runtime_steps;
    }
    AtomStatus status = tick(vm, frame, pc);
    if (status != ATOM_OK)
    {
        return -1 - (int)status;
    }
    Word word = frame->function->prototype->code[pc];
    status = advance_iterator(vm, frame, a_of(word), b_of(word), c_of(word), op_of(word) == OP_NEXT, false);
    if (status != ATOM_OK)
    {
        status = vm_accept_error(vm, frame, status);
    }
    return status == ATOM_OK ? (int)frame->pc : -1 - (int)status;
}

int atom_native_binding(AtomNativeFrame *native, unsigned pc)
{
    AtomVM *vm = native->vm;
    Frame *frame = native->frame;
    if (vm->profile.enabled)
    {
        ++vm->profile.runtime_steps;
    }

    AtomStatus status = tick(vm, frame, pc);
    if (status != ATOM_OK)
    {
        return -1 - (int)status;
    }

    NativeBinding binding = native_binding_operands(frame->function->prototype->code[pc]);
    Cell *cell = binding.captured ? frame->function->captures[binding.cell] : &frame->cells[binding.cell];
    AtomValue *reg = &frame->regs[binding.reg];
    status = binding.load ? read_value(vm, cell->value, reg) : read_value(vm, *reg, &cell->value);

    if (status != ATOM_OK)
    {
        status = vm_accept_error(vm, frame, status);
    }

    return status == ATOM_OK ? (int)frame->pc : -1 - (int)status;
}

int atom_native_entry_state(AtomNativeFrame *native,
                            AtomNativeEntryValues *values,
                            AtomNativeBindings *bindings)
{
    Frame *frame = native->frame;
    *values = (AtomNativeEntryValues){ frame->regs, frame->function->prototype->constants };
    if (bindings)
    {
        *bindings = (AtomNativeBindings){ frame->cells, frame->function->captures };
    }
    return (int)frame->pc;
}

int atom_native_tick(AtomNativeFrame *native, unsigned pc)
{
    AtomStatus status = tick(native->vm, native->frame, pc);
    if (status == ATOM_OK && native->vm->profile.enabled)
    {
        ++native->vm->profile.native_instructions;
    }
    return status == ATOM_OK ? (int)native->frame->pc : -1 - (int)status;
}

int atom_native_return(AtomNativeFrame *native, unsigned pc, AtomValue value)
{
    int next = atom_native_tick(native, pc);
    if (next < 0)
    {
        return next;
    }

    *native->result = value;
    native->frame->done = true;
    return -1;
}

int atom_native_pc(AtomNativeFrame *native)
{
    return (int)native->frame->pc;
}
AtomValue *atom_native_registers(AtomNativeFrame *native)
{
    return native->frame->regs;
}
const AtomValue *atom_native_constants(AtomNativeFrame *native)
{
    return native->frame->function->prototype->constants;
}

bool atom_native_interrupted(const AtomNativeFrame *native)
{
    return atomic_load_explicit(&native->vm->interrupted, memory_order_relaxed);
}

unsigned char *atom_native_f64_span(const AtomValue *value, int64_t first, int64_t end)
{
    return packed_f64_span(value, first, end);
}

static AtomStatus native_call_tick(AtomNativeFrame *native, unsigned pc)
{
    AtomVM *vm = native->vm;
    if (vm->profile.enabled)
    {
        ++vm->profile.runtime_steps;
    }
    return tick(vm, native->frame, pc);
}

static int native_call_return(AtomNativeFrame *native, AtomStatus status)
{
    AtomVM *vm = native->vm;
    Frame *frame = native->frame;
    native->accounting = vm->profile.enabled || vm->config.instruction_limit != 0;
    if (status == ATOM_SUSPENDED)
    {
        return -1 - (int)status;
    }
    if (status != ATOM_OK)
    {
        status = vm_accept_error(vm, frame, status);
    }
    return status == ATOM_OK ? (int)frame->pc : -1 - (int)status;
}

static AtomStatus
call_native_operands(AtomVM *vm, AtomValue *destination, const AtomValue *callee, unsigned argc)
{
    if (callee->type == VALUE_UNSET)
    {
        return atom_error(vm, "binding has no value yet");
    }
    const AtomValue *args = callee + 1;
    for (unsigned i = 0; i < argc; ++i)
    {
        if (args[i].type == VALUE_UNSET)
        {
            return atom_error(vm, "argument has no value yet");
        }
    }
    AtomValue result;
    AtomStatus status = vm_execute(vm, *callee, argc, args, &result);
    if (status == ATOM_OK)
    {
        *destination = result;
    }
    return status;
}

int atom_native_call_fixed(
    AtomNativeFrame *native, unsigned pc, AtomValue *destination, AtomValue *callee, unsigned argc)
{
    AtomStatus status = native_call_tick(native, pc);
    if (status != ATOM_OK)
    {
        return -1 - (int)status;
    }
    status = call_native_operands(native->vm, destination, callee, argc);
    return native_call_return(native, status);
}

int atom_native_call_scalar(
    AtomNativeFrame *native, unsigned pc, AtomValue *destination, AtomValue *callee, unsigned argc)
{
    AtomStatus status = native_call_tick(native, pc);
    if (status != ATOM_OK)
    {
        return -1 - (int)status;
    }
    if (callee->type == ATOM_FUNCTION)
    {
        const Function *function = (const Function *)callee->as.object;
        const Prototype *proto = function->prototype;
        if (proto && (proto->native_flags & NATIVE_SCALAR_LEAF) && proto->parameters == argc &&
            !function->native && function->target.type != ATOM_FUNCTION &&
            vm_scalar_leaf(native->vm, proto, argc, callee + 1, destination))
        {
            return native_call_return(native, ATOM_OK);
        }
    }
    return native_call_return(native, call_native_operands(native->vm, destination, callee, argc));
}

bool atom_native_unmetered(const AtomNativeFrame *native)
{
    return !native->vm->heap && !mem_has_heap_limit();
}
