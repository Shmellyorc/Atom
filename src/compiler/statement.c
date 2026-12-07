#include "compiler.h"

static void statement(Emitter *e, Node *n);

static Op compound_op(TokenKind op)
{
    switch (op)
    {
    case T_ADD_ASSIGN:
        return OP_ADD;
    case T_SUB_ASSIGN:
        return OP_SUB;
    case T_MUL_ASSIGN:
        return OP_MUL;
    case T_DIV_ASSIGN:
        return OP_DIV;
    default:
        return OP_MOD;
    }
}

static void destructure(Emitter *e, Node *target, unsigned src)
{
    unsigned part = alloc_regs(e, 2, target->loc);
    size_t index = 0;
    for (Node *n = target->body; n && e->compiler->status == ATOM_OK; n = n->next, ++index)
    {
        if (n->kind == N_SPREAD)
        {
            if (index > UINT32_MAX)
            {
                compile_error(e->compiler, n->loc, "rest offset exceeds the bytecode representation");
                break;
            }
            emit_word(e, ins_abc(OP_REST, part, src, (uint32_t)index), n->loc);
            emit_write(e, n->left, part);
        }
        else
        {
            unsigned key = target->kind == N_DICT ? named_literal(e, n->name, n->loc)
                                                  : literal(e, atom_int((int64_t)index), n->loc);
            emit_word(e, ins_abx(OP_LOAD, part + 1, key), n->loc);
            emit_word(e, ins_abc(OP_GET, part, src, part + 1), n->loc);
            emit_write(e, n, part);
        }
    }
}

static Node *record_root(Node *path)
{
    if (path->kind != N_MEMBER || path->left->kind != N_MEMBER)
    {
        return NULL;
    }
    Node *base = path->left->left;
    return base->kind == N_NAME ? base : NULL;
}

static Op record_operation(Node *n, Node **subject)
{
    if (n->kind != N_ASSIGN)
    {
        return OP_NULL;
    }
    Op op = n->op == T_ADD_ASSIGN   ? OP_RECORD_ADD
            : n->op == T_SUB_ASSIGN ? OP_RECORD_SUB
            : n->op == T_MUL_ASSIGN ? OP_RECORD_MUL
                                    : OP_NULL;
    if (op == OP_NULL)
    {
        return OP_NULL;
    }
    Node *left = record_root(n->left), *right = record_root(n->right);
    if (!left || !right || left->binding != right->binding || strcmp(left->name, right->name))
    {
        return OP_NULL;
    }
    *subject = left;
    return op;
}

static bool record_update(Emitter *e, Node *n)
{
    Node *left;
    Op op = record_operation(n, &left);
    if (op == OP_NULL)
    {
        return false;
    }
    unsigned receiver = local_register(e, left);
    if (receiver == UINT32_MAX)
    {
        receiver = alloc_regs(e, 1, n->loc);
        emit_expr(e, left, receiver);
    }
    Node *keys[] = { n->left->left->right, n->left->right, n->right->left->right, n->right->right };
    unsigned first = literal(e, keys[0]->value, keys[0]->loc);
    for (size_t i = 1; i < sizeof(keys) / sizeof(*keys); ++i)
    {
        literal(e, keys[i]->value, keys[i]->loc);
    }
    emit_word(e, ins_abx(op, receiver, first), n->loc);
    return true;
}

static void assignment(Emitter *e, Node *n)
{
    if (record_update(e, n))
    {
        return;
    }
    Node *target = n->left;
    bool compound = n->kind == N_ASSIGN && n->op != T_ASSIGN;
    if (compound)
    {
        unsigned local = local_register(e, target), rhs = local_register(e, n->right);
        if (local != UINT32_MAX && (rhs != UINT32_MAX || n->right->kind == N_VALUE))
        {
            if (rhs == UINT32_MAX)
            {
                rhs = alloc_regs(e, 1, n->loc);
                emit_expr(e, n->right, rhs);
            }
            emit_word(e, ins_abc(compound_op(n->op), local, local, rhs), n->loc);
            return;
        }
    }
    unsigned val = alloc_regs(e, 1, n->loc);
    if (target->kind == N_NAME)
    {
        if (compound)
        {
            unsigned rhs = alloc_regs(e, 1, n->loc);
            emit_read(e, target, val);
            emit_expr(e, n->right, rhs);
            emit_word(e, ins_abc(compound_op(n->op), val, val, rhs), n->loc);
        }
        else
        {
            emit_expr(e, n->right, val);
        }
        emit_write(e, target, val);
    }
    else if (target->kind == N_ARRAY || target->kind == N_DICT)
    {
        emit_expr(e, n->right, val);
        destructure(e, target, val);
    }
    else
    {
        unsigned obj = alloc_regs(e, 2, target->loc);
        unsigned key = obj + 1;
        bool member_ref = target->kind == N_MEMBER && target->left->kind == N_MEMBER;
        if (member_ref)
        {
            Node *inner = target->left;
            emit_expr(e, inner->left, obj);
            emit_expr(e, inner->right, key);
            emit_word(e, ins_abc(OP_MEMBER_TARGET, obj, obj, key), inner->loc);
        }
        else
        {
            emit_expr(e, target->left, obj);
        }
        emit_expr(e, target->right, key);
        if (compound)
        {
            unsigned rhs = alloc_regs(e, 1, n->loc);
            emit_word(e, ins_abc(member_ref ? OP_TARGET_GET : OP_GET, val, obj, key), target->loc);
            emit_expr(e, n->right, rhs);
            emit_word(e, ins_abc(compound_op(n->op), val, val, rhs), n->loc);
        }
        else
        {
            emit_expr(e, n->right, val);
        }
        emit_word(e, ins_abc(member_ref ? OP_TARGET_SET : OP_SET, obj, key, val), n->loc);
    }
}

