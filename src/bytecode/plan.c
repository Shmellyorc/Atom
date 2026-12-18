#include "native_flow.h"

typedef struct
{
    unsigned inputs[3], count;
    unsigned output;
    bool known, body;
} Registers;

typedef struct
{
    uint16_t *seen, visit;
    size_t remaining, cursor_call_remaining;
} AliasFlow;

static Registers registers(Word word)
{
    unsigned a = a_of(word), b = b_of(word), c = c_of(word);
    switch (op_of(word))
    {
    case OP_NULL:
    case OP_LOAD:
    case OP_LOCAL_GET:
    case OP_UP_GET:
    case OP_BUILTIN:
        return (Registers){ .output = a, .known = true, .body = true };
    case OP_MOVE:
    case OP_READ:
    case OP_NEG:
    case OP_POS:
    case OP_NOT:
    case OP_BNOT:
        return (Registers){ .inputs = { b }, .count = 1, .output = a, .known = true, .body = true };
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
    case OP_RANGE:
    case OP_GET:
    case OP_MEMBER:
    case OP_MEMBER_TARGET:
    case OP_TARGET_GET:
        return (Registers){ .inputs = { b, c }, .count = 2, .output = a, .known = true, .body = true };
    case OP_MEMBER_CHAIN:
        return (Registers){ .inputs = { b, c, c + 1 }, .count = 3, .output = a, .known = true, .body = true };
    case OP_SET:
    case OP_TARGET_SET:
        return (
            Registers){ .inputs = { a, b, c }, .count = 3, .output = UINT8_MAX, .known = true, .body = true };
    case OP_RECORD_ADD:
    case OP_RECORD_SUB:
    case OP_RECORD_MUL:
        return (Registers){ .inputs = { a }, .count = 1, .output = UINT8_MAX, .known = true, .body = true };
    case OP_CLOSURE:
    case OP_ARRAY:
    case OP_ARRAY_RESERVE:
    case OP_DICT:
    case OP_TABLE:
    case OP_IMPORT:
    case OP_IMPORT_FILE:
        return (Registers){ .output = a, .known = true };
    case OP_LOCAL_SET:
    case OP_UP_SET:
    case OP_ITER:
        return (Registers){ .inputs = { b }, .count = 1, .output = UINT8_MAX, .known = true };
    case OP_REST:
    case OP_TEXT:
    case OP_JOIN:
        return (Registers){ .inputs = { b }, .count = 1, .output = a, .known = true };
    case OP_METHOD:
        // This also overwrites b. Ignoring that write only makes the proof more conservative.
        return (Registers){ .inputs = { a, c }, .count = 2, .output = a, .known = true };
    case OP_CALL_LIST:
        return (Registers){ .inputs = { b, c }, .count = 2, .output = a, .known = true };
    case OP_APPEND:
    case OP_SPREAD:
        return (Registers){ .inputs = { a, b }, .count = 2, .output = UINT8_MAX, .known = true };
    case OP_SESSION_STORE:
    case OP_SESSION_CONST:
    case OP_EXPORT:
    case OP_YIELD:
    case OP_SUM_F64:
        return (Registers){ .inputs = { a }, .count = 1, .output = UINT8_MAX, .known = true };
    case OP_RECORD_BATCH:
        // The batch can overwrite b, but its inputs are the iterator and its constant field names.
        return (Registers){ .output = UINT8_MAX, .known = true };
    default:
        return (Registers){ 0 };
    }
}

