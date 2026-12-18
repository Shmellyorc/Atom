// Instruction handlers shared by compact, single-step, and wide dispatch.
static AtomStatus VM_DISPATCH(AtomVM *vm, Frame *frame, AtomValue *out VM_STEP_PARAMETER)
{
    const Prototype *proto = frame->function->prototype;
    AtomValue *r = frame->regs;
    AtomStatus status;
    VM_WORD word;
    // Keep the next instruction local while publishing frame state for diagnostics and suspension.
    size_t pc = frame->pc;
    Op op;
    // Decode each operand in its handler, where unused fields can be skipped.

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
        word = VM_FETCH(proto, pc++); \
        op = VM_OPCODE(word); \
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
        if (VM_ONCE) \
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
    if (!VM_ONCE && status == ATOM_OK && proto->instruction_plan &&
        (proto->instruction_plan[pc - 1] & PLAN_TEST_READ_PAIR))
    {
        // Exercise the experimental pair even when production dispatch has fusion disabled.
        atom_test_fused_read(vm, frame, pc);
        FETCH_OP();
        status = read_value(vm, r[B], &r[A]);
    }
#endif
    VM_NEXT();
VM_CASE(SLOT_GET)
    status = read_value(vm, frame->binding_slots ? frame->binding_slots[X] : value_unset(), &r[A]);
    VM_NEXT();
VM_CASE(SLOT_SET)
    if (!frame->binding_slots)
    {
        frame->binding_slots = mem_array(proto->binding_slots, sizeof(*frame->binding_slots), false);
        if (!frame->binding_slots)
        {
            status = ATOM_NO_MEMORY;
            VM_NEXT();
        }
        for (size_t i = 0; i < proto->binding_slots; ++i)
        {
            frame->binding_slots[i] = value_unset();
        }
    }
    frame->binding_slots[X] = r[A];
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
#if defined(VM_SCALAR_CALLS)
    if ((proto->native_flags & NATIVE_SCALAR_CALLS) && !vm->config.jit && scalar_call(vm, r, A, B, C))
    {
        VM_NEXT();
    }
#endif
VM_CASE(CALL_METHOD)
    status = call_registers(vm, r, op, A, B, C, ffi_result_cache(vm, frame, proto, pc - 1));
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
    if (!VM_WIDE && !VM_ONCE && vm->config.jit && X <= frame->current)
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
    status = get_registers(vm, r, op, A, B, C);
    VM_NEXT();
VM_CASE(MEMBER)
VM_CASE(METHOD)
    status = get_registers(vm, r, op, A, B, C);
    VM_NEXT();
VM_CASE(MEMBER_CHAIN)
VM_CASE(MEMBER_TARGET)
VM_CASE(TARGET_GET)
VM_CASE(TARGET_SET)
    status = vm_field_access(vm, frame, op, A, B, C);
    VM_NEXT();
VM_CASE(RECORD_ADD)
VM_CASE(RECORD_SUB)
VM_CASE(RECORD_MUL)
    REQUIRE(A);
    status = vm_record_update(vm, r[A], proto->constants + X, op);
    VM_NEXT();
VM_CASE(SET)
    status = set_registers(vm, r, A, B, C);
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
        frame->iterators = mem_array(proto->iterators, sizeof(*frame->iterators), false);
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
    status = advance_iterator(vm, frame, A, B, C, true, VM_ONCE);
    VM_NEXT();
VM_CASE(NEXT_VALUE)
    status = advance_iterator(vm, frame, A, B, C, false, VM_ONCE);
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
    if (frame->handler_count == frame->handler_capacity &&
        !mem_grow((void **)&frame->handlers, &frame->handler_capacity, frame->handler_count + 1,
                  sizeof(*frame->handlers), true))
    {
        status = ATOM_NO_MEMORY;
        VM_NEXT();
    }
    frame->handlers[frame->handler_count++] = (FrameHandler){ X, A != 0 };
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
{
    REQUIRE(A);
    AtomValue saved = r[A];
    r[A] = atom_null();
    status = saved.type == VALUE_CANCELLED ? ATOM_CANCELLED : vm_restore_exception(vm, saved);
    VM_NEXT();
}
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
if (status != ATOM_OK || VM_ONCE)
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
#undef FETCH_OP
}
