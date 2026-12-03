#include "frame.h"
#include "task/coroutine.h"
#ifdef ATOM_WITH_JIT
#include "jit/jit.h"
#endif

static AtomStatus read_value(AtomVM *vm, AtomValue value, AtomValue *out)
{
    if (value.type == VALUE_UNSET) return atom_error(vm, "binding has no value yet");
    *out = value;
    return ATOM_OK;
}

static AtomStatus plain_text(AtomValue value, AtomValue *out)
{
    if (value.type == ATOM_STRING) { *out = value; return ATOM_OK; }
    Buffer bytes = {0};
    AtomStatus status = value_repr(value, &bytes);
    return status == ATOM_OK ? value_text(bytes.data, bytes.length, true, out) : status;
}

static AtomStatus make_range(AtomVM *vm, AtomValue low, AtomValue high, AtomValue *out)
{
    if (low.type != ATOM_INT || high.type != ATOM_INT) return atom_error(vm, "range endpoints must be i64");
    Range *range = mem_atomic(sizeof(*range));
    if (!range) return ATOM_NO_MEMORY;
    *range = (Range){low.as.integer, high.as.integer};
    *out = value_object(ATOM_RANGE, range);
    return ATOM_OK;
}

static AtomStatus tick(AtomVM *vm, Frame *frame)
{
    frame->current = frame->pc++;
    if (atomic_load_explicit(&vm->interrupted, memory_order_relaxed) &&
        atomic_exchange_explicit(&vm->interrupted, false, memory_order_acq_rel))
        return vm_fail(vm, ATOM_INTERRUPTED, NULL, (Location){0}, "execution interrupted");
    if (vm->config.instruction_limit) {
        if (!vm->remaining) return vm_fail(vm, ATOM_LIMIT, NULL, (Location){0}, "instruction limit exceeded");
        --vm->remaining;
    }
    if (vm->profile.enabled) ++vm->profile.instructions;
    return ATOM_OK;
}

static AtomStatus call_registers(AtomVM *vm, AtomValue *regs, unsigned a, unsigned b, unsigned argc)
{
    if (regs[b].type == VALUE_UNSET) return atom_error(vm, "binding has no value yet");
    const AtomValue *args = regs + b + 1;
    for (unsigned i = 0; i < argc; ++i)
        if (args[i].type == VALUE_UNSET) return atom_error(vm, "argument has no value yet");
    AtomValue result;
    AtomStatus status = vm_execute(vm, regs[b], argc, args, &result);
    if (status == ATOM_OK) regs[a] = result;
    return status;
}

