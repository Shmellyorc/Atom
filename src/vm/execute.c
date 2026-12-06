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

static AtomStatus call_registers(AtomVM *vm, AtomValue *regs, Word instruction, Packed **cache)
{
    unsigned a = a_of(instruction), b = b_of(instruction), argc = c_of(instruction);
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
    if (op_of(instruction) == OP_CALL_METHOD && regs[a].type != ATOM_NULL)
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

static AtomStatus get_registers(AtomVM *vm, AtomValue *registers, Word instruction)
{
    Op op = op_of(instruction);
    unsigned a = a_of(instruction), b = b_of(instruction);
    AtomValue receiver = registers[op == OP_METHOD ? a : b];
    AtomValue key = registers[c_of(instruction)];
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

static AtomStatus set_registers(AtomVM *vm, AtomValue *registers, Word instruction)
{
    AtomValue receiver = registers[a_of(instruction)];
    AtomValue key = registers[b_of(instruction)];
    AtomValue value = registers[c_of(instruction)];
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

static inline AtomStatus advance_iterator(AtomVM *vm, Frame *frame, Word word, bool indexed, bool single_step)
{
    if (!frame->iterators)
    {
        return atom_error(vm, "uninitialized iterator");
    }
    Iterator *iterator = &frame->iterators[b_of(word)];
    AtomValue *regs = frame->regs;
    unsigned output = c_of(word);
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
    regs[a_of(word)] = (AtomValue){ .type = ATOM_BOOL, .as.boolean = more };
    return status;
}

static AtomStatus dispatch(AtomVM *vm, Frame *frame, AtomValue *out, bool once)
{
    const Prototype *proto = frame->function->prototype;
    AtomValue *r = frame->regs;
    AtomStatus status;
    Word word;
    // Keep the next instruction local while publishing frame state for diagnostics and suspension.
    size_t pc = frame->pc;
    Op op;
    // Decode each operand in its handler, where unused fields can be skipped.
#define A a_of(word)
#define B b_of(word)
#define C c_of(word)
#define X x_of(word)

#define FETCH_OP() \
    do \
    { \
        if (pc >= proto->length) \
        { \
            goto ended; \
        } \
        status = tick(vm, frame, pc); \
        if (status != ATOM_OK) \
        { \
            return status; \
        } \
        word = proto->code[pc++]; \
        op = op_of(word); \
    } while (0)

#define REQUIRE(index) \
    do \
    { \
        if (r[index].type == VALUE_UNSET) \
        { \
            goto unbound; \
        } \
    } while (0)

#ifdef ATOM_COMPUTED_GOTO
#define ADDRESS(name) [OP_##name] = &&handle_##name,
    __extension__ static const void *const targets[OP_COUNT] = { OPERATIONS(ADDRESS) };
#undef ADDRESS
#define VM_CASE(name) handle_##name:
    // Separate dispatch sites give the branch predictor the preceding opcode.
    // The distinct compiler operands prevent tail merging and emit no machine code.
#define DISPATCH_OP() \
    do \
    { \
        FETCH_OP(); \
        if ((unsigned)op >= OP_COUNT) \
        { \
            goto invalid; \
        } \
        __asm__ __volatile__("" : : "i" (__LINE__)); \
        __extension__ ({ goto *targets[op]; }); \
    } while (0)
#else
#define VM_CASE(name) case OP_##name:
#define DISPATCH_OP() goto next_op
#endif

#define VM_NEXT() \
    do \
    { \
        if (status != ATOM_OK) \
        { \
            goto failed; \
        } \
        if (once) \
        { \
            return ATOM_OK; \
        } \
        DISPATCH_OP(); \
    } while (0)

next_op:
#ifdef ATOM_COMPUTED_GOTO
    DISPATCH_OP();
#else
    FETCH_OP();
    switch (op)
    {
#endif
VM_CASE(NULL)
    r[A] = atom_null();
    VM_NEXT();
VM_CASE(LOAD)
    r[A] = proto->constants[X];
    VM_NEXT();
VM_CASE(MOVE)
    r[A] = r[B];
    VM_NEXT();
VM_CASE(READ)
    status = read_value(vm, r[B], &r[A]);
#ifdef ATOM_TEST_FUSION
    if (!once && status == ATOM_OK && proto->instruction_plan &&
        (proto->instruction_plan[pc - 1] & PLAN_TEST_READ_PAIR))
    {
        // Exercise the experimental pair even when production dispatch has fusion disabled.
        atom_test_fused_read(vm, frame, pc);
        FETCH_OP();
        status = read_value(vm, r[B], &r[A]);
    }
#endif
    VM_NEXT();
VM_CASE(LOCAL_GET)
    status = read_value(vm, frame->cells[B].value, &r[A]);
    VM_NEXT();
VM_CASE(LOCAL_SET)
    REQUIRE(B);
    frame->cells[A].value = r[B];
    VM_NEXT();
VM_CASE(UP_GET)
    status = read_value(vm, frame->function->captures[B]->value, &r[A]);
    VM_NEXT();
VM_CASE(UP_SET)
    REQUIRE(B);
    frame->function->captures[A]->value = r[B];
    VM_NEXT();
VM_CASE(BUILTIN)
    status = read_builtin(vm, frame, proto->constants[X], &r[A]);
    VM_NEXT();
VM_CASE(SESSION_STORE)
VM_CASE(SESSION_CONST)
{
    REQUIRE(A);
    AtomValue key = proto->constants[X], ignored;
    if (table_lookup(vm->interactive_constants, key, &ignored))
    {
        status = atom_error(vm, "interactive constant cannot be reassigned");
        VM_NEXT();
    }
    status = table_store(vm, vm->interactive, key, r[A]);
    if (status == ATOM_OK && op == OP_SESSION_CONST)
    {
        status = table_store(vm, vm->interactive_constants, key, atom_bool(true));
    }
    VM_NEXT();
}
VM_CASE(CLOSURE)
    status = vm_closure(frame, X, &r[A]);
    VM_NEXT();
VM_CASE(CALL)
VM_CASE(CALL_METHOD)
    status = call_registers(vm, r, word, ffi_result_cache(vm, frame, proto, pc - 1));
    VM_NEXT();
VM_CASE(CALL_LIST)
    REQUIRE(B);
    REQUIRE(C);
    if (r[C].type != ATOM_ARRAY)
    {
        status = atom_error(vm, "expected an argument array");
    }
    else
    {
        Table *args = (Table *)r[C].as.object;
        AtomValue result;
        status = vm_execute(vm, r[B], args->length, args->items, &result);
        if (status == ATOM_OK)
        {
            r[A] = result;
        }
    }
    VM_NEXT();
VM_CASE(RETURN)
    REQUIRE(A);
    *out = r[A];
    frame->done = true;
    return ATOM_OK;
VM_CASE(RETURN_MODULE)
    *out = frame->exports;
    frame->done = true;
    return ATOM_OK;
VM_CASE(JUMP)
    pc = frame->pc = X;
#ifdef ATOM_WITH_JIT
    if (!once && vm->config.jit && X <= frame->current)
    {
        AtomNativeEntry entry = jit_entry(vm, proto, true);
        if (entry)
        {
            frame->native = entry;
            frame->jit = true;
            return vm_native_entry(vm, frame, entry, true, out);
        }
    }
#endif
    VM_NEXT();
VM_CASE(JFALSE)
    REQUIRE(A);
    if (!value_truth(r[A]))
    {
        pc = frame->pc = X;
    }
    VM_NEXT();
VM_CASE(JTRUE)
    REQUIRE(A);
    if (value_truth(r[A]))
    {
        pc = frame->pc = X;
    }
    VM_NEXT();
VM_CASE(JNULL)
    REQUIRE(A);
    if (r[A].type == ATOM_NULL)
    {
        pc = frame->pc = X;
    }
    VM_NEXT();
VM_CASE(JSET)
    if (r[A].type != VALUE_UNSET)
    {
        pc = frame->pc = X;
    }
    VM_NEXT();
#define ARITHMETIC(name, checked, symbol) \
        VM_CASE(name) { \
            int64_t result; \
            if (r[B].type == ATOM_INT && r[C].type == ATOM_INT && \
                checked(r[B].as.integer, r[C].as.integer, &result)) { \
                r[A] = (AtomValue){.type = ATOM_INT, .as.integer = result}; \
                VM_NEXT(); \
            } \
            if (r[B].type == ATOM_FLOAT && r[C].type == ATOM_FLOAT) { \
                r[A] = (AtomValue){.type = ATOM_FLOAT, .as.real = r[B].as.real symbol r[C].as.real}; \
                VM_NEXT(); \
            } \
            goto generic_binary; \
        }
    ARITHMETIC(ADD, atom_add_i64, +)
    ARITHMETIC(SUB, atom_sub_i64, -)
ARITHMETIC(MUL, atom_mul_i64, *)
#undef ARITHMETIC
VM_CASE(MOD)
{
    int64_t result;
    if (r[B].type == ATOM_INT && r[C].type == ATOM_INT &&
        atom_mod_i64(r[B].as.integer, r[C].as.integer, &result))
    {
        r[A] = (AtomValue){ .type = ATOM_INT, .as.integer = result };
        VM_NEXT();
    }
    goto generic_binary;
}
#define COMPARE(name, symbol) \
    VM_CASE(name) \
    if (r[B].type == ATOM_INT && r[C].type == ATOM_INT) \
    { \
        r[A] = (AtomValue){ .type = ATOM_BOOL, .as.boolean = r[B].as.integer symbol r[C].as.integer }; \
        VM_NEXT(); \
    } \
    goto generic_binary;
    COMPARE(EQ, ==)
    COMPARE(NE, !=)
    COMPARE(LT, <)
    COMPARE(LE, <=)
    COMPARE(GT, >)
    COMPARE(GE, >=)
#undef COMPARE
#define BITWISE(name, symbol) \
    VM_CASE(name) \
    if (r[B].type == ATOM_INT && r[C].type == ATOM_INT) \
    { \
        r[A] = (AtomValue){ .type = ATOM_INT, .as.integer = r[B].as.integer symbol r[C].as.integer }; \
        VM_NEXT(); \
    } \
    goto generic_binary;
    BITWISE(BAND, &)
    BITWISE(BOR, |)
BITWISE(BXOR, ^)
#undef BITWISE
VM_CASE(DIV)
VM_CASE(POW)
    goto generic_binary;
VM_CASE(SHL)
    if (r[B].type == ATOM_INT && r[C].type == ATOM_INT && (uint64_t)r[C].as.integer < 64)
    {
        int64_t result = atom_signed_bits((uint64_t)r[B].as.integer << r[C].as.integer);
        r[A] = (AtomValue){ .type = ATOM_INT, .as.integer = result };
        VM_NEXT();
    }
    goto generic_binary;
VM_CASE(SHR)
    if (r[B].type == ATOM_INT && r[C].type == ATOM_INT && (uint64_t)r[C].as.integer < 64)
    {
        int64_t result = atom_shift_right_i64(r[B].as.integer, (unsigned)r[C].as.integer);
        r[A] = (AtomValue){ .type = ATOM_INT, .as.integer = result };
        VM_NEXT();
    }
generic_binary:
    REQUIRE(B);
    REQUIRE(C);
    status = bytecode_binary(vm, op, r[B], r[C], &r[A]);
    VM_NEXT();
VM_CASE(NEG)
VM_CASE(POS)
VM_CASE(NOT)
VM_CASE(BNOT)
    REQUIRE(B);
    status = bytecode_unary(vm, op, r[B], &r[A]);
    VM_NEXT();
VM_CASE(ARRAY)
    status = table_new(ATOM_ARRAY, &r[A]);
    VM_NEXT();
VM_CASE(ARRAY_RESERVE)
    if (pc == proto->array_pair_reserve)
    {
        Table *pair = vm_reuse_array_pair(vm, frame);
        if (pair)
        {
            r[A] = value_object(ATOM_ARRAY, pair);
            VM_NEXT();
        }
    }
    status = table_array_reserve(X, &r[A]);
    VM_NEXT();
VM_CASE(DICT)
    status = X || (proto->instruction_plan && (proto->instruction_plan[pc - 1] & PLAN_SMALL_DICT))
                 ? table_small_dict(&r[A])
                 : table_new(ATOM_DICT, &r[A]);
    VM_NEXT();
VM_CASE(TABLE)
    status = table_new(ATOM_TABLE, &r[A]);
    VM_NEXT();
VM_CASE(APPEND)
    REQUIRE(A);
    REQUIRE(B);
    status = value_add(vm, r[A], r[B]);
    VM_NEXT();
VM_CASE(SPREAD)
    REQUIRE(A);
    REQUIRE(B);
    status = vm_spread(vm, r[A], r[B]);
    VM_NEXT();
VM_CASE(GET)
    if (r[B].type == ATOM_ARRAY && r[C].type == ATOM_INT)
    {
        const Table *array = (const Table *)r[B].as.object;
        uint64_t index = (uint64_t)r[C].as.integer;
        if (index < array->length)
        {
            r[A] = array->items[index];
            VM_NEXT();
        }
    }
    status = get_registers(vm, r, word);
    VM_NEXT();
VM_CASE(MEMBER)
VM_CASE(METHOD)
    status = get_registers(vm, r, word);
    VM_NEXT();
VM_CASE(MEMBER_CHAIN)
VM_CASE(MEMBER_TARGET)
VM_CASE(TARGET_GET)
VM_CASE(TARGET_SET)
    status = vm_field_access(vm, frame, word);
    VM_NEXT();
VM_CASE(RECORD_ADD)
VM_CASE(RECORD_SUB)
VM_CASE(RECORD_MUL)
    REQUIRE(A);
    status = vm_record_update(vm, r[A], proto->constants + X, op);
    VM_NEXT();
VM_CASE(SET)
    status = set_registers(vm, r, word);
    VM_NEXT();
VM_CASE(RANGE)
    REQUIRE(B);
    REQUIRE(C);
    status = make_range(vm, r[B], r[C], &r[A]);
    VM_NEXT();
VM_CASE(REST)
    REQUIRE(B);
    status = vm_rest(vm, r[B], C, &r[A]);
    VM_NEXT();
VM_CASE(ITER)
    REQUIRE(B);
    if (!frame->iterators)
    {
        frame->iterators = mem_alloc(proto->iterators * sizeof(*frame->iterators));
    }
    if (!frame->iterators)
    {
        status = ATOM_NO_MEMORY;
    }
    else
    {
        status = iterator_begin(vm, r[B], &frame->iterators[A]);
    }
    VM_NEXT();
VM_CASE(NEXT)
    status = advance_iterator(vm, frame, word, true, once);
    VM_NEXT();
VM_CASE(NEXT_VALUE)
    status = advance_iterator(vm, frame, word, false, once);
    VM_NEXT();
VM_CASE(SUM_F64)
    if (frame->iterators)
    {
        vm_sum_f64(vm, &frame->iterators[B], &r[A], &r[C]);
    }
    VM_NEXT();
VM_CASE(RECORD_BATCH)
    status = vm_record_batch(vm, frame, A, B, C);
    VM_NEXT();
VM_CASE(TEXT)
    REQUIRE(B);
    status = plain_text(r[B], &r[A]);
    VM_NEXT();
VM_CASE(JOIN)
    REQUIRE(B);
    status = vm_join(vm, r[B], &r[A]);
    VM_NEXT();
VM_CASE(IMPORT)
VM_CASE(IMPORT_FILE)
    status =
        vm_import(vm, frame->function->program->filename, proto->constants[X], op == OP_IMPORT_FILE, &r[A]);
    VM_NEXT();
VM_CASE(EXPORT)
    REQUIRE(A);
    status = table_store(vm, frame->exports, proto->constants[X], r[A]);
    VM_NEXT();
VM_CASE(TRY)
    if (frame->handler_count == frame->handler_capacity)
    {
        size_t next = frame->handler_capacity * 2;
        uint32_t *data = mem_atomic(next * sizeof(*data));
        if (!data)
        {
            status = ATOM_NO_MEMORY;
            VM_NEXT();
        }
        memcpy(data, frame->handlers, frame->handler_count * sizeof(*data));
        frame->handlers = data;
        frame->handler_capacity = next;
    }
    frame->handlers[frame->handler_count++] = X | (A << 16);
    VM_NEXT();
VM_CASE(END_TRY)
    if (!frame->handler_count)
    {
        return vm_fail(vm, ATOM_BYTECODE_ERROR, NULL, (Location){ 0 }, "invalid handler stack");
    }
    --frame->handler_count;
    VM_NEXT();
VM_CASE(CATCH)
    if (!frame->has_pending)
    {
        return vm_fail(vm, ATOM_BYTECODE_ERROR, NULL, (Location){ 0 }, "no pending exception");
    }
    r[A] = frame->pending;
    frame->pending = atom_null();
    frame->has_pending = false;
    VM_NEXT();
VM_CASE(THROW)
    REQUIRE(A);
    status = vm_raise(vm, r[A]);
    VM_NEXT();
VM_CASE(RETHROW)
    REQUIRE(A);
    status = r[A].type == VALUE_CANCELLED ? ATOM_CANCELLED : vm_raise(vm, r[A]);
    VM_NEXT();
VM_CASE(YIELD)
    REQUIRE(A);
    status = coroutine_suspend(vm, frame, r[A]);
    VM_NEXT();
#ifndef ATOM_COMPUTED_GOTO
default:
    goto invalid;
}
#endif
unbound: status = atom_error(vm, "binding has no value yet");
failed: if (status == ATOM_SUSPENDED)
{
    return status;
}
status = vm_accept_error(vm, frame, status);
if (status != ATOM_OK || once)
{
    return status;
}
pc = frame->pc;
goto next_op;
invalid: return vm_fail(vm, ATOM_BYTECODE_ERROR, NULL, (Location){ 0 }, "invalid instruction");
ended: return vm_fail(vm, ATOM_BYTECODE_ERROR, NULL, (Location){ 0 }, "function ended without returning");
#undef VM_NEXT
#undef DISPATCH_OP
#undef VM_CASE
#undef REQUIRE
#undef X
#undef C
#undef B
#undef A
#undef FETCH_OP
}

AtomStatus vm_accept_error(AtomVM *vm, Frame *frame, AtomStatus status)
{
    frame->member_target.storage = NULL;
    if (status == ATOM_CANCELLED)
    {
        while (frame->handler_count)
        {
            uint32_t handler = frame->handlers[--frame->handler_count];
            if (!(handler >> 16))
            {
                continue;
            }
            frame->pending = (AtomValue){ .type = VALUE_CANCELLED };
            frame->has_pending = true;
            frame->pc = handler & UINT16_MAX;
            return ATOM_OK;
        }
        return status;
    }
    if (status == ATOM_RUNTIME_ERROR && frame->handler_count)
    {
        if (vm->has_raised)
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
        frame->pc = frame->handlers[--frame->handler_count] & UINT16_MAX;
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
    if (vm->profile.enabled)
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
    return dispatch(vm, frame, out, false);
}

int atom_native_step(AtomNativeFrame *native, unsigned pc)
{
    if (native->vm->profile.enabled)
    {
        ++native->vm->profile.runtime_steps;
    }
    native->frame->pc = pc;
    AtomStatus status = dispatch(native->vm, native->frame, native->result, true);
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
        status = call_registers(vm, frame->regs, word, cache);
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
        status = set_registers(vm, frame->regs, instruction);
        break;
    case OP_MEMBER_CHAIN:
    case OP_MEMBER_TARGET:
    case OP_TARGET_GET:
    case OP_TARGET_SET:
        status = vm_field_access(vm, frame, instruction);
        break;
    default:
        status = get_registers(vm, frame->regs, instruction);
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
        status = set_registers(vm, frame->regs, word);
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
    status = get_registers(vm, frame->regs, word);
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
    status = advance_iterator(vm, frame, word, op_of(word) == OP_NEXT, false);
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
