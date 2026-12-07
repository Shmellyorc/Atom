#include "parser.h"
#include <errno.h>
#include <math.h>

static int precedence(TokenKind kind)
{
    switch (kind)
    {
    case T_COALESCE:
        return 1;
    case T_OR:
        return 2;
    case T_AND:
        return 3;
    case T_EQ:
    case T_NE:
        return 4;
    case T_LT:
    case T_LE:
    case T_GT:
    case T_GE:
        return 5;
    case T_BOR:
        return 6;
    case T_BXOR:
        return 7;
    case T_BAND:
        return 8;
    case T_SHL:
    case T_SHR:
        return 9;
    case T_RANGE:
        return 10;
    case T_PLUS:
    case T_MINUS:
        return 11;
    case T_STAR:
    case T_SLASH:
    case T_PERCENT:
        return 12;
    case T_POWER:
        return 14;
    default:
        return 0;
    }
}

static Node *number(Parser *parser, Token token)
{
    Node *result = node(parser, N_VALUE, token.loc);
    if (!result)
    {
        return NULL;
    }
    char *text = mem_text(token.text, token.length);
    if (!text)
    {
        parser->status = ATOM_NO_MEMORY;
        return result;
    }
    char *end;
    errno = 0;
    if (token.kind == T_FLOAT)
    {
        double real = parse_real(text, &end);
        if (!isfinite(real) || *end || end == text)
        {
            parse_error(parser, token.loc, "invalid floating-point literal");
        }
        result->value = atom_float(real);
    }
    else
    {
        bool binary = token.length >= 2 && text[0] == '0' && (text[1] == 'b' || text[1] == 'B');
        bool hex = token.length >= 2 && text[0] == '0' && (text[1] == 'x' || text[1] == 'X');
        const char *digits = text + (binary || hex ? 2 : 0);
        unsigned long long integer = strtoull(digits, &end, binary ? 2 : hex ? 16 : 10);
        if (errno == ERANGE || *end || end == digits || integer > (UINT64_C(1) << 63))
        {
            parse_error(parser, token.loc, "invalid signed integer literal");
        }
        if (integer == (UINT64_C(1) << 63))
        {
            result->flag = true;
            result->value = atom_int(INT64_MIN);
        }
        else
        {
            result->value = atom_int((int64_t)integer);
        }
    }
    return result;
}

static Node *list_item(Parser *parser, bool dictionary)
{
    Token token = current(parser);
    if (take(parser, T_SPREAD))
    {
        Node *spread = node(parser, N_SPREAD, token.loc);
        if (spread)
        {
            spread->left = expression(parser, 1);
        }
        return spread;
    }
    Node *key = NULL;
    if (dictionary && token.kind == T_ID && parser->tokens.items[parser->pos + 1].kind == T_ASSIGN)
    {
        take(parser, T_ID);
        take(parser, T_ASSIGN);
        key = node(parser, N_VALUE, token.loc);
        if (key)
        {
            AtomStatus status = atom_string(token.text, token.length, &key->value);
            if (status != ATOM_OK)
            {
                parser->status = status;
            }
        }
    }
    else if (dictionary && token.kind == T_LB)
    {
        size_t start = parser->pos;
        size_t close = start + 1;
        size_t depth = 1;
        while (close < parser->tokens.count)
        {
            TokenKind kind = parser->tokens.items[close].kind;
            if (kind == T_LB)
            {
                ++depth;
            }
            if (kind == T_RB && --depth == 0)
            {
                break;
            }
            ++close;
        }
        if (close + 1 < parser->tokens.count && parser->tokens.items[close + 1].kind == T_ASSIGN)
        {
            take(parser, T_LB);
            layout(parser);
            key = expression(parser, 1);
            layout(parser);
            expect(parser, T_RB, "expected ']' after key");
            expect(parser, T_ASSIGN, "expected '=' after key");
        }
    }
    if (!key)
    {
        return expression(parser, 1);
    }
    Node *entry = node(parser, N_ENTRY, key->loc);
    if (entry)
    {
        entry->left = key;
        entry->right = expression(parser, 1);
    }
    return entry;
}

static Node *items(Parser *parser, TokenKind end, bool dictionary)
{
    Node *head = NULL;
    Node **next = &head;
    layout(parser);
    while (current(parser).kind != end && parser->status == ATOM_OK)
    {
        *next = list_item(parser, dictionary);
        if (!*next)
        {
            break;
        }
        next = &(*next)->next;
        bool separated = parser->pos && parser->tokens.items[parser->pos - 1].kind == T_DEDENT;
        separated = layout(parser) || separated;
        if (take(parser, T_COMMA))
        {
            layout(parser);
        }
        else if (!separated && current(parser).kind != end)
        {
            parse_error(parser, current(parser).loc, "expected a comma or line break");
        }
    }
    expect(parser, end, end == T_RP ? "expected ')'" : end == T_RB ? "expected ']'" : "expected '}'");
    return head;
}