// Track same-register lookup/store operands through a short update region.
// An ordinal is only a hint. The runtime still checks the current entry.
NativeDictUpdate native_dict_update(const Prototype *function, const uint8_t *entries)
{
    const Word *code = function->code;
    bool local_dict[UINT8_MAX + 1] = { 0 };
    bool has_local_dict = false;
    for (size_t pc = 0; pc + 1 < function->length; ++pc)
    {
        Op op = op_of(code[pc]);
        if ((entries[pc] & NATIVE_BRANCH) || (op >= OP_JUMP && op <= OP_JSET))
        {
            break;
        }
        Word move = code[pc + 1];
        if (op == OP_DICT && op_of(move) == OP_MOVE && b_of(move) == a_of(code[pc]))
        {
            local_dict[a_of(move)] = true;
            has_local_dict = true;
        }
    }
    if (!has_local_dict)
    {
        return (NativeDictUpdate){ 0 };
    }
    for (size_t read = 2; read < function->length; ++read)
    {
        Word lookup = code[read], receiver = code[read - 2], key = code[read - 1];
        if (op_of(lookup) != OP_GET || op_of(receiver) != OP_READ || op_of(key) != OP_READ ||
            a_of(receiver) != b_of(lookup) || a_of(key) != c_of(lookup) || (entries[read] & NATIVE_BRANCH) ||
            (entries[read - 1] & NATIVE_BRANCH))
        {
            continue;
        }
        unsigned table_reg = b_of(receiver), key_reg = b_of(key);
        if (!local_dict[table_reg] || a_of(lookup) == table_reg || a_of(lookup) == key_reg ||
            table_reg == key_reg)
        {
            continue;
        }
        uint64_t stores = 0;
        bool in_loop = false;
        enum
        {
            DICT_RECEIVER = 1,
            DICT_KEY = 2
        };
        uint8_t origins[UINT8_MAX + 1] = { 0 };
        for (size_t pc = read + 1; pc < function->length && pc - read <= NATIVE_DICT_UPDATE_SPAN; ++pc)
        {
            Word word = code[pc];
            Op op = op_of(word);
            if (entries[pc] & NATIVE_BRANCH)
            {
                memset(origins, 0, sizeof(origins));
            }
            origins[table_reg] = DICT_RECEIVER;
            origins[key_reg] = DICT_KEY;
            unsigned a = a_of(word), b = b_of(word);
            if (op == OP_SET && origins[a] == DICT_RECEIVER && origins[b] == DICT_KEY)
            {
                stores |= UINT64_C(1) << (pc - read - 1);
            }
            if (op >= OP_JUMP && op <= OP_JSET)
            {
                if (x_of(word) <= read)
                {
                    in_loop = true;
                    break;
                }
                continue;
            }
            Registers use = registers(word);
            unsigned output = op == OP_CALL ? a : use.output;
            if ((!use.known && op != OP_CALL) || op == OP_METHOD || op == OP_SUM_F64 || op == OP_RECORD_BATCH ||
                output == table_reg || output == key_reg)
            {
                break;
            }
            origins[output] = op == OP_READ || op == OP_MOVE ? origins[b] : 0;
        }
        if (stores && in_loop)
        {
            return (NativeDictUpdate){ .read = read, .stores = stores };
        }
    }
    return (NativeDictUpdate){ 0 };
}

typedef struct
{
    uint16_t child;
    uint8_t capture;
} CallTarget;

static bool
calls_keep_stack(const ProgramData *program, const Prototype *function, bool allow_guard, uint8_t *guard)
{
    uint8_t *entries = native_entry_points(function);
    if (!entries)
    {
        return false;
    }
    CallTarget targets[UINT8_MAX + 1] = { 0 };
    bool safe = true, direct_call = false;
    for (size_t pc = 0; safe && pc < function->length; ++pc)
    {
        Word word = function->code[pc];
        Op op = op_of(word);
        // Discard straight-line facts on control-flow joins and exceptional entries.
        if ((entries[pc] & NATIVE_BRANCH) || op == OP_CATCH)
        {
            memset(targets, 0, sizeof(targets));
        }
        unsigned a = a_of(word), b = b_of(word);
        switch (op)
        {
        case OP_CLOSURE:
            targets[a] = (CallTarget){ .child = (uint16_t)x_of(word) };
            break;
        case OP_UP_GET:
            targets[a] = (CallTarget){ .capture = (uint8_t)(b + 1) };
            break;
        case OP_MOVE:
        case OP_READ:
            targets[a] = targets[b];
            break;
        case OP_CALL:
        {
            CallTarget target = targets[b];
            if (target.capture)
            {
                // The guarded call group must use a single captured target and cannot enter other code.
                safe = allow_guard && !direct_call && (!*guard || *guard == target.capture);
                *guard = target.capture;
            }
            else
            {
                safe = !*guard && target.child && program->functions[target.child]->stack_frame_safe;
                direct_call = true;
            }
            targets[a] = (CallTarget){ 0 };
            break;
        }
        default:
        {
            Registers use = registers(word);
            if (!use.known || op == OP_METHOD || op == OP_SUM_F64 || op == OP_RECORD_BATCH)
            {
                // These operations can overwrite registers beyond the single tracked output.
                memset(targets, 0, sizeof(targets));
            }
            else
            {
                targets[use.output] = (CallTarget){ 0 };
            }
            break;
        }
        }
    }
    mem_free(entries);
    return safe;
}

