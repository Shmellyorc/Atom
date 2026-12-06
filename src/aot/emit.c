#include "emit.h"
#include "atom_native.h"
#include "bytecode/native_flow.h"
#include "partition.h"

AtomStatus
aot_emit_registry(const AtomProgram *program, const AtomNativePackage *package, AtomWrite write, void *context);
void aot_flush(Output *output)
{
    if (output->status == ATOM_OK && output->line.length &&
        !output->write(output->context, output->line.data, output->line.length))
    {
        output->status = ATOM_IO_ERROR;
    }
    output->line.length = 0;
}

static bool encoded_byte(void *context, const char *data, size_t size)
{
    static const char hex_digits[] = "0123456789abcdef";
    Output *out = context;
    out->encoded_bytes += size;
    for (size_t i = 0; i < size && out->status == ATOM_OK; ++i)
    {
        unsigned byte = (unsigned char)data[i];
        char token[] = { '0', 'x', hex_digits[byte >> 4], hex_digits[byte & 0x0f], ',' };
        if (!buf_write(&out->line, token, sizeof(token)))
        {
            out->status = ATOM_NO_MEMORY;
        }
        if (out->line.length >= 80)
        {
            if (!buf_write(&out->line, "\n", 1))
            {
                out->status = ATOM_NO_MEMORY;
            }
            aot_flush(out);
        }
    }
    return out->status == ATOM_OK;
}

static void tick(Output *out, const Prototype *f, size_t pc)
{
    LINE(out,
         "    next = atom_native_account(f, %zu, %s);\n    if (next < 0) return next;\n",
         pc,
         native_poll_at(f->code[pc], pc) ? "true" : "false");
}

static void literal_read(Output *out, const Prototype *function, size_t pc, const NativeLiteralRead *plan)
{
    LINE(out, "    if (atom_native_unmetered(f)");
    for (size_t pos = pc + 1; pos < plan->key; pos += 2)
    {
        Word init = function->code[pos];
        if (op_of(init) == OP_READ)
        {
            LINE(out, " && (unsigned)r[%u].type != ATOM_NATIVE_UNSET", b_of(init));
        }
    }
    LINE(out, ") {\n        AtomValue element;\n");
    tick(out, function, pc);
    for (size_t pos = pc + 1; pos < plan->key; pos += 2)
    {
        Word init = function->code[pos];
        tick(out, function, pos);
        if (op_of(init) == OP_LOAD)
        {
            LINE(out, "        r[%u] = constants[%u];\n", plan->scratch, x_of(init));
        }
        else
        {
            LINE(out, "        r[%u] = r[%u];\n", plan->scratch, b_of(init));
        }
        tick(out, function, pos + 1);
        if ((pos - pc - 1) / 2 == plan->item)
        {
            LINE(out, "        element = r[%u];\n", plan->scratch);
        }
    }
    tick(out, function, plan->key);
    LINE(out, "        r[%u] = constants[%u];\n", plan->scratch, x_of(function->code[plan->key]));
    tick(out, function, plan->end);
    LINE(out, "        r[%u] = element;\n        goto l%zu;\n    }\n", a_of(function->code[pc]), plan->end + 1);
}

static void step_resume(Output *out, size_t pc, size_t length)
{
    if (pc + 1 < length)
    {
        LINE(out, "    if (next == %zu) goto l%zu;\n", pc + 1, pc + 1);
    }
    LINE(out, "    goto resume;\n");
}

static void runtime_step(Output *out, size_t pc, size_t length, const char *helper)
{
    LINE(out, "    next = %s(f, %zu);\n", helper, pc);
    step_resume(out, pc, length);
}

static void fallback(Output *out, size_t pc, size_t length)
{
    runtime_step(out, pc, length, "atom_native_step");
}

