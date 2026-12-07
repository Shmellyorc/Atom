#ifndef ATOM_PARSER_H
#define ATOM_PARSER_H

#include "lexer/lexer.h"
#include "runtime/runtime.h"

typedef enum
{
    N_VALUE,
    N_NAME,
    N_UNARY,
    N_BINARY,
    N_CHAIN,
    N_CALL,
    N_INDEX,
    N_MEMBER,
    N_OPTIONAL,
    N_ARRAY,
    N_DICT,
    N_ENTRY,
    N_SPREAD,
    N_FUNCTION,
    N_INTERPOLATE,
    N_ASSIGN,
    N_CONST,
    N_BIND_FUNCTION,
    N_IF,
    N_WHILE,
    N_FOR,
    N_RETURN,
    N_BREAK,
    N_CONTINUE,
    N_EXPR,
    N_PASS,
    N_USE,
    N_EXPORT,
    N_THROW,
    N_TRY,
    N_YIELD
} NodeKind;

typedef struct Node Node;
struct Node
{
    NodeKind kind;
    Location loc;
    union
    {
        Location end;      // N_FUNCTION
        Location name_loc; // N_USE
    };
    TokenKind op;
    Node *left, *right, *body, *extra, *next;
    AtomValue value;
    const char *name;
    struct Binding *binding;
    struct Scope *scope;
    bool flag;
    uint32_t capture;
};

typedef struct
{
    AtomVM *vm;
    const char *filename;
    Tokens tokens;
    size_t pos;
    unsigned depth;
    AtomStatus status;
    SourceIssue issue;
} Parser;

Node *node(Parser *parser, NodeKind kind, Location loc);
static inline Token current(const Parser *parser)
{
    return parser->tokens.items[parser->pos];
}
bool take(Parser *parser, TokenKind kind);
Token expect(Parser *parser, TokenKind kind, const char *message);
void parse_error(Parser *parser, Location loc, const char *message);
const char *token_name(Parser *parser, Token token);
bool layout(Parser *parser);
Node *expression(Parser *parser, int precedence);
size_t interpolation_end(const char *bytes, size_t at, size_t end, unsigned recursion);
Node *text_literal(Parser *parser, Token token);
Node *function_expr(Parser *parser, Location loc);
Node *suite(Parser *parser);
AtomStatus parse_editor(AtomVM *vm, const AtomSource *source, Tokens *tokens, Node **out, SourceIssue issue);
AtomStatus parse(AtomVM *vm, const AtomSource *source, Node **out);

#endif