static void plan_stack_frame(const ProgramData *program, Prototype *function, bool analyze_calls)
{
    function->stack_frame_safe = false;
    function->stack_call_capture = 0;
    bool calls = false, creates_closure = false, reads_capture = false, writes_capture = false;
    for (size_t pc = 0; pc < function->length; ++pc)
    {
        Op op = op_of(function->code[pc]);
        if (op == OP_YIELD || op == OP_CALL_LIST || op == OP_CALL_METHOD || op == OP_IMPORT ||
            op == OP_IMPORT_FILE)
        {
            return;
        }
        calls |= op == OP_CALL;
        creates_closure |= op == OP_CLOSURE;
        reads_capture |= op == OP_UP_GET;
        writes_capture |= op == OP_UP_SET;
    }
    if (!calls)
    {
        function->stack_frame_safe = true;
        return;
    }
    bool allow_guard = reads_capture && !writes_capture;
    uint8_t guard = 0;
    if (analyze_calls && (creates_closure || allow_guard) &&
        calls_keep_stack(program, function, allow_guard, &guard))
    {
        function->stack_frame_safe = guard == 0;
        function->stack_call_capture = guard;
    }
}

void bytecode_plan_frames(const ProgramData *program, bool analyze_calls)
{
    bool scalar_calls = false;
    for (size_t i = 0; i < program->count; ++i)
    {
        scalar_calls |= (program->functions[i]->native_flags & NATIVE_SCALAR_LEAF) != 0;
    }
    // Validation restricts OP_CLOSURE to child prototypes, so their proof is complete before a parent uses it.
    for (size_t i = program->count; i > 0; --i)
    {
        Prototype *function = program->functions[i - 1];
        if (function->wide_code)
        {
            continue;
        }
        plan_stack_frame(program, function, analyze_calls);
        if (!scalar_calls || function->stack_call_capture)
        {
            function->native_flags &= ~NATIVE_SCALAR_CALLS;
        }
    }
}

typedef enum
{
    CURSOR_UNRELATED,
    CURSOR_RECORD,
    CURSOR_FIELD
} CursorAlias;

static bool cursor_call(Word word, const uint8_t *aliases)
{
    Op op = op_of(word);
    unsigned base = b_of(word), dest = a_of(word);
    if (op == OP_METHOD)
    {
        return !aliases[dest] && !aliases[c_of(word)];
    }
    // A method call also reads its receiver from the destination register.
    if (op == OP_CALL_METHOD && aliases[dest])
    {
        return false;
    }
    for (unsigned slot = base; slot <= base + c_of(word); ++slot)
    {
        if (aliases[slot])
        {
            return false;
        }
    }
    return true;
}