static void unwind(Emitter *e, Cleanup *until, Location loc)
{
    Cleanup *saved = e->cleanup;
    Loop *loop = e->loop;
    while (e->cleanup != until && e->compiler->status == ATOM_OK)
    {
        Cleanup *entry = e->cleanup;
        e->cleanup = entry->parent;
        emit_word(e, ins_abc(OP_END_TRY, 0, 0, 0), loc);
        e->loop = entry->loop;
        emit_stmts(e, entry->body);
    }
    e->cleanup = saved;
    e->loop = loop;
}

static void try_statement(Emitter *e, Node *n)
{
    size_t outer = 0;
    Cleanup finally = { .parent = e->cleanup, .body = n->extra, .loop = e->loop };
    if (n->extra)
    {
        outer = emit_word(e, ins_abx(OP_TRY, 1, 0), n->loc);
        e->cleanup = &finally;
    }
    if (n->right)
    {
        size_t caught = emit_word(e, ins_abx(OP_TRY, 0, 0), n->loc);
        Cleanup entry = { .parent = e->cleanup, .loop = e->loop };
        e->cleanup = &entry;
        emit_stmts(e, n->body);
        e->cleanup = entry.parent;
        emit_word(e, ins_abc(OP_END_TRY, 0, 0, 0), n->loc);
        size_t end = emit_word(e, ins_abx(OP_JUMP, 0, 0), n->loc);
        patch(e, caught, (unsigned)e->proto->length);
        unsigned val = alloc_regs(e, 1, n->loc);
        emit_word(e, ins_abc(OP_CATCH, val, 0, 0), n->loc);
        emit_write(e, n->left, val);
        if (e->compiler->status == ATOM_OK)
        {
            --e->next;
        }
        emit_stmts(e, n->right);
        patch(e, end, (unsigned)e->proto->length);
    }
    else
    {
        emit_stmts(e, n->body);
    }
    if (n->extra)
    {
        e->cleanup = finally.parent;
        emit_word(e, ins_abc(OP_END_TRY, 0, 0, 0), n->loc);
        emit_stmts(e, n->extra);
        size_t end = emit_word(e, ins_abx(OP_JUMP, 0, 0), n->loc);
        patch(e, outer, (unsigned)e->proto->length);
        unsigned val = alloc_regs(e, 1, n->loc);
        emit_word(e, ins_abc(OP_CATCH, val, 0, 0), n->loc);
        emit_stmts(e, n->extra);
        emit_word(e, ins_abc(OP_RETHROW, val, 0, 0), n->loc);
        patch(e, end, (unsigned)e->proto->length);
    }
}

static void loop_fast_path(Emitter *e, Node *n, unsigned iterator, unsigned item)
{
    Node *body = n->body;
    if (item == UINT32_MAX || !body || e->compiler->vm->debug_step)
    {
        return;
    }
    if (!body->next && body->kind == N_ASSIGN && body->op == T_ADD_ASSIGN &&
        local_register(e, body->right) == item)
    {
        unsigned sum = local_register(e, body->left);
        if (sum != UINT32_MAX && sum != item)
        {
            emit_word(e, ins_abc(OP_SUM_F64, sum, iterator, item), n->loc);
        }
        return;
    }
    unsigned count = 0;
    for (Node *statement = body; statement; statement = statement->next)
    {
        Node *subject;
        if (++count > RECORD_BATCH_MAX || record_operation(statement, &subject) == OP_NULL ||
            local_register(e, subject) != item)
        {
            return;
        }
    }
    emit_word(e, ins_abc(OP_RECORD_BATCH, iterator, item, count), n->loc);
}