static void binding_instruction(Output *out, const Prototype *function, size_t pc)
{
    if (pc + 1 < function->length)
    {
        NativeBinding binding = native_binding_operands(function->code[pc]);
        LINE(out,
             "    {\n        AtomValue *cell = &bindings.%s[%u]%svalue;\n"
             "        AtomValue *reg = &r[%u];\n"
             "        if ((unsigned)%s->type != ATOM_NATIVE_UNSET) {\n"
             "            next = atom_native_tick(f, %zu);\n"
             "            if (next < 0) return next;\n"
             "            *%s = *%s;\n"
             "            goto l%zu;\n"
             "        }\n"
             "    }\n",
             binding.captured ? "captures" : "locals",
             binding.cell,
             binding.captured ? "->" : ".",
             binding.reg,
             binding.load ? "cell" : "reg",
             pc,
             binding.load ? "reg" : "cell",
             binding.load ? "cell" : "reg",
             pc + 1);
    }
    runtime_step(out, pc, function->length, "atom_native_binding");
}

static void integer_guard(Output *out, const NativeFlow *flow, unsigned left, unsigned right, bool shift)
{
    LINE(out, "    ");
    bool check_left = flow->register_types[left] != ATOM_INT;
    bool check_right = flow->register_types[right] != ATOM_INT;
    if (check_left || check_right || shift)
    {
        LINE(out, "if (");
        if (check_left)
        {
            LINE(out, "r[%u].type == ATOM_INT", left);
        }
        if (check_right)
        {
            LINE(out, "%sr[%u].type == ATOM_INT", check_left ? " && " : "", right);
        }
        if (shift)
        {
            LINE(out, "%s(uint64_t)r[%u].as.integer < 64", check_left || check_right ? " && " : "", right);
        }
        LINE(out, ") ");
    }
    LINE(out, "{\n");
}

static void
range_value(Output *out, const Prototype *function, size_t pc, unsigned dest, unsigned slot, unsigned item)
{
    // Only add the extra fast path at loop heads initialized from a range expression.
    if (pc < 2 || op_of(function->code[pc - 1]) != OP_ITER || op_of(function->code[pc - 2]) != OP_RANGE ||
        a_of(function->code[pc - 1]) != slot || b_of(function->code[pc - 1]) != a_of(function->code[pc - 2]))
    {
        return;
    }
    // Keep range materialization separate from the mixed-value iterator join.
    LINE(out,
         "    {\n        AtomNativeIterator *items = *f->iterators;\n"
         "        if (items && items[%u].mode == ATOM_ITER_RANGE) {\n",
         slot);
    tick(out, function, pc);
    LINE(out,
         "            AtomNativeIterator *iterator = items + %u;\n"
         "            bool more = iterator->next < iterator->end;\n"
         "            if (more) r[%u] = (AtomValue){.type=ATOM_INT,.as.integer=iterator->next++};\n"
         "            r[%u] = (AtomValue){.type=ATOM_BOOL,.as.boolean=more};\n"
         "            goto l%zu;\n        }\n    }\n",
         slot,
         item,
         dest,
         pc + 1);
}

static void indexed_projection(Output *out, const Prototype *function, size_t pc, const uint8_t *entries)
{
    if (function->length - pc <= 3 || entries[pc + 1] || entries[pc + 2])
    {
        return;
    }
    Word index = function->code[pc], name = function->code[pc + 1], member = function->code[pc + 2];
    unsigned destination = a_of(index), field = a_of(name);
    if (op_of(name) != OP_LOAD || op_of(member) != OP_MEMBER || destination == field ||
        a_of(member) != destination || b_of(member) != destination || c_of(member) != field ||
        function->constants[x_of(name)].type != ATOM_STRING)
    {
        return;
    }
    LINE(out,
         "    if (r[%u].type == ATOM_PACKED) {\n"
         "        next = atom_native_index_project(f, %zu, r + %u, r + %u, r + %u, r + %u, constants[%u]);\n"
         "        if (next == %zu) goto l%zu;\n"
         "        if (next < 0) return next;\n"
         "    }\n",
         b_of(index),
         pc,
         destination,
         b_of(index),
         c_of(index),
         field,
         x_of(name),
         pc + 3,
         pc + 3);
}