// The cursor is private to this frame. A callee can reach it only if an operand
// refers to it or the body has already exposed it through a capture or a store.
static bool cursor_body(const Prototype *function,
                        const uint8_t *entries,
                        size_t first,
                        size_t end,
                        unsigned item,
                        uint8_t *aliases,
                        bool *calls)
{
    aliases[item] = CURSOR_RECORD;
    bool used = false, field_escapes = false;
    for (size_t pc = first; pc < end; ++pc)
    {
        Word word = function->code[pc];
        Op op = op_of(word);
        // Call continuations re-enter the same frame. External control-flow edges
        // and explicit yields are outside this straight-line proof.
        if (entries[pc] & NATIVE_BRANCH)
        {
            return false;
        }
        if (op == OP_CALL || op == OP_CALL_METHOD || op == OP_METHOD)
        {
            if (field_escapes || !cursor_call(word, aliases))
            {
                return false;
            }
            *calls = true;
            aliases[a_of(word)] = CURSOR_UNRELATED;
            if (op != OP_CALL)
            {
                // METHOD writes the receiver and CALL_METHOD can copy it to the callee slot.
                aliases[b_of(word)] = CURSOR_UNRELATED;
            }
            continue;
        }

        Registers use = registers(word);
        if (!use.body)
        {
            return false;
        }
        bool copy = op == OP_MOVE || op == OP_READ;
        bool projection = op == OP_GET || op == OP_MEMBER || op == OP_MEMBER_CHAIN || op == OP_MEMBER_TARGET ||
                          op == OP_TARGET_GET;
        bool receiver =
            projection || op == OP_TARGET_SET || op == OP_SET || (op >= OP_RECORD_ADD && op <= OP_RECORD_MUL);
        bool scalar = op >= OP_ADD && op <= OP_SHR;
        for (unsigned i = 0; i < use.count; ++i)
        {
            CursorAlias alias = aliases[use.inputs[i]];
            bool private_use = i == 0 && (copy || receiver);
            if (alias == CURSOR_RECORD)
            {
                if (!private_use)
                {
                    return false;
                }
                used |= receiver;
            }
            field_escapes |= alias == CURSOR_FIELD && !private_use && !scalar;
        }

        CursorAlias base = aliases[b_of(word)];
        CursorAlias result = CURSOR_UNRELATED;
        if (copy)
        {
            result = base;
        }
        else if (op == OP_TARGET_GET || (projection && base != CURSOR_UNRELATED))
        {
            // A nested view has its own header but can expose packed storage.
            // TARGET_GET can also read a pending view outside the register file.
            result = CURSOR_FIELD;
        }
        aliases[use.output] = result;
    }
    return used && (!*calls || !field_escapes);
}

// Follow an alias until it is overwritten or its frame is discarded.
static bool
alias_dead(const Prototype *function, AliasFlow *flow, size_t *remaining, size_t start, unsigned slot)
{
    if (flow->visit == UINT16_MAX)
    {
        return false;
    }
    uint16_t visit = ++flow->visit;
    uint16_t pending[256];
    size_t count = 1;
    pending[0] = (uint16_t)start;
    while (count)
    {
        size_t pc = pending[--count];
        while (pc < function->length && flow->seen[pc] != visit)
        {
            if (!*remaining)
            {
                return false;
            }
            --*remaining;
            flow->seen[pc] = visit;
            Word word = function->code[pc++];
            Op op = op_of(word);
            unsigned a = a_of(word), b = b_of(word), c = c_of(word);
            if (op == OP_RETURN || op == OP_THROW || op == OP_RETHROW || op == OP_RETURN_MODULE)
            {
                if (op != OP_RETURN_MODULE && slot == a)
                {
                    return false;
                }
                break;
            }
            if (op == OP_NEXT || op == OP_NEXT_VALUE)
            {
                if (slot == a)
                {
                    break;
                }
                // The iterator's output registers retain their values on exhaustion.
                bool output = slot == c || (op == OP_NEXT && slot == c + 1);
                if (output && pc < function->length && op_of(function->code[pc]) == OP_JFALSE &&
                    a_of(function->code[pc]) == a)
                {
                    pc = x_of(function->code[pc]);
                }
                continue;
            }
            if (op == OP_JUMP)
            {
                pc = x_of(word);
                continue;
            }
            if (op >= OP_JFALSE && op <= OP_JSET)
            {
                if (slot == a || count == sizeof(pending) / sizeof(*pending))
                {
                    return false;
                }
                pending[count++] = (uint16_t)x_of(word);
                continue;
            }
            if (op == OP_CALL || op == OP_CALL_METHOD)
            {
                if ((slot >= b && slot <= b + c) || (op == OP_CALL_METHOD && slot == a))
                {
                    return false;
                }
                if (slot == a)
                {
                    break;
                }
                continue;
            }
            Registers use = registers(word);
            if (!use.known)
            {
                return false;
            }
            for (unsigned i = 0; i < use.count; ++i)
            {
                if (slot == use.inputs[i])
                {
                    return false;
                }
            }
            if (slot == use.output)
            {
                break;
            }
        }
    }
    return true;
}

