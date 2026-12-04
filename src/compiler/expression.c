#include "compiler.h"

static Op binary_op(TokenKind token)
{
    switch (token)
    {
    case T_PLUS:
        return OP_ADD;
    case T_MINUS:
        return OP_SUB;
    case T_STAR:
        return OP_MUL;
    case T_SLASH:
        return OP_DIV;
    case T_PERCENT:
        return OP_MOD;
    case T_POWER:
        return OP_POW;
    case T_EQ:
        return OP_EQ;
    case T_NE:
        return OP_NE;
    case T_LT:
        return OP_LT;
    case T_LE:
        return OP_LE;
    case T_GT:
        return OP_GT;
    case T_GE:
        return OP_GE;
    case T_BAND:
        return OP_BAND;
    case T_BOR:
        return OP_BOR;
    case T_BXOR:
        return OP_BXOR;
    case T_SHL:
        return OP_SHL;
    case T_SHR:
        return OP_SHR;
    default:
        return OP_RANGE;
    }
}

static void call(Emitter *e, Node *n, unsigned dest)
{
    bool spread = false;
    unsigned count = 0;
    for (Node *arg = n->body; arg; arg = arg->next)
    {
        spread |= arg->kind == N_SPREAD;
        if (++count == 255)
        {
            compile_error(e->compiler, n->loc, "call has too many argument expressions");
            return;
        }
    }
    unsigned base = alloc_regs(e, spread ? 3 : count + 1, n->loc);
    Node *callee = n->left;
    bool method = !spread && callee->kind == N_MEMBER && callee->left->kind != N_MEMBER;
    if (method)
    {
        emit_expr(e, callee->left, base);
        unsigned mark = e->next;
        unsigned key = alloc_regs(e, 1, callee->loc);
        emit_expr(e, callee->right, key);
        // The result is a scratch register until the call completes. Keep the receiver
        // there while evaluating arguments, which can change the member being called.
        emit_word(e, abc(OP_METHOD, base, dest, key), callee->loc);
        e->next = mark;
    }
    else
    {
        emit_expr(e, callee, base);
    }
    if (!spread)
    {
        unsigned arg_reg = base + 1;
        for (Node *arg = n->body; arg; arg = arg->next)
        {
            emit_expr(e, arg, arg_reg++);
        }
        emit_word(e, abc(method ? OP_CALL_METHOD : OP_CALL, dest, base, count), n->loc);
        return;
    }
    emit_word(e, abc(OP_ARRAY, base + 1, 0, 0), n->loc);
    for (Node *arg = n->body; arg; arg = arg->next)
    {
        bool expand = arg->kind == N_SPREAD;
        emit_expr(e, expand ? arg->left : arg, base + 2);
        emit_word(e, abc(expand ? OP_SPREAD : OP_APPEND, base + 1, base + 2, 0), arg->loc);
    }
    emit_word(e, abc(OP_CALL_LIST, dest, base, base + 1), n->loc);
}

static void collection(Emitter *e, Node *n, unsigned dest)
{
    Op op = n->kind == N_ARRAY ? OP_ARRAY : OP_DICT;
    unsigned capacity = 0;
    if (op == OP_ARRAY)
    {
        for (Node *item = n->body; item && capacity < UINT16_MAX; item = item->next)
        {
            if (item->kind != N_SPREAD)
            {
                ++capacity;
            }
        }
    }
    if (op == OP_DICT)
    {
        for (Node *item = n->body; item; item = item->next)
        {
            if (item->kind != N_ENTRY)
            {
                op = OP_TABLE;
                capacity = 0;
                break;
            }
            if (capacity <= TABLE_EMBEDDED_ENTRIES)
            {
                ++capacity;
            }
        }
        if (capacity > TABLE_EMBEDDED_ENTRIES)
        {
            capacity = 0;
        }
    }
    if (op == OP_ARRAY && capacity)
    {
        op = OP_ARRAY_RESERVE;
    }
    emit_word(e, abx(op, dest, capacity), n->loc);
    if (!n->body)
    {
        return;
    }
    unsigned val = alloc_regs(e, 1, n->loc);
    for (Node *item = n->body; item; item = item->next)
    {
        if (item->kind == N_ENTRY)
        {
            unsigned key = alloc_regs(e, 1, n->loc);
            emit_expr(e, item->left, key);
            emit_expr(e, item->right, val);
            emit_word(e, abc(OP_SET, dest, key, val), item->loc);
            if (e->compiler->status == ATOM_OK)
            {
                --e->next;
            }
        }
        else
        {
            bool spread = item->kind == N_SPREAD;
            emit_expr(e, spread ? item->left : item, val);
            emit_word(e, abc(spread ? OP_SPREAD : OP_APPEND, dest, val, 0), item->loc);
        }
    }
}

