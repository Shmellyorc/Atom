#include "parser.h"
#include "vm/vm.h"

bool take(Parser *parser, TokenKind kind)
{
    if (current(parser).kind != kind)
    {
        return false;
    }
    if (kind != T_EOF)
    {
        ++parser->pos;
    }
    return true;
}

Token expect(Parser *parser, TokenKind kind, const char *message)
{
    Token token = current(parser);
    if (!take(parser, kind))
    {
        parse_error(parser, token.loc, message);
    }
    return token;
}

void parse_error(Parser *parser, Location loc, const char *message)
{
    if (parser->status != ATOM_OK)
    {
        return;
    }
    if (parser->issue.report)
    {
        parser->issue.report(parser->issue.context, loc, message);
        parser->status = ATOM_SYNTAX_ERROR;
    }
    else
    {
        parser->status = vm_fail(parser->vm, ATOM_SYNTAX_ERROR, parser->filename, loc, "%s", message);
    }
}

Node *node(Parser *parser, NodeKind kind, Location loc)
{
    Node *result = mem_alloc(sizeof(*result));
    if (!result)
    {
        parser->status = ATOM_NO_MEMORY;
        return NULL;
    }
    result->kind = kind;
    result->loc = loc;
    return result;
}

const char *token_name(Parser *parser, Token token)
{
    char *name = mem_text(token.text, token.length);
    if (!name)
    {
        parser->status = ATOM_NO_MEMORY;
    }
    return name;
}

bool layout(Parser *parser)
{
    bool found = false;
    for (;;)
    {
        Token token = current(parser);
        if (take(parser, T_INDENT))
        {
            parser->tokens.items[token.length].kind = T_NEWLINE;
        }
        else if (!take(parser, T_NEWLINE) && !take(parser, T_DEDENT))
        {
            break;
        }
        found = true;
    }
    return found;
}

static Node *statement(Parser *parser);

static Node *statements(Parser *parser)
{
    Node *head = NULL;
    Node **next = &head;
    while (parser->status == ATOM_OK)
    {
        if (take(parser, T_NEWLINE))
        {
            continue;
        }
        Token token = current(parser);
        if (token.kind == T_EOF || token.kind == T_DEDENT)
        {
            break;
        }
        size_t start = parser->pos;
        Node *item = statement(parser);
        if (parser->status == ATOM_OK && !take(parser, T_NEWLINE) && current(parser).kind != T_EOF &&
            current(parser).kind != T_DEDENT &&
            !(parser->pos && parser->tokens.items[parser->pos - 1].kind == T_DEDENT))
        {
            parse_error(parser, current(parser).loc, "expected end of statement");
        }
        if (parser->status == ATOM_OK && item)
        {
            *next = item;
            next = &item->next;
        }
        else if (parser->issue.report && parser->status == ATOM_SYNTAX_ERROR)
        {
            // Recover at the first physical statement boundary, even if an open
            // delimiter made the parser consume part of the following statement.
            parser->pos = start;
            while (current(parser).kind != T_EOF && current(parser).kind != T_DEDENT &&
                   !take(parser, T_NEWLINE))
            {
                ++parser->pos;
            }
            if (current(parser).kind == T_INDENT)
            {
                parser->pos = current(parser).length + 1;
            }
            parser->status = ATOM_OK;
        }
        else
        {
            break;
        }
    }
    return head;
}

Node *suite(Parser *parser)
{
    expect(parser, T_COLON, "expected ':' before the block");
    expect(parser, T_NEWLINE, "expected a line break before the block");
    Token opening = expect(parser, T_INDENT, "expected an indented block");
    Node *body = statements(parser);
    if (!body && !(parser->issue.report && opening.kind == T_INDENT && current(parser).kind == T_DEDENT))
    {
        parse_error(parser, current(parser).loc, "expected a statement");
    }
    expect(parser, T_DEDENT, "expected end of block");
    return body;
}

static Node *conditional(Parser *parser, Token token)
{
    Node *head = node(parser, N_IF, token.loc);
    if (!head)
    {
        return NULL;
    }
    head->left = expression(parser, 1);
    head->body = suite(parser);
    if (current(parser).kind == T_ELIF)
    {
        Token next = current(parser);
        take(parser, T_ELIF);
        if (parser->depth >= 128)
        {
            parse_error(parser, next.loc, "conditional nesting is too deep");
        }
        else
        {
            ++parser->depth;
            head->extra = conditional(parser, next);
            --parser->depth;
        }
    }
    else if (take(parser, T_ELSE))
    {
        head->extra = suite(parser);
    }
    return head;
}

static Node *binding(Parser *parser)
{
    Token token = expect(parser, T_ID, "expected a binding name");
    Node *name = node(parser, N_NAME, token.loc);
    if (name)
    {
        name->name = token_name(parser, token);
    }
    return name;
}