static bool
borrow_loop(const Prototype *function, const uint8_t *entries, AliasFlow *flow, size_t start, bool *calls)
{
    size_t end;
    if (!native_iterator_loop(function, start, &end) || end - start > 128 || entries[start + 1] ||
        (entries[end - 1] & NATIVE_BRANCH))
    {
        return false;
    }
    Word head = function->code[start];
    unsigned item = c_of(head) + (op_of(head) == OP_NEXT);
    if (a_of(head) == item || (op_of(head) == OP_NEXT && a_of(head) == c_of(head)))
    {
        return false;
    }
    uint8_t aliases[UINT8_MAX + 1] = { 0 };
    if (!cursor_body(function, entries, start + 2, end - 1, item, aliases, calls))
    {
        return false;
    }
    // The new proof must not exhaust the search budget for existing reuse plans.
    size_t *remaining = *calls ? &flow->cursor_call_remaining : &flow->remaining;
    for (unsigned slot = 0; slot < function->registers; ++slot)
    {
        bool live_view = aliases[slot] == CURSOR_RECORD || (*calls && aliases[slot] == CURSOR_FIELD);
        if (live_view && !alias_dead(function, flow, remaining, start, slot))
        {
            return false;
        }
    }
    return true;
}

// A single scratch record can be reused only after every prior alias is dead.
static bool reusable_result(const Prototype *function, const uint8_t *entries, AliasFlow *flow, size_t start)
{
    bool aliases[UINT8_MAX + 1] = { 0 };
    aliases[a_of(function->code[start])] = true;
    bool field_read = false;
    size_t pc = start + 1;
    for (; pc < function->length && pc - start <= 24; ++pc)
    {
        Word word = function->code[pc];
        Op op = op_of(word);
        Registers use = registers(word);
        if ((entries[pc] & NATIVE_BRANCH) || !use.body)
        {
            break;
        }
        bool copy = op == OP_MOVE || op == OP_READ;
        bool member = op == OP_MEMBER;
        for (unsigned i = 0; i < use.count; ++i)
        {
            if (aliases[use.inputs[i]])
            {
                if (i != 0 || (!copy && !member))
                {
                    return false;
                }
                field_read |= member;
            }
        }
        aliases[use.output] = copy && aliases[b_of(word)];
    }
    if (!field_read)
    {
        return false;
    }
    for (unsigned i = 0; i < function->registers; ++i)
    {
        if (aliases[i] && !alias_dead(function, flow, &flow->remaining, pc, i))
        {
            return false;
        }
    }
    return true;
}