static void interpolate(Emitter *e, Node *n, unsigned dest)
{
    unsigned list = alloc_regs(e, 2, n->loc);
    emit_word(e, abc(OP_ARRAY, list, 0, 0), n->loc);
    for (Node *part = n->body; part; part = part->next)
    {
        emit_expr(e, part, list + 1);
        emit_word(e, abc(OP_TEXT, list + 1, list + 1, 0), part->loc);
        emit_word(e, abc(OP_APPEND, list, list + 1, 0), part->loc);
    }
    emit_word(e, abc(OP_JOIN, dest, list, 0), n->loc);
}

static void binary(Emitter *e, Node *n, unsigned dest)
{
    if (n->op == T_AND || n->op == T_OR)
    {
        emit_expr(e, n->left, dest);
        size_t jump = emit_word(e, abx(n->op == T_AND ? OP_JFALSE : OP_JTRUE, dest, 0), n->loc);
        emit_expr(e, n->right, dest);
        patch(e, jump, (unsigned)e->proto->length);
    }
    else if (n->op == T_COALESCE)
    {
        emit_expr(e, n->left, dest);
        size_t rhs = emit_word(e, abx(OP_JNULL, dest, 0), n->loc);
        size_t end = emit_word(e, abx(OP_JUMP, 0, 0), n->loc);
        patch(e, rhs, (unsigned)e->proto->length);
        emit_expr(e, n->right, dest);
        patch(e, end, (unsigned)e->proto->length);
    }
    else
    {
        unsigned right = local_register(e, n->right);
        unsigned left =
            right != UINT8_MAX || n->right->kind == N_VALUE ? local_register(e, n->left) : UINT8_MAX;
        if (left == UINT8_MAX)
        {
            left = dest;
            emit_expr(e, n->left, left);
        }
        if (right == UINT8_MAX)
        {
            right = alloc_regs(e, 1, n->loc);
            emit_expr(e, n->right, right);
        }
        emit_word(e, abc(binary_op(n->op), dest, left, right), n->loc);
    }
}

void emit_expr(Emitter *e, Node *n, unsigned dest)
{
    if (!n || e->compiler->status != ATOM_OK)
    {
        return;
    }
    unsigned mark = e->next;
    switch (n->kind)
    {
    case N_VALUE:
        if (n->value.type == ATOM_NULL)
        {
            emit_word(e, abc(OP_NULL, dest, 0, 0), n->loc);
        }
        else
        {
            emit_word(e, abx(OP_LOAD, dest, literal(e, n->value, n->loc)), n->loc);
        }
        break;
    case N_NAME:
        emit_read(e, n, dest);
        break;
    case N_UNARY:
    {
        emit_expr(e, n->left, dest);
        Op op = n->op == T_NOT ? OP_NOT : n->op == T_BNOT ? OP_BNOT : n->op == T_PLUS ? OP_POS : OP_NEG;
        emit_word(e, abc(op, dest, dest, 0), n->loc);
        break;
    }
    case N_BINARY:
        binary(e, n, dest);
        break;
    case N_CALL:
        call(e, n, dest);
        break;
    case N_MEMBER:
        if (n->left->kind == N_MEMBER)
        {
            Node *inner = n->left;
            emit_expr(e, inner->left, dest);
            unsigned keys = alloc_regs(e, 2, n->loc);
            emit_expr(e, inner->right, keys);
            emit_expr(e, n->right, keys + 1);
            emit_word(e, abc(OP_MEMBER_CHAIN, dest, dest, keys), n->loc);
            break;
        }
        /* fall through */
    case N_INDEX:
    case N_OPTIONAL:
    {
        emit_expr(e, n->left, dest);
        size_t skip = 0;
        if (n->kind == N_OPTIONAL)
        {
            skip = emit_word(e, abx(OP_JNULL, dest, 0), n->loc);
        }
        unsigned key = alloc_regs(e, 1, n->loc);
        emit_expr(e, n->right, key);
        emit_word(e, abc(n->kind == N_INDEX ? OP_GET : OP_MEMBER, dest, dest, key), n->loc);
        if (n->kind == N_OPTIONAL)
        {
            patch(e, skip, (unsigned)e->proto->length);
        }
        break;
    }
    case N_ARRAY:
    case N_DICT:
        collection(e, n, dest);
        break;
    case N_FUNCTION:
    {
        unsigned fn = emit_function(e->compiler, n->scope, n->name, n->left, n->body, e->index, n->loc);
        emit_word(e, abx(OP_CLOSURE, dest, fn), n->loc);
        break;
    }
    case N_INTERPOLATE:
        interpolate(e, n, dest);
        break;
    default:
        compile_error(e->compiler, n->loc, "expected a value expression");
        break;
    }
    e->next = mark;
}