static Node *prefix(Parser *parser)
{
    Token token = current(parser);
    take(parser, token.kind);
    Node *result;
    switch (token.kind)
    {
    case T_INT:
    case T_FLOAT:
        return number(parser, token);
    case T_QUOTE:
    case T_MULTILINE:
        return text_literal(parser, token);
    case T_NULL:
    case T_TRUE:
    case T_FALSE:
        result = node(parser, N_VALUE, token.loc);
        if (result && token.kind != T_NULL)
        {
            result->value = atom_bool(token.kind == T_TRUE);
        }
        return result;
    case T_ID:
        result = node(parser, N_NAME, token.loc);
        if (result)
        {
            result->name = token_name(parser, token);
        }
        return result;
    case T_LP:
        layout(parser);
        result = expression(parser, 1);
        layout(parser);
        expect(parser, T_RP, "expected ')'");
        return result;
    case T_LB:
    case T_LC:
        result = node(parser, token.kind == T_LB ? N_ARRAY : N_DICT, token.loc);
        if (result)
        {
            result->body = items(parser, token.kind == T_LB ? T_RB : T_RC, token.kind == T_LC);
        }
        return result;
    case T_FUNC:
        return function_expr(parser, token.loc);
    case T_MINUS:
    case T_PLUS:
    case T_BNOT:
    case T_NOT:
        result = node(parser, N_UNARY, token.loc);
        if (result)
        {
            result->op = token.kind;
            result->left = expression(parser, token.kind == T_NOT ? 4 : 13);
            Node *left = result->left;
            if (token.kind == T_MINUS && left && left->kind == N_VALUE && left->flag)
            {
                left->flag = false;
                return left;
            }
        }
        return result;
    default:
        parse_error(parser, token.loc, "expected an expression");
        return NULL;
    }
}

static Node *postfix(Parser *parser, Node *left)
{
    Token token = current(parser);
    Node *result;
    switch (token.kind)
    {
    case T_LP:
        take(parser, T_LP);
        result = node(parser, N_CALL, token.loc);
        if (result)
        {
            result->body = items(parser, T_RP, false);
        }
        break;
    case T_LB:
        take(parser, T_LB);
        result = node(parser, N_INDEX, token.loc);
        layout(parser);
        if (result)
        {
            result->right = expression(parser, 1);
        }
        layout(parser);
        expect(parser, T_RB, "expected ']' after index");
        break;
    default:
    {
        take(parser, token.kind);
        Token member = current(parser);
        if (member.kind != T_ID && !(member.kind >= T_NULL && member.kind <= T_NOT))
        {
            if (parser->issue.report &&
                (member.kind == T_NEWLINE || member.kind == T_EOF || member.kind == T_DEDENT))
            {
                parser->issue.report(parser->issue.context, member.loc, "expected a member name");
                result = node(parser, token.kind == T_DOT ? N_MEMBER : N_OPTIONAL, token.loc);
                if (result)
                {
                    result->left = left;
                }
                return result;
            }
            parse_error(parser, member.loc, "expected a member name");
            return left;
        }
        take(parser, member.kind);
        result = node(parser, token.kind == T_DOT ? N_MEMBER : N_OPTIONAL, token.loc);
        if (!result)
        {
            return NULL;
        }
        result->right = node(parser, N_VALUE, member.loc);
        if (result->right)
        {
            AtomStatus status = atom_string(member.text, member.length, &result->right->value);
            if (status != ATOM_OK)
            {
                parser->status = status;
            }
        }
        break;
    }
    }
    if (result)
    {
        result->left = left;
    }
    return result;
}

static Node *new_binary(Parser *parser, Token token, int precedence)
{
    take(parser, token.kind);
    Node *binary = node(parser, N_BINARY, token.loc);
    if (binary)
    {
        binary->op = token.kind;
        binary->right = expression(parser, precedence + 1);
    }
    return binary;
}

static Node *chain_start(Parser *parser, Node *first, bool right_associative)
{
    Node *chain = node(parser, N_CHAIN, first->loc);
    if (chain)
    {
        chain->left = first->left;
        chain->body = first;
        chain->op = first->op;
        chain->flag = right_associative;
        first->left = NULL;
    }
    return chain;
}

static Node *right_binary(Parser *parser, Node *left, Token token, int precedence)
{
    Node *first = new_binary(parser, token, precedence);
    if (!first)
    {
        return NULL;
    }
    first->left = left;
    Node *tail = first;
    while (parser->status == ATOM_OK && parser->tokens.items[parser->pos - 1].kind != T_DEDENT &&
           current(parser).kind == token.kind)
    {
        Node *term = new_binary(parser, current(parser), precedence);
        if (!term)
        {
            break;
        }
        tail->next = term;
        tail = term;
    }
    return first == tail ? first : chain_start(parser, first, true);
}

Node *expression(Parser *parser, int minimum)
{
    if (parser->status != ATOM_OK)
    {
        return NULL;
    }
    if (parser->depth >= 128)
    {
        parse_error(parser, current(parser).loc, "expression nesting is too deep");
        return NULL;
    }
    ++parser->depth;
    Node *left = prefix(parser);
    unsigned postfix_depth = 0;
    Node *tail = NULL, *chain = NULL;
    while (left && parser->status == ATOM_OK)
    {
        if (parser->pos && parser->tokens.items[parser->pos - 1].kind == T_DEDENT)
        {
            break;
        }
        Token token = current(parser);
        bool post = token.kind == T_LP || token.kind == T_LB || token.kind == T_DOT || token.kind == T_OPTIONAL;
        int prec = precedence(token.kind);
        if (!post && prec < minimum)
        {
            break;
        }
        if (post)
        {
            if (++postfix_depth >= 128)
            {
                parse_error(parser, token.loc, "postfix expression nesting is too deep");
                break;
            }
            left = postfix(parser, left);
            tail = chain = NULL;
        }
        else
        {
            postfix_depth = 0;
            if (token.kind == T_POWER || token.kind == T_COALESCE)
            {
                left = right_binary(parser, left, token, prec);
                tail = chain = NULL;
                continue;
            }
            Node *binary = new_binary(parser, token, prec);
            if (!binary)
            {
                break;
            }
            if (!tail)
            {
                binary->left = left;
                left = binary;
            }
            else
            {
                if (!chain)
                {
                    left = chain = chain_start(parser, tail, false);
                    if (!chain)
                    {
                        break;
                    }
                }
                tail->next = binary;
                chain->op = token.kind;
                chain->loc = token.loc;
            }
            tail = binary;
        }
    }
    --parser->depth;
    return left;
}