// A leaf can execute speculatively without changing any caller-visible state.
static void plan_scalar_producer(Prototype *function)
{
    function->array_pair_reserve = 0;

    if (function->parameters != function->required || function->parameters > 4 || function->variadic ||
        function->receiver || function->cells)
    {
        return;
    }
    unsigned pair = UINT8_MAX, appended = 0;
    uint8_t reserve = 0;
    bool scalar_only = false;
    for (size_t pc = 0; pc < function->length && pc <= 16; ++pc)
    {
        Word word = function->code[pc];
        switch (op_of(word))
        {
        case OP_ARRAY_RESERVE:
            if (reserve || scalar_only || x_of(word) != 2)
            {
                return;
            }
            pair = a_of(word);
            reserve = (uint8_t)(pc + 1);
            continue;
        case OP_RETURN:
            if (reserve && a_of(word) == pair && appended == 2)
            {
                function->array_pair_reserve = reserve;
            }
            else if (!reserve && function->registers <= 16)
            {
                function->native_flags |= NATIVE_SCALAR_LEAF;
            }
            return;
        case OP_APPEND:
            if (!reserve || a_of(word) != pair || b_of(word) == pair || ++appended > 2)
            {
                return;
            }
            continue;
        case OP_LOAD:
            if (function->constants[x_of(word)].type != ATOM_INT)
            {
                return;
            }
            break;
        case OP_MOD:
            if (reserve)
            {
                return;
            }
            scalar_only = true;
            break;
        case OP_NULL:
        case OP_MOVE:
        case OP_READ:
        case OP_ADD:
        case OP_SUB:
        case OP_MUL:
            break;
        default:
            return;
        }
        Registers use = registers(word);
        if (!reserve && use.output < function->parameters)
        {
            scalar_only = true;
        }
        if (use.output == pair)
        {
            return;
        }
        for (unsigned i = 0; i < use.count; ++i)
        {
            if (use.inputs[i] == pair)
            {
                return;
            }
        }
    }
}

// Track copies and reads at positions 0 and 1 until the result can no longer be observed.
static bool
reusable_array_pair(const Prototype *function, const uint8_t *entries, AliasFlow *flow, size_t start)
{
    bool aliases[UINT8_MAX + 1] = { 0 };
    bool pair_index[UINT8_MAX + 1] = { 0 };
    aliases[a_of(function->code[start])] = true;
    size_t pc = start + 1;
    bool read = false;
    for (; pc < function->length && pc - start <= 24; ++pc)
    {
        Word word = function->code[pc];
        Op op = op_of(word);
        if (entries[pc] & NATIVE_BRANCH)
        {
            break;
        }
        if (op == OP_METHOD)
        {
            unsigned receiver = a_of(word), target = b_of(word), key = c_of(word);
            if (aliases[receiver] || aliases[target] || aliases[key])
            {
                return false;
            }
            // Method resolution reads the receiver and key, and replaces both output registers.
            pair_index[receiver] = pair_index[target] = false;
            continue;
        }
        Registers use = registers(word);
        if (!use.body)
        {
            break;
        }
        bool copy = op == OP_MOVE || op == OP_READ;
        for (unsigned i = 0; i < use.count; ++i)
        {
            if (aliases[use.inputs[i]])
            {
                if (i != 0 || (!copy && (op != OP_GET || !pair_index[c_of(word)])))
                {
                    return false;
                }
                if (!copy)
                {
                    read = true;
                }
            }
        }
        aliases[use.output] = copy && aliases[b_of(word)];
        bool index = copy && pair_index[b_of(word)];
        if (op == OP_LOAD)
        {
            AtomValue key = function->constants[x_of(word)];
            index = key.type == ATOM_INT && (uint64_t)key.as.integer < 2;
        }
        pair_index[use.output] = index;
    }
    if (!read)
    {
        return false;
    }
    for (unsigned i = 0; i < function->registers; ++i)
    {
        if (aliases[i] && !alias_dead(function, flow, &flow->remaining, pc, i))
        {
            return false;
        }
    }
    return true;
}

static bool nonpacked_constructor(Op op)
{
    return op == OP_ARRAY || op == OP_ARRAY_RESERVE || op == OP_RANGE;
}

