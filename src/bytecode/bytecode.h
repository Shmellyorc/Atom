#ifndef ATOM_BYTECODE_H
#define ATOM_BYTECODE_H

#include "runtime/runtime.h"
#include "atom_native.h"

#define OPERATIONS(X) \
    X(NULL) X(LOAD) X(MOVE) X(READ) X(LOCAL_GET) X(LOCAL_SET) X(UP_GET) X(UP_SET) \
    X(BUILTIN) X(CLOSURE) X(CALL) X(CALL_LIST) X(RETURN) X(RETURN_MODULE) \
    X(JUMP) X(JFALSE) X(JTRUE) X(JNULL) X(JSET) \
    X(ADD) X(SUB) X(MUL) X(DIV) X(MOD) X(POW) X(NEG) X(POS) \
    X(EQ) X(NE) X(LT) X(LE) X(GT) X(GE) X(NOT) \
    X(BAND) X(BOR) X(BXOR) X(BNOT) X(SHL) X(SHR) \
    X(ARRAY) X(DICT) X(TABLE) X(APPEND) X(SPREAD) X(GET) X(SET) X(MEMBER) \
    X(RANGE) X(REST) X(ITER) X(NEXT) X(TEXT) X(JOIN) X(IMPORT) X(IMPORT_FILE) X(EXPORT) \
    X(TRY) X(END_TRY) X(CATCH) X(THROW) X(YIELD) X(SESSION_STORE) X(SESSION_CONST) X(RETHROW) \
    X(MEMBER_CHAIN) X(MEMBER_TARGET) X(TARGET_GET) X(TARGET_SET) X(NEXT_VALUE) \
    X(RECORD_ADD) X(RECORD_SUB) X(RECORD_MUL) X(SUM_F64) X(RECORD_BATCH) \
    X(METHOD) X(CALL_METHOD) X(ARRAY_RESERVE) X(SLOT_GET) X(SLOT_SET)

typedef enum
{
#define OPCODE(name) OP_##name,
    OPERATIONS(OPCODE)
#undef OPCODE
    OP_COUNT
} Op;

typedef uint32_t Word;
enum
{
    RECORD_BATCH_MAX = 4
};
enum
{
    PLAN_BORROW_RECORD = 1,
    PLAN_SMALL_DICT = 2,
    PLAN_REUSE_FFI_RECORD = 8,
    PLAN_REUSE_ARRAY_PAIR = 16,
#ifdef ATOM_TEST_FUSION
    PLAN_TEST_READ_PAIR = 4
#endif
};
enum
{
    NATIVE_REUSE_FFI_RESULTS = 1,
    NATIVE_SCALAR_LEAF = 2,
    NATIVE_SCALAR_CALLS = 4
};
static inline Word abc(Op op, unsigned a, unsigned b, unsigned c)
{
    return (Word)op | ((Word)a << 8) | ((Word)b << 16) | ((Word)c << 24);
}
static inline Word abx(Op op, unsigned a, unsigned x)
{
    return abc(op, a, x & 255, x >> 8);
}
static inline Op op_of(Word w)
{
    return (Op)(w & 255);
}
static inline unsigned a_of(Word w)
{
    return (w >> 8) & 255;
}
static inline unsigned b_of(Word w)
{
    return (w >> 16) & 255;
}
static inline unsigned c_of(Word w)
{
    return w >> 24;
}
static inline unsigned x_of(Word w)
{
    return w >> 16;
}

// Wide ABC and ABx instructions share the same layout. ABx uses b for x and leaves c zero.
typedef struct
{
    uint32_t op, a, b, c;
} Instruction;

static inline bool uses_abx(Op op)
{
    return op == OP_LOAD || op == OP_BUILTIN || op == OP_CLOSURE || op == OP_DICT || op == OP_ARRAY_RESERVE ||
           op == OP_SLOT_GET || op == OP_SLOT_SET || (op >= OP_JUMP && op <= OP_JSET) ||
           (op >= OP_IMPORT && op <= OP_TRY) || op == OP_SESSION_STORE || op == OP_SESSION_CONST ||
           (op >= OP_RECORD_ADD && op <= OP_RECORD_MUL);
}