static AtomStatus dispatch(AtomVM *vm, Frame *frame, AtomValue *out, bool once)
{
    const Prototype *proto = frame->function->prototype;
    AtomValue *r = frame->regs;
    while (frame->pc < proto->length) {
        AtomStatus status = tick(vm, frame);
        if (status != ATOM_OK) return status;
        Word word = proto->code[frame->current];
        unsigned a = a_of(word), b = b_of(word), c = c_of(word), x = x_of(word);
        Op op = op_of(word);
#define REQUIRE(index) do { if (r[index].type == VALUE_UNSET) goto unbound; } while (0)
        switch (op) {
        case OP_NULL: r[a] = atom_null(); break;
        case OP_LOAD: r[a] = proto->constants[x]; break;
        case OP_MOVE: r[a] = r[b]; break;
        case OP_READ: status = read_value(vm, r[b], &r[a]); break;
        case OP_LOCAL_GET: status = read_value(vm, frame->cells[b].value, &r[a]); break;
        case OP_LOCAL_SET: REQUIRE(b); frame->cells[a].value = r[b]; break;
        case OP_UP_GET: status = read_value(vm, frame->function->captures[b]->value, &r[a]); break;
        case OP_UP_SET: REQUIRE(b); frame->function->captures[a]->value = r[b]; break;
        case OP_BUILTIN:
            if (frame->function->program->interactive && vm->interactive.type == ATOM_DICT &&
                table_lookup(vm->interactive, proto->constants[x], &r[a])) break;
            if (!table_lookup(vm->builtins, proto->constants[x], &r[a])) {
                String *name = (String *)proto->constants[x].as.object;
                status = vm_fail(vm, ATOM_RUNTIME_ERROR, NULL, (Location){0}, "unknown name '%s'", name->bytes);
            }
            break;
        case OP_SESSION_STORE: case OP_SESSION_CONST: {
            REQUIRE(a);
            AtomValue key = proto->constants[x], ignored;
            if (table_lookup(vm->interactive_constants, key, &ignored)) {
                status = atom_error(vm, "interactive constant cannot be reassigned");
                break;
            }
            status = table_store(vm, vm->interactive, key, r[a]);
            if (status == ATOM_OK && op == OP_SESSION_CONST)
                status = table_store(vm, vm->interactive_constants, key, atom_bool(true));
            break;
        }
        case OP_CLOSURE: status = vm_closure(frame, x, &r[a]); break;
        case OP_CALL: status = call_registers(vm, r, a, b, c); break;
        case OP_CALL_LIST:
            REQUIRE(b); REQUIRE(c);
            if (r[c].type != ATOM_ARRAY) status = atom_error(vm, "expected an argument array");
            else {
                Table *args = (Table *)r[c].as.object;
                AtomValue result;
                status = vm_execute(vm, r[b], args->length, args->items, &result);
                if (status == ATOM_OK) r[a] = result;
            }
            break;
        case OP_RETURN: REQUIRE(a); *out = r[a]; frame->done = true; return ATOM_OK;
        case OP_RETURN_MODULE: *out = frame->exports; frame->done = true; return ATOM_OK;
        case OP_JUMP:
            frame->pc = x;
#ifdef ATOM_WITH_JIT
            if (!once && vm->config.jit && x <= frame->current) {
                AtomNativeEntry entry = jit_entry(vm, proto, true);
                if (entry) {
                    frame->native = entry;
                    frame->jit = true;
                    return vm_native_entry(vm, frame, entry, true, out);
                }
            }
#endif
            break;
        case OP_JFALSE: REQUIRE(a); if (!value_truth(r[a])) frame->pc = x; break;
        case OP_JTRUE: REQUIRE(a); if (value_truth(r[a])) frame->pc = x; break;
        case OP_JNULL: REQUIRE(a); if (r[a].type == ATOM_NULL) frame->pc = x; break;
        case OP_JSET: if (r[a].type != VALUE_UNSET) frame->pc = x; break;
#define ARITHMETIC(name, checked, symbol) \
        case OP_##name: { \
            int64_t result; \
            if (r[b].type == ATOM_INT && r[c].type == ATOM_INT && \
                checked(r[b].as.integer, r[c].as.integer, &result)) { \
                r[a] = (AtomValue){.type = ATOM_INT, .as.integer = result}; \
                break; \
            } \
            if (r[b].type == ATOM_FLOAT && r[c].type == ATOM_FLOAT) { \
                r[a] = (AtomValue){.type = ATOM_FLOAT, .as.real = r[b].as.real symbol r[c].as.real}; \
                break; \
            } \
            goto generic_binary; \
        }
        ARITHMETIC(ADD, atom_add_i64, +)
        ARITHMETIC(SUB, atom_sub_i64, -)
        ARITHMETIC(MUL, atom_mul_i64, *)
#undef ARITHMETIC
        case OP_MOD: {
            int64_t result;
            if (r[b].type == ATOM_INT && r[c].type == ATOM_INT &&
                atom_mod_i64(r[b].as.integer, r[c].as.integer, &result)) {
                r[a] = (AtomValue){.type = ATOM_INT, .as.integer = result};
                break;
            }
            goto generic_binary;
        }
        case OP_DIV: case OP_POW:
        case OP_EQ: case OP_NE: case OP_LT: case OP_LE: case OP_GT: case OP_GE:
        case OP_BAND: case OP_BOR: case OP_BXOR: case OP_SHL: case OP_SHR:
generic_binary:
            REQUIRE(b); REQUIRE(c);
            status = bytecode_binary(vm, op, r[b], r[c], &r[a]); break;
        case OP_NEG: case OP_POS: case OP_NOT: case OP_BNOT:
            REQUIRE(b);
            status = bytecode_unary(vm, op, r[b], &r[a]); break;
        case OP_ARRAY: status = table_new(ATOM_ARRAY, &r[a]); break;
        case OP_DICT: status = table_new(ATOM_DICT, &r[a]); break;
        case OP_TABLE: status = table_new(ATOM_TABLE, &r[a]); break;
        case OP_APPEND: REQUIRE(a); REQUIRE(b); status = value_add(vm, r[a], r[b]); break;
        case OP_SPREAD: REQUIRE(a); REQUIRE(b); status = vm_spread(vm, r[a], r[b]); break;
        case OP_GET: case OP_MEMBER: REQUIRE(b); REQUIRE(c); status = value_get(vm, r[b], r[c], op == OP_MEMBER, &r[a]); break;
        case OP_MEMBER_CHAIN: {
            REQUIRE(b); REQUIRE(c);
            Packed cursor;
            AtomValue receiver;
            status = packed_field_target(vm, r[b], r[c], &cursor, &receiver);
            if (status == ATOM_OK) {
                if (cursor.storage) receiver = value_object(ATOM_PACKED, &cursor);
                status = value_get(vm, receiver, r[c + 1], true, &r[a]);
            }
            break;
        }
        case OP_MEMBER_TARGET:
            REQUIRE(b); REQUIRE(c);
            status = packed_field_target(vm, r[b], r[c], &frame->member_target, &r[a]);
            break;
        case OP_TARGET_GET: {
            REQUIRE(b); REQUIRE(c);
            AtomValue receiver = frame->member_target.storage ?
                                 value_object(ATOM_PACKED, &frame->member_target) : r[b];
            status = value_get(vm, receiver, r[c], false, &r[a]);
            break;
        }
        case OP_TARGET_SET: {
            REQUIRE(a); REQUIRE(b); REQUIRE(c);
            AtomValue receiver = frame->member_target.storage ?
                                 value_object(ATOM_PACKED, &frame->member_target) : r[a];
            status = value_set(vm, receiver, r[b], r[c]);
            frame->member_target.storage = NULL;
            break;
        }
        case OP_RECORD_ADD: case OP_RECORD_SUB: case OP_RECORD_MUL:
            REQUIRE(a);
            status = vm_record_update(vm, r[a], proto->constants + x, op);
            break;
        case OP_SET: REQUIRE(a); REQUIRE(b); REQUIRE(c); status = value_set(vm, r[a], r[b], r[c]); break;
        case OP_RANGE: REQUIRE(b); REQUIRE(c); status = make_range(vm, r[b], r[c], &r[a]); break;
        case OP_REST: REQUIRE(b); status = vm_rest(vm, r[b], c, &r[a]); break;
        case OP_ITER:
            REQUIRE(b);
            if (!frame->iterators) frame->iterators = mem_alloc(proto->iterators * sizeof(*frame->iterators));
            if (!frame->iterators) status = ATOM_NO_MEMORY;
            else status = iterator_begin(vm, r[b], &frame->iterators[a]);
            break;
        case OP_NEXT: case OP_NEXT_VALUE:
            if (!frame->iterators) status = atom_error(vm, "uninitialized iterator");
            else {
                bool more;
                if (op == OP_NEXT) status = iterator_next(vm, &frame->iterators[b], &r[c], &r[c + 1], &more);
                else {
                    AtomValue item;
                    status = iterator_next(vm, &frame->iterators[b], NULL, &item, &more);
                    if (status == ATOM_OK && more) r[c] = item;
                }
                r[a] = (AtomValue){.type = ATOM_BOOL, .as.boolean = more};
            }
            break;
        case OP_SUM_F64:
            if (frame->iterators) vm_sum_f64(vm, &frame->iterators[b], &r[a], &r[c]);
            break;
        case OP_RECORD_BATCH: status = vm_record_batch(vm, frame, a, b, c); break;
        case OP_TEXT: REQUIRE(b); status = plain_text(r[b], &r[a]); break;
        case OP_JOIN: REQUIRE(b); status = vm_join(vm, r[b], &r[a]); break;
        case OP_IMPORT: case OP_IMPORT_FILE:
            status = vm_import(vm, frame->function->program->filename, proto->constants[x],
                               op == OP_IMPORT_FILE, &r[a]);
            break;
        case OP_EXPORT: REQUIRE(a); status = table_store(vm, frame->exports, proto->constants[x], r[a]); break;
        case OP_TRY:
            if (frame->handler_count == frame->handler_capacity) {
                size_t next = frame->handler_capacity * 2;
                uint32_t *data = mem_atomic(next * sizeof(*data));
                if (!data) { status = ATOM_NO_MEMORY; break; }
                memcpy(data, frame->handlers, frame->handler_count * sizeof(*data));
                frame->handlers = data;
                frame->handler_capacity = next;
            }
            frame->handlers[frame->handler_count++] = x | (a << 16);
            break;
        case OP_END_TRY:
            if (!frame->handler_count) return vm_fail(vm, ATOM_BYTECODE_ERROR, NULL, (Location){0}, "invalid handler stack");
            --frame->handler_count;
            break;
        case OP_CATCH:
            if (!frame->has_pending) return vm_fail(vm, ATOM_BYTECODE_ERROR, NULL, (Location){0}, "no pending exception");
            r[a] = frame->pending;
            frame->pending = atom_null();
            frame->has_pending = false;
            break;
        case OP_THROW: REQUIRE(a); status = vm_raise(vm, r[a]); break;
        case OP_RETHROW: REQUIRE(a); status = r[a].type == VALUE_CANCELLED ? ATOM_CANCELLED : vm_raise(vm, r[a]); break;
        case OP_YIELD:
            REQUIRE(a);
            status = coroutine_suspend(vm, frame, r[a]);
            break;
        default: return vm_fail(vm, ATOM_BYTECODE_ERROR, NULL, (Location){0}, "invalid instruction");
        }
        if (status == ATOM_OK) {
            if (once) return ATOM_OK;
            continue;
        }
        goto failed;
unbound:
        status = atom_error(vm, "binding has no value yet");
failed:
        if (status == ATOM_SUSPENDED) return status;
        status = vm_accept_error(vm, frame, status);
        if (status != ATOM_OK || once) return status;
#undef REQUIRE
    }
    return vm_fail(vm, ATOM_BYTECODE_ERROR, NULL, (Location){0}, "function ended without returning");
}