Node *function_expr(Parser *parser, Location loc)
{
    Node *function = node(parser, N_FUNCTION, loc);
    if (!function)
    {
        return NULL;
    }
    expect(parser, T_LP, "expected '(' after 'func'");
    layout(parser);
    Node **next = &function->left;
    bool optional = false;
    while (current(parser).kind != T_RP && parser->status == ATOM_OK)
    {
        bool variadic = take(parser, T_SPREAD);
        Node *param = binding(parser);
        if (!param)
        {
            return function;
        }
        *next = param;
        next = &param->next;
        param->flag = variadic;
        if (!variadic && take(parser, T_ASSIGN))
        {
            optional = true;
            param->right = expression(parser, 1);
        }
        else if (!variadic && optional)
        {
            parse_error(parser, param->loc, "required parameters precede default parameters");
        }
        layout(parser);
        bool comma = take(parser, T_COMMA);
        layout(parser);
        if (variadic && current(parser).kind != T_RP)
        {
            parse_error(parser, param->loc, "variadic parameter must be last");
        }
        if (!comma)
        {
            break;
        }
    }
    expect(parser, T_RP, "expected ')' after parameters");
    function->body = suite(parser);
    function->end = parser->tokens.items[parser->pos ? parser->pos - 1 : 0].loc;
    return function;
}

static Node *import_stmt(Parser *parser, Location loc)
{
    Node *result = node(parser, N_USE, loc);
    if (!result)
    {
        return NULL;
    }
    Token module = current(parser);
    result->name_loc = module.loc;
    if (take(parser, T_ID))
    {
        result->name = token_name(parser, module);
        AtomStatus status = atom_string(module.text, module.length, &result->value);
        if (status != ATOM_OK)
        {
            parser->status = status;
        }
    }
    else if (take(parser, T_QUOTE))
    {
        result->flag = true;
        Node *path = text_literal(parser, module);
        if (path && path->kind == N_VALUE && path->value.type == ATOM_STRING)
        {
            result->value = path->value;
        }
        else
        {
            parse_error(parser, module.loc, "expected a literal module path");
        }
    }
    else
    {
        parse_error(parser, module.loc, "expected a module name or path");
    }
    if (take(parser, T_AS))
    {
        Token alias = expect(parser, T_ID, "expected an alias");
        result->name = token_name(parser, alias);
        result->name_loc = alias.loc;
    }
    else if (result->flag)
    {
        parse_error(parser, module.loc, "file imports require an alias");
    }
    return result;
}

static Node *assignment(Parser *parser, Location loc)
{
    Node *target = expression(parser, 1);
    if (!target || parser->status != ATOM_OK)
    {
        return target;
    }
    if (take(parser, T_COMMA))
    {
        Node *list = node(parser, N_ARRAY, loc);
        if (!list)
        {
            return NULL;
        }
        list->body = target;
        Node **next = &target->next;
        do
        {
            bool rest = take(parser, T_SPREAD);
            Node *item = expression(parser, 1);
            if (!item)
            {
                return list;
            }
            if (rest)
            {
                Node *spread = node(parser, N_SPREAD, item->loc);
                if (!spread)
                {
                    return list;
                }
                spread->left = item;
                item = spread;
            }
            *next = item;
            next = &item->next;
            if (rest && current(parser).kind == T_COMMA)
            {
                parse_error(parser, item->loc, "rest binding must be last");
            }
        } while (take(parser, T_COMMA) && parser->status == ATOM_OK);
        target = list;
    }
    TokenKind op = current(parser).kind;
    bool assign = op >= T_ASSIGN && op <= T_MOD_ASSIGN;
    Node *result = node(parser, assign ? N_ASSIGN : N_EXPR, loc);
    if (!result)
    {
        return NULL;
    }
    result->left = target;
    if (assign)
    {
        take(parser, op);
        result->op = op;
        result->right = expression(parser, 1);
    }
    return result;
}