static inline Instruction unpack_word(Word w)
{
    Op op = op_of(w);
    return uses_abx(op) ? (Instruction){ op, a_of(w), x_of(w), 0 }
                        : (Instruction){ op, a_of(w), b_of(w), c_of(w) };
}
static inline bool native_poll_at(Word word, size_t pc)
{
    Op op = op_of(word);
    return pc % 32 == 0 || ((op >= OP_JUMP && op <= OP_JSET) && x_of(word) <= pc);
}

static inline bool integer_arithmetic(Op op, int64_t a, int64_t b, int64_t *out)
{
    switch (op)
    {
    case OP_ADD:
        return atom_add_i64(a, b, out);
    case OP_SUB:
        return atom_sub_i64(a, b, out);
    case OP_MUL:
        return atom_mul_i64(a, b, out);
    case OP_MOD:
        return atom_mod_i64(a, b, out);
    default:
        return false;
    }
}

typedef struct
{
    uint32_t slot;
    bool parent_cell;
} Capture;

typedef struct
{
    const char *name;
    unsigned slot;
    enum
    {
        DEBUG_REGISTER,
        DEBUG_CELL,
        DEBUG_CAPTURE,
        DEBUG_SLOT
    } kind;
} DebugBinding;

struct Prototype
{
    const char *name;
    uint32_t parent, index;
    uint32_t registers, parameters, required, cells, capture_count, iterators;
    bool variadic, receiver, stack_frame_safe;
    uint8_t stack_call_capture; // One-based capture slot for a guarded recursive call.
    uint8_t native_flags;
    uint8_t array_pair_reserve; // One-based reserve instruction, or zero.
    uint32_t *parameter_cells;
    Word *code;
    Instruction *wide_code;
    const uint8_t *instruction_plan;
    Location *locations;
    size_t length, capacity, location_capacity;
    AtomValue *constants;
    size_t constant_count, constant_capacity;
    Capture *captures;
    uint32_t binding_slots;
    DebugBinding *debug_bindings;
    size_t debug_binding_count;
};

static inline Instruction instruction_at(const Prototype *function, size_t pc)
{
    return function->wide_code ? function->wide_code[pc] : unpack_word(function->code[pc]);
}

static inline bool reuse_ffi_record_at(const Prototype *function, size_t pc)
{
    return (function->native_flags & NATIVE_REUSE_FFI_RESULTS) &&
           (function->instruction_plan[pc] & PLAN_REUSE_FFI_RECORD);
}

static inline bool reuse_array_pair_at(const Prototype *function, size_t pc)
{
    return function->instruction_plan && (function->instruction_plan[pc] & PLAN_REUSE_ARRAY_PAIR);
}

typedef struct
{
    size_t count;
    Location truncated;
    Location supplementary[];
} DebugColumns;

struct ProgramData
{
    const char *filename;
    bool interactive, debug_columns_unavailable;
    Prototype **functions;
    size_t count, capacity;
    const AtomNativeEntry *native_entries;
    const DebugColumns *debug_columns;
};

struct AtomProgram
{
    ProgramData *data;
};

AtomStatus bytecode_validate(AtomVM *vm, const ProgramData *program);
void bytecode_plan(Prototype *function);
void bytecode_plan_frames(const ProgramData *program, bool analyze_calls);
AtomStatus program_handle(AtomVM *vm, ProgramData *data, AtomProgram **result);
AtomStatus bytecode_binary(AtomVM *vm, Op op, AtomValue a, AtomValue b, AtomValue *out);
AtomStatus bytecode_unary(AtomVM *vm, Op op, AtomValue a, AtomValue *out);

#endif