static void instruction(Output *out,
                        const Prototype *f,
                        size_t pc,
                        const AtomValue *hints,
                        const NativeFlow *flow,
                        const uint8_t *entries)
{
    Word w = f->code[pc];
    unsigned a = a_of(w), b = b_of(w), c = c_of(w), x = x_of(w);
    AtomType type = flow->register_types[a];
    bool signed_operands = flow->register_types[b] == ATOM_INT && flow->register_types[c] == ATOM_INT;
    LINE(out, "l%zu: ;\n", pc);
    switch (op_of(w))
    {
    case OP_ARRAY_RESERVE:
    {
        NativeLiteralRead plan;
        if (native_literal_read(f, entries, pc, &plan))
        {
            literal_read(out, f, pc, &plan);
        }
        fallback(out, pc, f->length);
        break;
    }
    case OP_RETURN:
        if (type != ATOM_NULL)
        {
            LINE(out, "    return atom_native_return(f, %zu, r[%u]);\n", pc, a);
        }
        else
        {
            LINE(out,
                 "    if ((unsigned)r[%u].type != ATOM_NATIVE_UNSET) {\n"
                 "        return atom_native_return(f, %zu, r[%u]);\n    }\n",
                 a,
                 pc,
                 a);
            fallback(out, pc, f->length);
        }
        break;
    case OP_CALL:
        if (!reuse_ffi_record_at(f, pc) && !reuse_array_pair_at(f, pc))
        {
            const char *call =
                f->native_flags & NATIVE_SCALAR_CALLS ? "atom_native_call_scalar" : "atom_native_call_fixed";
            LINE(out, "    next = %s(f, %zu, r + %u, r + %u, %u);\n", call, pc, a, b, c);
            step_resume(out, pc, f->length);
            break;
        }
        runtime_step(out, pc, f->length, "atom_native_call");
        break;
    case OP_CALL_METHOD:
        runtime_step(
            out, pc, f->length, reuse_ffi_record_at(f, pc) ? "atom_native_call" : "atom_native_call_plain");
        break;
    case OP_LOCAL_GET:
    case OP_LOCAL_SET:
    case OP_UP_GET:
    case OP_UP_SET:
        binding_instruction(out, f, pc);
        break;
    case OP_GET:
        indexed_projection(out, f, pc, entries);
        if (pc + 1 < f->length &&
            (flow->register_types[c] == ATOM_INT || flow->register_types[b] == ATOM_ARRAY))
        {
            LINE(out,
                 "    {\n        const AtomValue *slot = atom_native_dense_slot(r[%u], r[%u]);\n"
                 "        if (slot) {\n",
                 b,
                 c);
            tick(out, f, pc);
            LINE(out, "            r[%u] = *slot;\n            goto l%zu;\n        }\n    }\n", a, pc + 1);
        }
        LINE(out, "    next = atom_native_index_read(f, %zu, r + %u, r + %u, r + %u);\n", pc, a, b, c);
        step_resume(out, pc, f->length);
        break;
    case OP_MEMBER:
    case OP_METHOD:
    case OP_SET:
    case OP_MEMBER_CHAIN:
    case OP_MEMBER_TARGET:
    case OP_TARGET_GET:
    case OP_TARGET_SET:
        runtime_step(out, pc, f->length, "atom_native_access");
        break;
    case OP_RECORD_ADD:
    case OP_RECORD_SUB:
    case OP_RECORD_MUL:
    {
        if (pc + 1 == f->length)
        {
            fallback(out, pc, f->length);
            break;
        }
        Op op = op_of(w);
        LINE(out, "    if (atom_native_record_pair(f, %u, %u)) {\n", a, x);
        tick(out, f, pc);
        LINE(out,
             "    double a, b;\n    memcpy(&a, f->record.left, sizeof(a));\n"
             "    memcpy(&b, f->record.right, sizeof(b));\n    a = a %c b;\n"
             "    memcpy(f->record.left, &a, sizeof(a));\n    goto l%zu;\n    }\n",
             op == OP_RECORD_ADD   ? '+'
             : op == OP_RECORD_SUB ? '-'
                                   : '*',
             pc + 1);
        fallback(out, pc, f->length);
        break;
    }
    case OP_NEXT:
    case OP_NEXT_VALUE:
        if (pc + 1 == f->length)
        {
            fallback(out, pc, f->length);
            break;
        }
        if (op_of(w) == OP_NEXT_VALUE)
        {
            NativeRangePlan plan;
            if (native_range_plan(f, pc, hints, &plan))
            {
                aot_emit_range(out, f, pc, &plan);
            }
            range_value(out, f, pc, a, b, c);
        }
        LINE(out,
             "    {\n        AtomNativeIterator *items = *f->iterators;\n"
             "        if (items && atom_iter_fast(items + %u)) {\n",
             b);
        tick(out, f, pc);
        if (op_of(w) == OP_NEXT)
        {
            LINE(out, "    bool more = atom_iter_advance(items + %u, r + %u, r + %u);\n", b, c, c + 1);
        }
        else
        {
            LINE(out,
                 "    AtomValue item;\n    bool more = atom_iter_advance(items + %u, NULL, &item);\n"
                 "    if (more) r[%u] = item;\n",
                 b,
                 c);
        }
        LINE(out,
             "    r[%u] = (AtomValue){.type=ATOM_BOOL,.as.boolean=more};\n"
             "    goto l%zu;\n        }\n    }\n",
             a,
             pc + 1);
        runtime_step(out, pc, f->length, "atom_native_iterate");
        break;
    case OP_NULL:
    case OP_LOAD:
    case OP_MOVE:
        if (pc + 1 == f->length)
        {
            fallback(out, pc, f->length);
            break;
        }
        tick(out, f, pc);
        if (op_of(w) == OP_NULL)
        {
            LINE(out, "    r[%u] = (AtomValue){0};\n", a);
        }
        else if (op_of(w) == OP_LOAD)
        {
            LINE(out, "    r[%u] = constants[%u];\n", a, x);
        }
        else
        {
            LINE(out, "    r[%u] = r[%u];\n", a, b);
        }
        LINE(out, "    goto l%zu;\n", pc + 1);
        break;
    case OP_READ:
        if (pc + 1 == f->length)
        {
            fallback(out, pc, f->length);
            break;
        }
        bool guard = flow->register_types[b] == ATOM_NULL;
        if (guard)
        {
            LINE(out, "    if ((unsigned)r[%u].type != ATOM_NATIVE_UNSET) {\n", b);
        }
        tick(out, f, pc);
        LINE(out, "    r[%u] = r[%u];\n    goto l%zu;\n", a, b, pc + 1);
        if (guard)
        {
            LINE(out, "    }\n");
            fallback(out, pc, f->length);
        }
        break;
    case OP_ADD:
    case OP_SUB:
    case OP_MUL:
    case OP_MOD:
    {
        if (pc + 1 == f->length)
        {
            fallback(out, pc, f->length);
            break;
        }
        Op op = op_of(w);
        const char *function = op == OP_ADD   ? "atom_add_i64"
                               : op == OP_SUB ? "atom_sub_i64"
                               : op == OP_MUL ? "atom_mul_i64"
                                              : "atom_mod_i64";
        integer_guard(out, flow, b, c, false);
        LINE(out,
             "        int64_t answer;\n"
             "        if (%s(r[%u].as.integer, r[%u].as.integer, &answer)) {\n",
             function,
             b,
             c);
        tick(out, f, pc);
        LINE(out,
             "    r[%u] = (AtomValue){.type=ATOM_INT,.as.integer=answer};\n"
             "    goto l%zu;\n        }\n    }\n",
             a,
             pc + 1);
        if (op != OP_MOD && !signed_operands)
        {
            LINE(out,
                 "    if ((r[%u].type == ATOM_FLOAT && (r[%u].type == ATOM_FLOAT || r[%u].type == ATOM_INT)) "
                 "||\n"
                 "        (r[%u].type == ATOM_INT && r[%u].type == ATOM_FLOAT)) {\n",
                 b,
                 c,
                 c,
                 b,
                 c);
            tick(out, f, pc);
            LINE(out,
                 "    double left = r[%u].type == ATOM_INT ? (double)r[%u].as.integer : r[%u].as.real;\n"
                 "    double right = r[%u].type == ATOM_INT ? (double)r[%u].as.integer : r[%u].as.real;\n"
                 "    r[%u] = (AtomValue){.type=ATOM_FLOAT,.as.real=left %c right};\n"
                 "    goto l%zu;\n    }\n",
                 b,
                 b,
                 b,
                 c,
                 c,
                 c,
                 a,
                 op == OP_ADD   ? '+'
                 : op == OP_SUB ? '-'
                                : '*',
                 pc + 1);
        }
        fallback(out, pc, f->length);
        break;
    }
    case OP_EQ:
    case OP_NE:
    case OP_LT:
    case OP_LE:
    case OP_GT:
    case OP_GE:
    {
        if (pc + 1 == f->length)
        {
            fallback(out, pc, f->length);
            break;
        }
        static const char *const operators[] = { "==", "!=", "<", "<=", ">", ">=" };
        integer_guard(out, flow, b, c, false);
        tick(out, f, pc);
        LINE(out,
             "    r[%u] = (AtomValue){.type=ATOM_BOOL,.as.boolean=r[%u].as.integer %s r[%u].as.integer};\n"
             "    goto l%zu;\n    }\n",
             a,
             b,
             operators[op_of(w) - OP_EQ],
             c,
             pc + 1);
        if (!signed_operands)
        {
            fallback(out, pc, f->length);
        }
        break;
    }
    case OP_BAND:
    case OP_BOR:
    case OP_BXOR:
    case OP_SHL:
    case OP_SHR:
    {
        if (pc + 1 == f->length)
        {
            fallback(out, pc, f->length);
            break;
        }
        Op op = op_of(w);
        bool shift = op == OP_SHL || op == OP_SHR;
        integer_guard(out, flow, b, c, shift);
        tick(out, f, pc);
        if (op == OP_SHL)
        {
            LINE(out,
                 "    int64_t answer = atom_signed_bits((uint64_t)r[%u].as.integer << r[%u].as.integer);\n",
                 b,
                 c);
        }
        else if (op == OP_SHR)
        {
            LINE(out,
                 "    int64_t answer = atom_shift_right_i64(r[%u].as.integer, (unsigned)r[%u].as.integer);\n",
                 b,
                 c);
        }
        else
        {
            static const char operators[] = { '&', '|', '^' };
            LINE(out,
                 "    int64_t answer = r[%u].as.integer %c r[%u].as.integer;\n",
                 b,
                 operators[op - OP_BAND],
                 c);
        }
        LINE(out,
             "    r[%u] = (AtomValue){.type=ATOM_INT,.as.integer=answer};\n    goto l%zu;\n    }\n",
             a,
             pc + 1);
        if (shift || !signed_operands)
        {
            fallback(out, pc, f->length);
        }
        break;
    }
    case OP_JUMP:
        tick(out, f, pc);
        LINE(out, "    goto l%u;\n", x);
        break;
    case OP_JTRUE:
    case OP_JFALSE:
    case OP_JNULL:
    case OP_JSET:
    {
        if (pc + 1 == f->length)
        {
            fallback(out, pc, f->length);
            break;
        }
        Op op = op_of(w);
        bool guard = op != OP_JSET && type == ATOM_NULL;
        if (guard)
        {
            LINE(out, "    if ((unsigned)r[%u].type != ATOM_NATIVE_UNSET) {\n", a);
        }
        tick(out, f, pc);
        if (op == OP_JSET)
        {
            LINE(out, "    if ((unsigned)r[%u].type != ATOM_NATIVE_UNSET) {\n", a);
        }
        if (op == OP_JNULL)
        {
            LINE(out, "    if (r[%u].type == ATOM_NULL) {\n", a);
        }
        if (op == OP_JTRUE || op == OP_JFALSE)
        {
            if (type == ATOM_BOOL)
            {
                LINE(out, "    if (%sr[%u].as.boolean) {\n", op == OP_JFALSE ? "!" : "", a);
            }
            else
            {
                LINE(out,
                     "    if (%s(r[%u].type != ATOM_NULL && "
                     "(r[%u].type != ATOM_BOOL || r[%u].as.boolean))) {\n",
                     op == OP_JFALSE ? "!" : "",
                     a,
                     a,
                     a);
            }
        }
        LINE(out,
             "        goto l%u;\n    }\n"
             "    goto l%zu;\n",
             x,
             pc + 1);
        if (guard)
        {
            LINE(out, "    }\n");
            fallback(out, pc, f->length);
        }
        break;
    }
    default:
        fallback(out, pc, f->length);
        break;
    }
}

