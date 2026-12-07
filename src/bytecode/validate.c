#include "bytecode.h"
#include "vm/vm.h"

static bool operand_valid(const ProgramData *p, size_t index, const Prototype *f, Instruction w)
{
    unsigned a = w.a, b = w.b, c = w.c, x = w.b;
    unsigned registers = f->registers;
    if (uses_abx(w.op) && c)
    {
        return false;
    }
    switch (w.op)
    {
    case OP_LOAD:
        return a < registers && x < f->constant_count;
    case OP_SESSION_STORE:
    case OP_SESSION_CONST:
        if (!p->interactive || index)
        {
            return false;
        }
        /* Interactive stores use the same constant format as exports. */
        return a < registers && x < f->constant_count && f->constants[x].type == ATOM_STRING;
    case OP_BUILTIN:
    case OP_IMPORT:
    case OP_IMPORT_FILE:
    case OP_EXPORT:
        if (a >= registers || x >= f->constant_count || f->constants[x].type != ATOM_STRING)
        {
            return false;
        }
        if (w.op == OP_EXPORT && index)
        {
            return false;
        }
        {
            String *text = (String *)f->constants[x].as.object;
            return !memchr(text->bytes, 0, text->length);
        }
    case OP_CLOSURE:
        return a < registers && x > index && x < p->count && p->functions[x] &&
               p->functions[x]->parent == index;
    case OP_SLOT_GET:
    case OP_SLOT_SET:
        return a < registers && x < f->binding_slots;
    case OP_NULL:
    case OP_ARRAY:
    case OP_TABLE:
    case OP_RETURN:
    case OP_CATCH:
    case OP_THROW:
    case OP_RETHROW:
        return a < registers && (b | c) == 0;
    case OP_DICT:
        return a < registers && x <= TABLE_EMBEDDED_ENTRIES;
    case OP_ARRAY_RESERVE:
        return a < registers && x > 0;
    case OP_YIELD:
        return index != 0 && a < registers && (b | c) == 0;
    case OP_RETURN_MODULE:
        return index == 0 && a == 0 && (b | c) == 0;
    case OP_LOCAL_GET:
        return a < registers && b < f->cells && c == 0;
    case OP_LOCAL_SET:
        return a < f->cells && b < registers && c == 0;
    case OP_UP_GET:
        return a < registers && b < f->capture_count && c == 0;
    case OP_UP_SET:
        return a < f->capture_count && b < registers && c == 0;
    case OP_JUMP:
        return a == 0 && x < f->length;
    case OP_TRY:
        return a <= 1 && x < f->length && instruction_at(f, x).op == OP_CATCH;
    case OP_END_TRY:
        return a == 0 && (b | c) == 0;
    case OP_JFALSE:
    case OP_JTRUE:
    case OP_JNULL:
    case OP_JSET:
        return a < registers && x < f->length;
    case OP_CALL:
        return a < registers && b < registers && c < registers - b;
    case OP_CALL_METHOD:
        return a < b && b < registers && c < registers - b;
    case OP_METHOD:
        return b < a && a < registers && c < registers;
    case OP_ITER:
        return a < f->iterators && b < registers && c == 0;
    case OP_NEXT:
        return a < registers && b < f->iterators && c < registers && registers - c >= 2;
    case OP_NEXT_VALUE:
    case OP_SUM_F64:
        return a < registers && b < f->iterators && c < registers && a != c;
    case OP_RECORD_BATCH:
        return a < f->iterators && b < registers && c && c <= RECORD_BATCH_MAX;
    case OP_RECORD_ADD:
    case OP_RECORD_SUB:
    case OP_RECORD_MUL:
        if (a >= registers || x >= f->constant_count || f->constant_count - x < 4)
        {
            return false;
        }
        for (unsigned i = x; i < x + 4; ++i)
        {
            if (f->constants[i].type != ATOM_STRING)
            {
                return false;
            }
        }
        return true;
    case OP_MEMBER_CHAIN:
        return a < registers && b < registers && c < registers && registers - c >= 2;
    case OP_REST:
        return a < registers && b < registers;
    case OP_MOVE:
    case OP_READ:
    case OP_NEG:
    case OP_POS:
    case OP_NOT:
    case OP_BNOT:
    case OP_APPEND:
    case OP_SPREAD:
    case OP_TEXT:
    case OP_JOIN:
        return a < registers && b < registers && c == 0;
    case OP_CALL_LIST:
    case OP_ADD:
    case OP_SUB:
    case OP_MUL:
    case OP_DIV:
    case OP_MOD:
    case OP_POW:
    case OP_EQ:
    case OP_NE:
    case OP_LT:
    case OP_LE:
    case OP_GT:
    case OP_GE:
    case OP_BAND:
    case OP_BOR:
    case OP_BXOR:
    case OP_SHL:
    case OP_SHR:
    case OP_GET:
    case OP_SET:
    case OP_MEMBER:
    case OP_RANGE:
    case OP_MEMBER_TARGET:
    case OP_TARGET_GET:
    case OP_TARGET_SET:
        return a < registers && b < registers && c < registers;
    default:
        return false;
    }
}

typedef struct
{
    uint32_t *states, *parents, *queue;
    size_t count;
    const Prototype *function;
} Flow;

static bool edge(Flow *flow, size_t pc, uint32_t state, bool exceptional)
{
    if (pc >= flow->function->length || (instruction_at(flow->function, pc).op == OP_CATCH) != exceptional)
    {
        return false;
    }
    if (flow->states[pc] != 0)
    {
        return flow->states[pc] == state;
    }
    flow->states[pc] = state;
    flow->queue[flow->count++] = (uint32_t)pc;
    return true;
}