static void loop(Emitter *e, Node *n)
{
    unsigned cond = alloc_regs(e, 1, n->loc);
    unsigned iter = 0, pair = 0, item = UINT32_MAX;
    if (n->kind == N_FOR)
    {
        if (e->iterators == UINT32_MAX)
        {
            compile_error(e->compiler, n->loc, "iterator nesting is too deep");
            return;
        }
        iter = e->iterators++;
        if (e->proto->iterators < e->iterators)
        {
            e->proto->iterators = e->iterators;
        }
        if (!n->extra)
        {
            item = local_register(e, n->left);
        }
        pair = item != UINT32_MAX ? item : alloc_regs(e, n->extra ? 2 : 1, n->loc);
        emit_expr(e, n->right, cond);
        emit_word(e, ins_abc(OP_ITER, iter, cond, 0), n->loc);
        loop_fast_path(e, n, iter, item);
    }
    Loop loop = { .parent = e->loop, .cleanup = e->cleanup, .start = (unsigned)e->proto->length };
    e->loop = &loop;
    if (n->kind == N_FOR)
    {
        emit_word(e, ins_abc(n->extra ? OP_NEXT : OP_NEXT_VALUE, cond, iter, pair), n->loc);
    }
    else
    {
        emit_expr(e, n->left, cond);
    }
    size_t done = emit_word(e, ins_abx(OP_JFALSE, cond, 0), n->loc);
    if (n->kind == N_FOR)
    {
        if (item == UINT32_MAX)
        {
            emit_write(e, n->left, pair);
        }
        if (n->extra)
        {
            emit_write(e, n->extra, pair + 1);
        }
    }
    emit_stmts(e, n->body);
    emit_word(e, ins_abx(OP_JUMP, 0, loop.start), n->loc);
    patch(e, done, (unsigned)e->proto->length);
    for (size_t i = 0; i < loop.count; ++i)
    {
        patch(e, loop.breaks[i], (unsigned)e->proto->length);
    }
    e->loop = loop.parent;
    if (n->kind == N_FOR)
    {
        --e->iterators;
    }
}

static void statement(Emitter *e, Node *n)
{
    unsigned mark = e->next;
    switch (n->kind)
    {
    case N_ASSIGN:
    case N_CONST:
    case N_BIND_FUNCTION:
        assignment(e, n);
        break;
    case N_EXPR:
        emit_expr(e, n->left, alloc_regs(e, 1, n->loc));
        break;
    case N_PASS:
        break;
    case N_IF:
    {
        unsigned cond = alloc_regs(e, 1, n->loc);
        emit_expr(e, n->left, cond);
        size_t other = emit_word(e, ins_abx(OP_JFALSE, cond, 0), n->loc);
        e->next = mark;
        emit_stmts(e, n->body);
        if (n->extra)
        {
            size_t end = emit_word(e, ins_abx(OP_JUMP, 0, 0), n->loc);
            patch(e, other, (unsigned)e->proto->length);
            emit_stmts(e, n->extra);
            patch(e, end, (unsigned)e->proto->length);
        }
        else
        {
            patch(e, other, (unsigned)e->proto->length);
        }
        break;
    }
    case N_FOR:
    case N_WHILE:
        loop(e, n);
        break;
    case N_BREAK:
    case N_CONTINUE:
        if (!e->loop)
        {
            compile_error(e->compiler, n->loc, "loop control must appear inside a loop");
        }
        else
        {
            unwind(e, e->loop->cleanup, n->loc);
            if (n->kind == N_CONTINUE)
            {
                emit_word(e, ins_abx(OP_JUMP, 0, e->loop->start), n->loc);
            }
            else
            {
                Loop *loop = e->loop;
                if (!mem_grow(
                        (void **)&loop->breaks, &loop->capacity, loop->count + 1, sizeof(*loop->breaks), true))
                {
                    e->compiler->status = ATOM_NO_MEMORY;
                }
                else
                {
                    loop->breaks[loop->count++] = emit_word(e, ins_abx(OP_JUMP, 0, 0), n->loc);
                }
            }
        }
        break;
    case N_RETURN:
    case N_THROW:
    case N_YIELD:
    {
        if (n->kind == N_YIELD && !e->index)
        {
            compile_error(e->compiler, n->loc, "yield requires a function body");
            break;
        }
        unsigned val = alloc_regs(e, 1, n->loc);
        if (n->left)
        {
            emit_expr(e, n->left, val);
        }
        else
        {
            emit_word(e, ins_abc(OP_NULL, val, 0, 0), n->loc);
        }
        if (n->kind == N_RETURN)
        {
            unwind(e, NULL, n->loc);
        }
        emit_word(e,
                  ins_abc(n->kind == N_RETURN  ? OP_RETURN
                          : n->kind == N_YIELD ? OP_YIELD
                                               : OP_THROW,
                          val,
                          0,
                          0),
                  n->loc);
        break;
    }
    case N_TRY:
        try_statement(e, n);
        break;
    case N_USE:
    {
        unsigned val = alloc_regs(e, 1, n->loc);
        emit_word(e, ins_abx(n->flag ? OP_IMPORT_FILE : OP_IMPORT, val, literal(e, n->value, n->loc)), n->loc);
        emit_write(e, n, val);
        break;
    }
    case N_EXPORT:
    {
        statement(e, n->left);
        Node *binding = n->left->left;
        unsigned val = alloc_regs(e, 1, n->loc);
        emit_read(e, binding, val);
        emit_word(e, ins_abx(OP_EXPORT, val, named_literal(e, binding->name, n->loc)), n->loc);
        break;
    }
    default:
        compile_error(e->compiler, n->loc, "expected a statement");
        break;
    }
    e->next = mark;
}

void emit_stmts(Emitter *e, Node *body)
{
    for (Node *n = body; n && e->compiler->status == ATOM_OK; n = n->next)
    {
        statement(e, n);
    }
}