bool atom_visit_file_imports(const AtomProgram *program, AtomImportVisitor visitor, void *context)
{
    if (!program || !visitor)
    {
        return false;
    }
    for (size_t i = 0; i < program->data->count; ++i)
    {
        const Prototype *function = program->data->functions[i];
        for (size_t j = 0; j < function->length; ++j)
        {
            Word word = function->code[j];
            if (op_of(word) != OP_IMPORT_FILE)
            {
                continue;
            }
            const char *name;
            size_t length;
            if (!atom_string_bytes(function->constants[x_of(word)], &name, &length) ||
                memchr(name, 0, length) || !visitor(context, program->data->filename, name))
            {
                return false;
            }
        }
    }
    return true;
}

static bool has_binding_instructions(const Prototype *function)
{
    for (size_t pc = 0; pc + 1 < function->length; ++pc)
    {
        Op op = op_of(function->code[pc]);
        if (op >= OP_LOCAL_GET && op <= OP_UP_SET)
        {
            return true;
        }
    }
    return false;
}

static void emit_entry_state(Output *out, const Prototype *function)
{
    bool bindings = has_binding_instructions(function);
    if (bindings)
    {
        LINE(out, "    AtomNativeBindings bindings;\n");
    }
    LINE(out,
         "    AtomNativeEntryValues values;\n"
         "    int next = atom_native_entry_state(f, &values, %s);\n"
         "    AtomValue *r = values.registers;\n"
         "    const AtomValue *constants = values.constants;\n"
         "    (void)r;\n    (void)constants;\n    goto resume;\n",
         bindings ? "&bindings" : "NULL");
}