static AtomStatus flow_validate(const Prototype *f)
{
    Flow flow = { .function = f };
    flow.states = mem_array(f->length, sizeof(*flow.states), true);
    flow.parents = mem_array(f->length, sizeof(*flow.parents), true);
    flow.queue = mem_array(f->length, sizeof(*flow.queue), true);
    if (!flow.states || !flow.parents || !flow.queue)
    {
        return ATOM_NO_MEMORY;
    }
    for (size_t i = 0; i < f->length; ++i)
    {
        flow.states[i] = 0;
    }
    if (!edge(&flow, 0, UINT32_MAX, false))
    {
        return ATOM_BYTECODE_ERROR;
    }
    for (size_t head = 0; head < flow.count; ++head)
    {
        size_t pc = flow.queue[head];
        uint32_t state = flow.states[pc];
        Instruction w = instruction_at(f, pc);
        Op op = w.op;
        if (op == OP_TRY)
        {
            if (!edge(&flow, w.b, state, true))
            {
                return ATOM_BYTECODE_ERROR;
            }
            flow.parents[pc] = state;
            state = (uint32_t)pc + 1;
        }
        else if (op == OP_END_TRY)
        {
            if (state == UINT32_MAX)
            {
                return ATOM_BYTECODE_ERROR;
            }
            state = flow.parents[state - 1];
        }
        else if (op == OP_RETURN || op == OP_RETURN_MODULE)
        {
            if (state != UINT32_MAX)
            {
                return ATOM_BYTECODE_ERROR;
            }
            continue;
        }
        else if (op == OP_THROW || op == OP_RETHROW)
        {
            continue;
        }
        else if (op >= OP_JUMP && op <= OP_JSET)
        {
            if (!edge(&flow, w.b, state, false))
            {
                return ATOM_BYTECODE_ERROR;
            }
            if (op == OP_JUMP)
            {
                continue;
            }
        }
        if (!edge(&flow, pc + 1, state, false))
        {
            return ATOM_BYTECODE_ERROR;
        }
    }
    mem_free(flow.states);
    mem_free(flow.parents);
    mem_free(flow.queue);
    return ATOM_OK;
}

AtomStatus bytecode_validate(AtomVM *vm, const ProgramData *program)
{
    if (!program->count || program->count > UINT32_MAX)
    {
        return vm_fail(vm, ATOM_BYTECODE_ERROR, program->filename, (Location){ 0 }, "invalid function count");
    }
    for (size_t i = 0; i < program->count; ++i)
    {
        Prototype *f = program->functions[i];
        if (!f || !f->length || f->length > UINT32_MAX || f->constant_count > UINT32_MAX ||
            (!f->wide_code && (f->length > UINT16_MAX || f->registers > UINT8_MAX || f->cells > UINT8_MAX ||
                               f->capture_count > UINT8_MAX || f->iterators > UINT8_MAX)) ||
            f->parameters > f->registers ||
            (f->cells > f->registers && f->cells - f->registers > f->binding_slots) ||
            (f->variadic && !f->parameters) || f->required > (unsigned)f->parameters - f->variadic ||
            (f->receiver && !f->required) ||
            (!i && (f->parent != UINT32_MAX || f->capture_count || f->parameters)) || (i && f->parent >= i))
        {
            return vm_fail(vm,
                           ATOM_BYTECODE_ERROR,
                           program->filename,
                           (Location){ 0 },
                           "invalid metadata for function %zu",
                           i);
        }
        bool inline_used[UINT8_MAX] = { false };
        bool *used = inline_used;
        if (f->parameters && f->cells > UINT8_MAX)
        {
            used = mem_array(f->cells, sizeof(*used), true);
            if (!used)
            {
                return ATOM_NO_MEMORY;
            }
            memset(used, 0, f->cells * sizeof(*used));
        }
        for (unsigned param = 0; param < f->parameters; ++param)
        {
            unsigned cell = f->parameter_cells[param];
            if (cell == UINT32_MAX)
            {
                continue;
            }
            if (cell >= f->cells || used[cell])
            {
                return vm_fail(
                    vm, ATOM_BYTECODE_ERROR, program->filename, (Location){ 0 }, "invalid parameter cell");
            }
            used[cell] = true;
        }
        if (used != inline_used)
        {
            mem_free(used);
        }
        for (unsigned j = 0; j < f->capture_count; ++j)
        {
            Capture capture = f->captures[j];
            Prototype *parent = program->functions[f->parent];
            if (capture.slot >= (capture.parent_cell ? parent->cells : parent->capture_count))
            {
                return vm_fail(
                    vm, ATOM_BYTECODE_ERROR, program->filename, (Location){ 0 }, "invalid capture slot");
            }
        }
        for (size_t pc = 0; pc < f->length; ++pc)
        {
            Instruction word = instruction_at(f, pc);
            if (!operand_valid(program, i, f, word))
            {
                return vm_fail(vm,
                               ATOM_BYTECODE_ERROR,
                               program->filename,
                               f->locations[pc],
                               "invalid instruction at offset %zu",
                               pc);
            }
        }
        AtomStatus status = flow_validate(f);
        if (status != ATOM_OK)
        {
            return vm_fail(
                vm, status, program->filename, (Location){ 0 }, "invalid control flow in %s", f->name);
        }
        if (!f->wide_code && !vm->heap && !vm->debug_step)
        {
            bytecode_plan(f);
        }
    }
    bytecode_plan_frames(program, !vm->heap && !vm->debug_step);
    return ATOM_OK;
}