static void packed_iterator_slots(const Prototype *function, const uint8_t *entries, bool *possible)
{
    // Facts that hold for every write survive branches and calls. Uninitialized registers
    // still use the normal binding check when read.
    bool nonpacked[UINT8_MAX + 1];
    for (unsigned slot = 0; slot < function->registers; ++slot)
    {
        nonpacked[slot] = slot >= function->parameters;
    }
    nonpacked[UINT8_MAX] = false;
    memset(possible, 0, function->iterators * sizeof(*possible));
    for (size_t pc = 0; pc < function->length; ++pc)
    {
        Word word = function->code[pc];
        Op op = op_of(word);
        unsigned a = a_of(word), b = b_of(word), c = c_of(word);
        if (op == OP_NEXT || op == OP_NEXT_VALUE)
        {
            nonpacked[a] = nonpacked[c] = false;
            if (op == OP_NEXT)
            {
                nonpacked[c + 1] = false;
            }
            continue;
        }
        if (op == OP_CALL || op == OP_CALL_METHOD || op == OP_METHOD)
        {
            nonpacked[a] = false;
            if (op != OP_CALL)
            {
                nonpacked[b] = false;
            }
            continue;
        }
        if (op == OP_RETURN || op == OP_RETURN_MODULE || op == OP_THROW || op == OP_RETHROW ||
            (op >= OP_JUMP && op <= OP_JSET))
        {
            continue;
        }
        Registers use = registers(word);
        if (!use.known || op == OP_SUM_F64 || op == OP_RECORD_BATCH)
        {
            // Keep borrowing available when the register effects are not tracked.
            for (unsigned slot = 0; slot < function->iterators; ++slot)
            {
                possible[slot] = true;
            }
            return;
        }
        bool constructed = nonpacked_constructor(op);
        if (op == OP_MOVE && pc && !entries[pc])
        {
            Word prior = function->code[pc - 1];
            constructed = a_of(prior) == b && nonpacked_constructor(op_of(prior));
        }
        nonpacked[use.output] &= constructed;
    }
    // An iterator slot can be reused. Exclude packed borrowing only when every initializer
    // uses a proven non-packed value.
    for (size_t pc = 0; pc < function->length; ++pc)
    {
        Word word = function->code[pc];
        if (op_of(word) != OP_ITER || possible[a_of(word)])
        {
            continue;
        }
        bool safe = nonpacked[b_of(word)];
        if (pc && !entries[pc])
        {
            Word prior = function->code[pc - 1];
            if (a_of(prior) == b_of(word))
            {
                safe |=
                    nonpacked_constructor(op_of(prior)) || (op_of(prior) == OP_READ && nonpacked[b_of(prior)]);
            }
        }
        possible[a_of(word)] = !safe;
    }
}

static bool small_dictionary(const Prototype *function, size_t start)
{
    const Word *code = function->code;
    size_t pc = start + 1, limit = function->length;
    if (limit - pc > 48)
    {
        limit = pc + 48;
    }
    unsigned receiver = a_of(code[start]), entries = 0;
    while (pc < limit && op_of(code[pc]) == OP_LOAD && function->constants[x_of(code[pc])].type == ATOM_STRING)
    {
        unsigned key = a_of(code[pc++]);
        while (pc < limit)
        {
            Word word = code[pc];
            Op op = op_of(word);
            if (op == OP_SET && a_of(word) == receiver && b_of(word) == key)
            {
                break;
            }
            Registers use = registers(word);
            if (!use.body || use.output == key || use.output == receiver)
            {
                return entries != 0;
            }
            ++pc;
        }
        if (pc == limit)
        {
            break;
        }
        ++pc;
        if (++entries > TABLE_EMBEDDED_ENTRIES)
        {
            return false;
        }
    }
    return entries != 0;
}