enum
{
    MAX_MEMBER_HINTS = 8
};

// Consider literal member names in the part of the function covered by backwards branches.
static size_t member_hint_sites(const Prototype *function, const uint8_t *entries, size_t *sites)
{
    size_t first = function->length, last = 0;
    for (size_t pc = 0; pc < function->length; ++pc)
    {
        Word word = function->code[pc];
        Op op = op_of(word);
        if (op >= OP_JUMP && op <= OP_JSET && x_of(word) < pc)
        {
            if (x_of(word) < first)
            {
                first = x_of(word);
            }
            last = pc;
        }
    }
    size_t count = 0;
    for (size_t pc = first ? first : 1; pc < last && count < MAX_MEMBER_HINTS; ++pc)
    {
        Word word = function->code[pc], key = function->code[pc - 1];
        if (op_of(word) == OP_MEMBER && !(entries[pc] & NATIVE_BRANCH) && op_of(key) == OP_LOAD &&
            a_of(key) == c_of(word) && function->constants[x_of(key)].type == ATOM_STRING)
        {
            sites[count++] = pc;
        }
    }
    return count;
}

static AtomStatus emit_program(Output *out, const AtomProgram *program, size_t index, unsigned part)
{
    const char *linkage = part ? "" : "static ";
    LINE(out, "%sconst unsigned char bytecode_%zu[] = {\n", linkage, index);
    out->encoded_bytes = 0;
    AtomStatus status = atom_encode(program, encoded_byte, out);
    if (out->status != ATOM_OK)
    {
        return out->status;
    }
    if (status != ATOM_OK)
    {
        return status;
    }
    LINE(out, "\n};\n");
    for (size_t i = 0; i < program->data->count && out->status == ATOM_OK; ++i)
    {
        const Prototype *f = program->data->functions[i];
        uint8_t *entries = native_entry_points(f);
        if (!entries)
        {
            return ATOM_NO_MEMORY;
        }
        LINE(out, "\nstatic int function_%zu_%zu(AtomNativeFrame *f)\n{\n", index, i);
        NativeDictUpdate dictionary = native_dict_update(f, entries);
        if (dictionary.stores)
        {
            LINE(out, "    size_t dictionary_ordinal = SIZE_MAX;\n");
        }
        size_t sites[MAX_MEMBER_HINTS];
        size_t site_count = member_hint_sites(f, entries, sites);
        for (size_t site = 0; site < site_count; ++site)
        {
            LINE(out, "    size_t member_%zu = SIZE_MAX;\n", sites[site]);
        }
        emit_entry_state(out, f);
        // Earlier literals provide speculative types. The generated loop checks the actual values.
        AtomValue hints[256] = { 0 };
        NativeFlow flow = { 0 };
        size_t site = 0;
        for (size_t pc = 0; pc < f->length; ++pc)
        {
            Word word = f->code[pc];
            if (entries[pc])
            {
                flow = (NativeFlow){ 0 };
            }
            bool dict_access = dictionary.stores &&
                               (pc == dictionary.read ||
                                (pc > dictionary.read && pc - dictionary.read <= NATIVE_DICT_UPDATE_SPAN &&
                                 (dictionary.stores >> (pc - dictionary.read - 1) & 1)));
            if (dict_access)
            {
                LINE(
                    out, "l%zu: ;\n    next = atom_native_dict_access(f, %zu, &dictionary_ordinal);\n", pc, pc);
                step_resume(out, pc, f->length);
            }
            else if (site < site_count && sites[site] == pc)
            {
                LINE(out, "l%zu: ;\n    next = atom_native_member_ordinal(f, %zu, &member_%zu);\n", pc, pc, pc);
                step_resume(out, pc, f->length);
                ++site;
            }
            else
            {
                instruction(out, f, pc, hints, &flow, entries);
            }
            native_flow_step(&flow, f, word);
            if (op_of(word) == OP_LOAD)
            {
                hints[a_of(word)].type = f->constants[x_of(word)].type;
            }
            if (op_of(word) == OP_MOVE || op_of(word) == OP_READ)
            {
                hints[a_of(word)].type = hints[b_of(word)].type;
            }
        }
        LINE(out, "resume:\n    switch (next) {\n");
        for (size_t pc = 0; pc < f->length; ++pc)
        {
            if (entries[pc] & NATIVE_RESUME)
            {
                LINE(out, "    case %zu: goto l%zu;\n", pc, pc);
            }
        }
        LINE(out, "    default: return next;\n    }\n}\n");
    }
    LINE(out, "\n%sconst AtomNativeEntry functions_%zu[] = {\n", linkage, index);
    for (size_t i = 0; i < program->data->count; ++i)
    {
        LINE(out, "    function_%zu_%zu,\n", index, i);
    }
    LINE(out, "};\n");
    return out->status;
}