static Node *statement_inner(Parser *parser)
{
    Token token = current(parser);
    Node *result;
    switch (token.kind)
    {
    case T_IF:
        take(parser, T_IF);
        return conditional(parser, token);
    case T_WHILE:
        take(parser, T_WHILE);
        result = node(parser, N_WHILE, token.loc);
        if (!result)
        {
            return NULL;
        }
        result->left = expression(parser, 1);
        result->body = suite(parser);
        return result;
    case T_FOR:
        take(parser, T_FOR);
        result = node(parser, N_FOR, token.loc);
        if (!result)
        {
            return NULL;
        }
        result->left = binding(parser);
        if (take(parser, T_COMMA))
        {
            result->extra = binding(parser);
        }
        expect(parser, T_IN, "expected 'in' after loop bindings");
        result->right = expression(parser, 1);
        result->body = suite(parser);
        return result;
    case T_FUNC:
        if (parser->tokens.items[parser->pos + 1].kind != T_ID)
        {
            return assignment(parser, token.loc);
        }
        take(parser, T_FUNC);
        result = node(parser, N_BIND_FUNCTION, token.loc);
        if (!result)
        {
            return NULL;
        }
        result->left = binding(parser);
        result->right = function_expr(parser, token.loc);
        if (result->left && result->right)
        {
            result->right->name = result->left->name;
        }
        return result;
    case T_CONST:
        take(parser, T_CONST);
        result = node(parser, N_CONST, token.loc);
        if (!result)
        {
            return NULL;
        }
        result->left = binding(parser);
        expect(parser, T_ASSIGN, "expected '=' after the constant name");
        result->right = expression(parser, 1);
        return result;
    case T_RETURN:
    case T_THROW:
    case T_YIELD:
        take(parser, token.kind);
        result = node(parser,
                      token.kind == T_RETURN  ? N_RETURN
                      : token.kind == T_YIELD ? N_YIELD
                                              : N_THROW,
                      token.loc);
        if (result && (token.kind == T_THROW || current(parser).kind != T_NEWLINE))
        {
            result->left = expression(parser, 1);
        }
        return result;
    case T_PASS:
    case T_BREAK:
    case T_CONTINUE:
        take(parser, token.kind);
        return node(parser,
                    token.kind == T_PASS    ? N_PASS
                    : token.kind == T_BREAK ? N_BREAK
                                            : N_CONTINUE,
                    token.loc);
    case T_USE:
        take(parser, T_USE);
        return import_stmt(parser, token.loc);
    case T_EXPORT:
        take(parser, T_EXPORT);
        result = node(parser, N_EXPORT, token.loc);
        if (!result)
        {
            return NULL;
        }
        if (current(parser).kind != T_FUNC && current(parser).kind != T_CONST && current(parser).kind != T_ID)
        {
            parse_error(parser, token.loc, "expected a binding after 'export'");
        }
        if (parser->status == ATOM_OK)
        {
            result->left = statement(parser);
        }
        return result;
    case T_TRY:
        take(parser, T_TRY);
        result = node(parser, N_TRY, token.loc);
        if (!result)
        {
            return NULL;
        }
        result->body = suite(parser);
        if (take(parser, T_CATCH))
        {
            result->left = binding(parser);
            result->right = suite(parser);
        }
        if (take(parser, T_FINALLY))
        {
            result->extra = suite(parser);
        }
        if (!result->left && !result->extra)
        {
            parse_error(parser, token.loc, "try requires catch or finally");
        }
        return result;
    default:
        return assignment(parser, token.loc);
    }
}

static Node *statement(Parser *parser)
{
    if (parser->depth >= 128)
    {
        parse_error(parser, current(parser).loc, "statement nesting is too deep");
        return NULL;
    }
    ++parser->depth;
    Node *result = statement_inner(parser);
    --parser->depth;
    return result;
}

AtomStatus parse_editor(AtomVM *vm, const AtomSource *source, Tokens *tokens, Node **out, SourceIssue issue)
{
    Parser parser = { .vm = vm, .filename = source->filename, .issue = issue };
    AtomStatus status = lex_editor(vm, source, (Location){ 1, 1 }, true, &parser.tokens, issue);
    if (status != ATOM_OK)
    {
        return status;
    }
    if (tokens)
    {
        *tokens = parser.tokens;
        // Keep original layout links for editor features. The parser rewrites
        // collection dedents as line breaks as it consumes them.
        parser.tokens = (Tokens){ 0 };
        size_t *indexes = mem_atomic(tokens->count * sizeof(*indexes));
        if (!indexes ||
            !mem_grow(
                (void **)&parser.tokens.items, &parser.tokens.capacity, tokens->count, sizeof(Token), false))
        {
            return ATOM_NO_MEMORY;
        }
        for (size_t i = 0; i < tokens->count; ++i)
        {
            indexes[i] = parser.tokens.count;
            if (tokens->items[i].kind != T_COMMENT)
            {
                parser.tokens.items[parser.tokens.count++] = tokens->items[i];
            }
        }
        for (size_t i = 0; i < parser.tokens.count; ++i)
        {
            if (parser.tokens.items[i].kind == T_INDENT)
            {
                parser.tokens.items[i].length = indexes[parser.tokens.items[i].length];
            }
        }
    }
    Node **next = out;
    do
    {
        *next = statements(&parser);
        while (*next)
        {
            next = &(*next)->next;
        }
        expect(&parser, T_EOF, "unexpected indentation");
        if (!issue.report || parser.status != ATOM_SYNTAX_ERROR)
        {
            break;
        }
        if (current(&parser).kind == T_INDENT)
        {
            parser.pos = current(&parser).length + 1;
        }
        else if (!take(&parser, T_DEDENT))
        {
            break;
        }
        parser.status = ATOM_OK;
    } while (current(&parser).kind != T_EOF);
    return parser.status;
}

AtomStatus parse(AtomVM *vm, const AtomSource *source, Node **out)
{
    return parse_editor(vm, source, NULL, out, (SourceIssue){ 0 });
}
