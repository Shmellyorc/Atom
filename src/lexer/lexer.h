#ifndef ATOM_LEXER_H
#define ATOM_LEXER_H

#include "common/common.h"

typedef enum
{
    T_EOF,
    T_NEWLINE,
    T_INDENT,
    T_DEDENT,
    T_ID,
    T_INT,
    T_FLOAT,
    T_QUOTE,
    T_MULTILINE,
    T_NULL,
    T_TRUE,
    T_FALSE,
    T_CONST,
    T_FUNC,
    T_IF,
    T_ELIF,
    T_ELSE,
    T_WHILE,
    T_FOR,
    T_IN,
    T_BREAK,
    T_CONTINUE,
    T_RETURN,
    T_PASS,
    T_USE,
    T_AS,
    T_EXPORT,
    T_TRY,
    T_CATCH,
    T_FINALLY,
    T_THROW,
    T_YIELD,
    T_AND,
    T_OR,
    T_NOT,
    T_LP,
    T_RP,
    T_LB,
    T_RB,
    T_LC,
    T_RC,
    T_COLON,
    T_COMMA,
    T_DOT,
    T_RANGE,
    T_SPREAD,
    T_OPTIONAL,
    T_COALESCE,
    T_ASSIGN,
    T_ADD_ASSIGN,
    T_SUB_ASSIGN,
    T_MUL_ASSIGN,
    T_DIV_ASSIGN,
    T_MOD_ASSIGN,
    T_PLUS,
    T_MINUS,
    T_STAR,
    T_SLASH,
    T_PERCENT,
    T_POWER,
    T_EQ,
    T_NE,
    T_LT,
    T_LE,
    T_GT,
    T_GE,
    T_BAND,
    T_BOR,
    T_BXOR,
    T_BNOT,
    T_SHL,
    T_SHR,
    T_INVALID,
    T_COMMENT
} TokenKind;

typedef struct
{
    TokenKind kind;
    const char *text;
    size_t length;
    Location loc;
} Token;

typedef struct
{
    Token *items;
    size_t count, capacity;
} Tokens;

typedef struct
{
    void (*report)(void *context, Location loc, const char *message);
    void *context;
} SourceIssue;

AtomStatus lex_editor(
    AtomVM *vm, const AtomSource *source, Location origin, bool indentation, Tokens *out, SourceIssue issue);
AtomStatus lex(AtomVM *vm, const AtomSource *source, Location origin, bool indentation, Tokens *out);

#endif
