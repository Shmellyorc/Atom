#ifndef ATOM_COMPILER_H
#define ATOM_COMPILER_H

#include "parser/parser.h"
#include "bytecode/bytecode.h"
#include "vm/vm.h"

typedef struct Scope Scope;
enum
{
    COMPACT_LOCALS = 254
};
typedef struct Binding
{
    Scope *owner;
    const char *name;
    unsigned reg;
    uint32_t cell;
    bool constant;
} Binding;

typedef struct
{
    Binding *binding;
    Capture operand;
} ResolvedCapture;

struct Scope
{
    Scope *parent;
    Binding **locals, **name_index;
    ResolvedCapture *captures;
    uint32_t *capture_index;
    size_t local_count, local_capacity, name_capacity;
    size_t capture_capacity, capture_index_capacity;
    uint32_t parameter_count, capture_count, cell_count;
};

typedef struct
{
    AtomVM *vm;
    ProgramData *program;
    AtomStatus status;
    SourceIssue issue;
} Compiler;

typedef struct Loop Loop;
typedef struct Cleanup Cleanup;
struct Cleanup
{
    Cleanup *parent;
    Node *body;
    Loop *loop;
};

struct Loop
{
    Loop *parent;
    Cleanup *cleanup;
    unsigned start;
    size_t *breaks;
    size_t count, capacity;
};

typedef struct
{
    Compiler *compiler;
    Scope *scope;
    Prototype *proto;
    uint32_t index;
    unsigned next, iterators;
    Loop *loop;
    Cleanup *cleanup;
} Emitter;

void compile_error(Compiler *compiler, Location loc, const char *message);
Binding *resolve_lookup(Scope *scope, const char *name);
Scope *resolve(Compiler *compiler, Scope *parent, Node *parameters, Node *body);
unsigned alloc_regs(Emitter *emitter, unsigned count, Location loc);
static inline Instruction ins_abc(Op op, uint32_t a, uint32_t b, uint32_t c)
{
    return (Instruction){ op, a, b, c };
}
static inline Instruction ins_abx(Op op, uint32_t a, uint32_t x)
{
    return ins_abc(op, a, x, 0);
}
size_t emit_word(Emitter *emitter, Instruction instruction, Location loc);
void patch(Emitter *emitter, size_t instruction, unsigned target);
unsigned literal(Emitter *emitter, AtomValue value, Location loc);
unsigned named_literal(Emitter *emitter, const char *name, Location loc);
void emit_expr(Emitter *emitter, Node *node, unsigned dest);
Op compiler_binary_op(TokenKind token);
void emit_stmts(Emitter *emitter, Node *body);
unsigned local_register(const Emitter *emitter, const Node *node);
void emit_read(Emitter *emitter, Node *node, unsigned dest);
void emit_write(Emitter *emitter, Node *node, unsigned src);
unsigned emit_function(Compiler *compiler,
                       Scope *scope,
                       const char *name,
                       Node *parameters,
                       Node *body,
                       uint32_t parent,
                       Location loc);
AtomStatus compile_source(AtomVM *vm, const AtomSource *source, bool interactive, ProgramData **out);

#endif