AtomStatus vm_accept_error(AtomVM *vm, Frame *frame, AtomStatus status)
{
    frame->member_target.storage = NULL;
    if (status == ATOM_CANCELLED) {
        while (frame->handler_count) {
            uint32_t handler = frame->handlers[--frame->handler_count];
            if (!(handler >> 16)) continue;
            frame->pending = (AtomValue){.type = VALUE_CANCELLED};
            frame->has_pending = true;
            frame->pc = handler & UINT16_MAX;
            return ATOM_OK;
        }
        return status;
    }
    if (status == ATOM_RUNTIME_ERROR && frame->handler_count) {
        if (vm->has_raised) frame->pending = vm->raised;
        else {
            const char *message = vm->diagnostic.message ? vm->diagnostic.message : "runtime error";
            AtomStatus made = atom_string(message, strlen(message), &frame->pending);
            if (made != ATOM_OK) return made;
        }
        frame->has_pending = true;
        vm_clear(vm);
        frame->pc = frame->handlers[--frame->handler_count] & UINT16_MAX;
        return ATOM_OK;
    }
    if (vm->diagnostic.status == ATOM_OK)
        vm_fail(vm, status, NULL, (Location){0}, "%s",
                status == ATOM_NO_MEMORY ? "memory allocation failed" :
                status == ATOM_LIMIT ? "instruction limit exceeded" :
                status == ATOM_INTERRUPTED ? "execution interrupted" : "operation failed");
    return status;
}