AtomStatus aot_emit_build_c(const AtomProgram *program,
                            const AtomNativePackage *package,
                            const AotPartitions *partitions,
                            AtomWrite write,
                            void *context)
{
    if (!program || !write ||
        (package && ((package->size && !package->data) || (package->module_count && !package->modules))))
    {
        return ATOM_IO_ERROR;
    }
    Output out = { .write = write, .context = context };
    LINE(&out,
         "#include <atom_native_collection.h>\n#include <atom_native_iter.h>\n#include <stdio.h>\n\n"
         "#if ATOM_NATIVE_ABI != %u\n#error Incompatible Atom native ABI\n#endif\n",
         ATOM_NATIVE_ABI);
    bool split = partitions && partitions->count > 1;
    if (split)
    {
        LINE(&out, "#if ATOM_NATIVE_PART == 0\n");
    }
    AtomStatus status = emit_program(&out, program, 0, 0);
    if (status != ATOM_OK)
    {
        return status;
    }
    if (package && package->size)
    {
        LINE(&out, "static const unsigned char package_data[] = {\n");
        encoded_byte(&out, package->data, package->size);
        LINE(&out, "\n};\n");
    }
    if (package && package->module_count)
    {
        if (split)
        {
            LINE(&out, "#endif\n");
        }
        for (size_t i = 0; i < package->module_count; ++i)
        {
            const AtomProgram *module = package->modules[i];
            if (!module)
            {
                return ATOM_IO_ERROR;
            }
            unsigned part = split ? partitions->modules[i] : 0;
            if (split)
            {
                LINE(&out, "#if ATOM_NATIVE_PART == %u\n", part);
            }
            status = emit_program(&out, module, i + 1, part);
            if (status != ATOM_OK)
            {
                return status;
            }
            if (part)
            {
                LINE(&out,
                     "#elif ATOM_NATIVE_PART == 0\n"
                     "extern const unsigned char bytecode_%zu[%zu];\n"
                     "extern const AtomNativeEntry functions_%zu[%zu];\n",
                     i + 1,
                     out.encoded_bytes,
                     i + 1,
                     module->data->count);
            }
            LINE(&out, "static const char module_name_%zu[] = {\n", i + 1);
            encoded_byte(&out, module->data->filename, strlen(module->data->filename) + 1);
            LINE(&out, "\n};\n");
            if (split)
            {
                LINE(&out, "#endif\n");
            }
        }
        if (split)
        {
            LINE(&out, "#if ATOM_NATIVE_PART == 0\n");
        }
        LINE(&out, "static const AtomNativeModule native_modules[] = {\n");
        for (size_t i = 1; i <= package->module_count; ++i)
        {
            LINE(&out,
                 "    {module_name_%zu, bytecode_%zu, sizeof(bytecode_%zu), functions_%zu, %zu},\n",
                 i,
                 i,
                 i,
                 i,
                 package->modules[i - 1]->data->count);
        }
        LINE(&out, "};\n");
    }
    if (out.status == ATOM_OK && package && package->size && package->prune_modules)
    {
        status = aot_emit_registry(program, package, write, context);
        if (status != ATOM_OK)
        {
            return status;
        }
    }
    LINE(&out,
         "static bool console(void *context, const char *bytes, size_t length)\n"
         "{\n    (void)context;\n    return fwrite(bytes,1,length,stdout)==length;\n}\n"
         "static int atom_main(int argc, char **argv)\n{\n"
         "    AtomConfig config = {.write=console,.allow_files=true,.allow_ffi=true,"
         ".allow_process=true,.allow_network=true,.argc=(size_t)(argc-1),.argv=(const char *const *)(argv+1),"
         ".share_loaders_with_workers=true,"
         ".load_module=atom_file_module_load,.release_module=atom_file_module_release};\n");
    if (package && package->size)
    {
        LINE(&out,
             "    AtomPackage package;\n"
             "    if (!atom_package_open(&package,package_data,sizeof(package_data))) return 1;\n"
             "    atom_package_config(&package,&config);\n");
    }
    LINE(&out, "    AtomVM *vm = atom_vm_new(&config);\n    if (!vm) return 1;\n");
    if (package && package->module_count)
    {
        LINE(&out,
             "    if (!atom_set_native_modules(vm,ATOM_NATIVE_ABI,native_modules,"
             "sizeof(native_modules)/sizeof(native_modules[0]))) { atom_vm_free(vm); return 1; }\n");
    }
    LINE(&out,
         "    AtomProgram *program = NULL;\n"
         "    AtomStatus status = atom_decode(vm,bytecode_0,sizeof(bytecode_0),&program);\n"
         "    if (status == ATOM_OK) status = atom_run_native(vm,program,ATOM_NATIVE_ABI,"
         "sizeof(functions_0)/sizeof(functions_0[0]),functions_0,NULL);\n"
         "    if (status != ATOM_OK) {\n"
         "        const AtomDiagnostic *d = atom_diagnostic(vm);\n"
         "        fprintf(stderr,\"%%s:%%u:%%u: error: %%s\\n\","
         "d->filename?d->filename:\"Atom\",d->line,d->column,d->message?d->message:\"execution failed\");\n"
         "        if (d->trace) fputs(d->trace,stderr);\n"
         "    }\n    atom_program_free(program);\n    atom_vm_free(vm);\n"
         "    return status == ATOM_OK ? 0 : 1;\n}\n"
         "int main(int argc, char **argv)\n{\n"
         "#ifdef _WIN32\n    (void)argc;\n    (void)argv;\n    return atom_windows_main(atom_main);\n"
         "#else\n    return atom_main(argc, argv);\n#endif\n}\n");
    if (split)
    {
        LINE(&out, "#endif\n");
    }
    return out.status;
}

AtomStatus atom_emit_packaged_c(const AtomProgram *program,
                                const AtomNativePackage *package,
                                AtomWrite write,
                                void *context)
{
    return aot_emit_build_c(program, package, NULL, write, context);
}

AtomStatus atom_emit_c(const AtomProgram *program, AtomWrite write, void *context)
{
    return atom_emit_packaged_c(program, NULL, write, context);
}