void bytecode_plan(Prototype *function)
{
    function->native_flags = 0;
    plan_scalar_producer(function);
    bool dictionaries = false, loops = false, catches = false;
    bool calls = false, plain_calls = false, backward_jump = false, reads_member = false, reads_index = false;
    for (size_t pc = 0; pc < function->length; ++pc)
    {
        Op op = op_of(function->code[pc]);
        dictionaries |= op == OP_DICT;
        loops |= op == OP_NEXT || op == OP_NEXT_VALUE;
        catches |= op == OP_TRY;
        plain_calls |= op == OP_CALL;
        calls |= op == OP_CALL || op == OP_CALL_METHOD;
        reads_member |= op == OP_MEMBER;
        reads_index |= op == OP_GET;
        backward_jump |= op >= OP_JUMP && op <= OP_JSET && x_of(function->code[pc]) <= pc;
    }
    // Use the ordinary call path in functions with exception handlers, as for the reuse plans below.
    if (plain_calls && !catches)
    {
        function->native_flags |= NATIVE_SCALAR_CALLS;
    }
    bool record_results = !catches && calls && backward_jump && reads_member;
    bool array_results = !catches && plain_calls && backward_jump && reads_index && !mem_has_heap_limit();
#ifndef ATOM_WITH_FFI
    record_results = false;
#endif
    // An exception handler could observe registers from any instruction in the body.
    loops &= !catches;
    if (!dictionaries && !loops && !record_results && !array_results)
    {
        return;
    }
    uint8_t *plan = mem_atomic(function->length);
    if (!plan)
    {
        return;
    }
    uint8_t *entries = loops || record_results || array_results ? native_entry_points(function) : NULL;
    size_t seen_size = function->length * sizeof(uint16_t);
    AliasFlow flow = { .seen = entries ? mem_atomic(seen_size) : NULL,
                       .remaining = function->length * 8,
                       .cursor_call_remaining = function->length * 8 };
    if (flow.seen)
    {
        memset(flow.seen, 0, seen_size);
    }
    bool packed_iterators[UINT8_MAX + 1];
    if (array_results && loops && flow.seen)
    {
        packed_iterator_slots(function, entries, packed_iterators);
    }
    bool useful = false, borrow = false, borrow_across_calls = false, reuse = false;
    for (size_t pc = 0; pc < function->length; ++pc)
    {
        Op op = op_of(function->code[pc]);
        uint8_t flags = 0;
        bool loop_calls = false;
        if (op == OP_DICT && small_dictionary(function, pc))
        {
            flags = PLAN_SMALL_DICT;
        }
        else if (loops && flow.seen && (flow.remaining || flow.cursor_call_remaining) &&
                 (op == OP_NEXT || op == OP_NEXT_VALUE) &&
                 (!array_results || packed_iterators[b_of(function->code[pc])]) &&
                 borrow_loop(function, entries, &flow, pc, &loop_calls))
        {
            flags = PLAN_BORROW_RECORD;
            borrow |= !loop_calls;
            borrow_across_calls |= loop_calls;
        }
        plan[pc] = flags;
        useful |= flags != 0;
    }
    // Both plans use the same frame slot and may be active only in different functions.
    if (record_results && !borrow && flow.seen)
    {
        for (size_t pc = 0; pc < function->length && flow.remaining; ++pc)
        {
            Op op = op_of(function->code[pc]);
            if ((op == OP_CALL || op == OP_CALL_METHOD) && reusable_result(function, entries, &flow, pc))
            {
                plan[pc] |= PLAN_REUSE_FFI_RECORD;
                reuse = true;
                useful = true;
            }
        }
    }
    bool result_reuse = reuse;
    // The reuse plans share a frame slot. Keep each function on a single storage layout.
    if (array_results && !borrow && !reuse && flow.seen)
    {
        for (size_t pc = 0; pc < function->length && flow.remaining; ++pc)
        {
            if (op_of(function->code[pc]) == OP_CALL && reusable_array_pair(function, entries, &flow, pc))
            {
                plan[pc] |= PLAN_REUSE_ARRAY_PAIR;
                result_reuse = true;
                useful = true;
            }
        }
    }
    // Preserve established result reuse when only call-containing loops could borrow.
    if (borrow_across_calls && result_reuse)
    {
        for (size_t pc = 0; pc < function->length; ++pc)
        {
            plan[pc] &= ~PLAN_BORROW_RECORD;
        }
    }
    mem_free(flow.seen);
    mem_free(entries);
    if (useful)
    {
        function->instruction_plan = plan;
        if (reuse)
        {
            function->native_flags |= NATIVE_REUSE_FFI_RESULTS;
        }
    }
    else
    {
        mem_free(plan);
    }
}