AtomStatus vm_native_entry(AtomVM *vm, Frame *frame, AtomNativeEntry entry, bool jit, AtomValue *out)
{
    AtomNativeFrame native = {
        .vm = vm, .frame = frame, .result = out,
        .iterators = &frame->iterators,
        .accounting = vm->profile.enabled || vm->config.instruction_limit != 0,
    };
    if (vm->profile.enabled) {
        ++vm->profile.native_entries;
        if (jit) ++vm->profile.jit_entries;
        else ++vm->profile.aot_entries;
    }
    int result = entry(&native);
    if (result == -1 && frame->done) return ATOM_OK;
    if (result < -1 && result >= -1 - (int)ATOM_CANCELLED) return (AtomStatus)(-result - 1);
    return vm_fail(vm, ATOM_BYTECODE_ERROR, NULL, (Location){0}, "invalid native execution state");
}

AtomStatus vm_dispatch(AtomVM *vm, Frame *frame, AtomValue *out)
{
    return dispatch(vm, frame, out, false);
}

int atom_native_step(AtomNativeFrame *native, unsigned pc)
{
    if (native->vm->profile.enabled) ++native->vm->profile.runtime_steps;
    native->frame->pc = pc;
    AtomStatus status = dispatch(native->vm, native->frame, native->result, true);
    native->accounting = native->vm->profile.enabled || native->vm->config.instruction_limit != 0;
    if (status != ATOM_OK || native->frame->done) return -1 - (int)status;
    return (int)native->frame->pc;
}

int atom_native_call(AtomNativeFrame *native, unsigned pc)
{
    AtomVM *vm = native->vm;
    Frame *frame = native->frame;
    frame->pc = pc;
    if (vm->profile.enabled) ++vm->profile.runtime_steps;
    AtomStatus status = tick(vm, frame);
    if (status != ATOM_OK) return -1 - (int)status;
    Word word = frame->function->prototype->code[pc];
    status = call_registers(vm, frame->regs, a_of(word), b_of(word), c_of(word));
    native->accounting = vm->profile.enabled || vm->config.instruction_limit != 0;
    if (status == ATOM_SUSPENDED) return -1 - (int)status;
    if (status != ATOM_OK) status = vm_accept_error(vm, frame, status);
    return status == ATOM_OK ? (int)frame->pc : -1 - (int)status;
}

int atom_native_tick(AtomNativeFrame *native, unsigned pc)
{
    native->frame->pc = pc;
    AtomStatus status = tick(native->vm, native->frame);
    if (status == ATOM_OK && native->vm->profile.enabled) ++native->vm->profile.native_instructions;
    return status == ATOM_OK ? (int)native->frame->pc : -1 - (int)status;
}

int atom_native_pc(AtomNativeFrame *native) { return (int)native->frame->pc; }
AtomValue *atom_native_registers(AtomNativeFrame *native) { return native->frame->regs; }
const AtomValue *atom_native_constants(AtomNativeFrame *native)
{
    return native->frame->function->prototype->constants;
}
