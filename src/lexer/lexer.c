#include "lexer.h"
#include "vm/vm.h"

typedef struct
{
    AtomVM *vm;
    const AtomSource *source;
    Tokens *out;
    size_t pos;
    Location loc;
    int indents[128];
    size_t indent_tokens[128];
    unsigned depth;
    bool line_start, indentation;
    SourceIssue issue;
} Lexer;

static unsigned char peek(const Lexer *lexer, size_t ahead)
{
    if (ahead >= lexer->source->length - lexer->pos)
    {
        return 0;
    }
    return (unsigned char)lexer->source->source[lexer->pos + ahead];
}

static void advance(Lexer *lexer)
{
    unsigned char byte = peek(lexer, 0);
    ++lexer->pos;
    if (byte == '\n')
    {
        ++lexer->loc.line;
        lexer->loc.column = 1;
    }
    else if ((byte & 0xc0) != 0x80)
    {
        ++lexer->loc.column;
    }
}

static AtomStatus emit(Lexer *lexer, TokenKind kind, size_t offset, Location loc)
{
    Tokens *out = lexer->out;
    if (lexer->issue.report && out->count >= 150000)
    {
        lexer->issue.report(lexer->issue.context, loc, "Source has too many tokens for editor analysis");
        return ATOM_NO_MEMORY;
    }
    if (!mem_grow((void **)&out->items, &out->capacity, out->count + 1, sizeof(*out->items), false))
    {
        return ATOM_NO_MEMORY;
    }
    out->items[out->count++] = (Token){ kind, lexer->source->source + offset, lexer->pos - offset, loc };
    return ATOM_OK;
}

static AtomStatus failure(Lexer *lexer, Location loc, const char *message)
{
    if (lexer->issue.report)
    {
        lexer->issue.report(lexer->issue.context, loc, message);
        return ATOM_SYNTAX_ERROR;
    }
    return vm_fail(lexer->vm, ATOM_SYNTAX_ERROR, lexer->source->filename, loc, "%s", message);
}

static AtomStatus check_locations(Lexer *lexer)
{
    Location loc = lexer->loc;
    uint32_t highest = loc.line > loc.column ? loc.line : loc.column;
    if (lexer->source->length <= UINT32_MAX - highest)
    {
        return ATOM_OK;
    }
    // Only extremely large sources or a fragment starting near the limit
    // need a scan. Track the same Unicode columns as the token scanner.
    for (size_t i = 0; i < lexer->source->length; ++i)
    {
        unsigned char byte = (unsigned char)lexer->source->source[i];
        if (byte == '\n')
        {
            if (loc.line == UINT32_MAX)
            {
                return failure(lexer, loc, "source line number exceeds the location representation");
            }
            ++loc.line;
            loc.column = 1;
        }
        else if ((byte & 0xc0) != 0x80)
        {
            if (loc.column == UINT32_MAX)
            {
                return failure(lexer, loc, "source column number exceeds the location representation");
            }
            ++loc.column;
        }
    }
    return ATOM_OK;
}

static bool digit(unsigned char ch)
{
    return ch >= '0' && ch <= '9';
}
static bool letter(unsigned char ch)
{
    return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || ch == '_';
}

static TokenKind keyword(const char *text, size_t length)
{
#define KEYWORD(word, kind) \
    do \
    { \
        if (length == sizeof(word) - 1 && !memcmp(text, word, sizeof(word) - 1)) \
        { \
            return kind; \
        } \
    } while (0)
    switch (length)
    {
    case 2:
        KEYWORD("if", T_IF);
        KEYWORD("in", T_IN);
        KEYWORD("as", T_AS);
        KEYWORD("or", T_OR);
        break;
    case 3:
        KEYWORD("for", T_FOR);
        KEYWORD("use", T_USE);
        KEYWORD("try", T_TRY);
        KEYWORD("and", T_AND);
        KEYWORD("not", T_NOT);
        break;
    case 4:
        KEYWORD("null", T_NULL);
        KEYWORD("true", T_TRUE);
        KEYWORD("func", T_FUNC);
        KEYWORD("elif", T_ELIF);
        KEYWORD("else", T_ELSE);
        KEYWORD("pass", T_PASS);
        break;
    case 5:
        KEYWORD("false", T_FALSE);
        KEYWORD("const", T_CONST);
        KEYWORD("while", T_WHILE);
        KEYWORD("break", T_BREAK);
        KEYWORD("catch", T_CATCH);
        KEYWORD("throw", T_THROW);
        KEYWORD("yield", T_YIELD);
        break;
    case 6:
        KEYWORD("return", T_RETURN);
        KEYWORD("export", T_EXPORT);
        break;
    case 7:
        KEYWORD("finally", T_FINALLY);
        break;
    case 8:
        KEYWORD("continue", T_CONTINUE);
        break;
    }
#undef KEYWORD
    return T_ID;
}

static TokenKind number(Lexer *lexer)
{
    TokenKind kind = T_INT;
    if (peek(lexer, 0) == '0' &&
        (peek(lexer, 1) == 'x' || peek(lexer, 1) == 'X' || peek(lexer, 1) == 'b' || peek(lexer, 1) == 'B'))
    {
        advance(lexer);
        advance(lexer);
        while (letter(peek(lexer, 0)) || digit(peek(lexer, 0)))
        {
            advance(lexer);
        }
        return kind;
    }
    while (digit(peek(lexer, 0)))
    {
        advance(lexer);
    }
    if (peek(lexer, 0) == '.' && digit(peek(lexer, 1)))
    {
        kind = T_FLOAT;
        advance(lexer);
        while (digit(peek(lexer, 0)))
        {
            advance(lexer);
        }
    }
    if (peek(lexer, 0) == 'e' || peek(lexer, 0) == 'E')
    {
        kind = T_FLOAT;
        advance(lexer);
        if (peek(lexer, 0) == '+' || peek(lexer, 0) == '-')
        {
            advance(lexer);
        }
        while (digit(peek(lexer, 0)))
        {
            advance(lexer);
        }
    }
    return kind;
}

static AtomStatus quoted(Lexer *lexer, TokenKind *kind, unsigned nesting);

static AtomStatus interpolation(Lexer *lexer, unsigned nesting)
{
    unsigned braces = 1;
    while (lexer->pos < lexer->source->length)
    {
        unsigned char ch = peek(lexer, 0);
        if (ch == '{')
        {
            ++braces;
        }
        if (ch == '}' && --braces == 0)
        {
            advance(lexer);
            return ATOM_OK;
        }
        if (ch == '\'')
        {
            TokenKind ignored;
            AtomStatus status = quoted(lexer, &ignored, nesting + 1);
            if (status != ATOM_OK)
            {
                return status;
            }
        }
        else
        {
            advance(lexer);
        }
    }
    return failure(lexer, lexer->loc, "unterminated interpolation");
}

static AtomStatus quoted(Lexer *lexer, TokenKind *kind, unsigned nesting)
{
    Location start = lexer->loc;
    if (nesting >= 64)
    {
        return failure(lexer, start, "text nesting is too deep");
    }
    bool triple = peek(lexer, 1) == '\'' && peek(lexer, 2) == '\'';
    *kind = triple ? T_MULTILINE : T_QUOTE;
    advance(lexer);
    if (triple)
    {
        advance(lexer);
        advance(lexer);
    }
    while (lexer->pos < lexer->source->length)
    {
        unsigned char ch = peek(lexer, 0);
        if (ch == '\'' && (!triple || (peek(lexer, 1) == '\'' && peek(lexer, 2) == '\'')))
        {
            advance(lexer);
            if (triple)
            {
                advance(lexer);
                advance(lexer);
            }
            return ATOM_OK;
        }
        if ((ch == '\n' || ch == '\r') && !triple)
        {
            break;
        }
        advance(lexer);
        if (ch == '\\' && lexer->pos < lexer->source->length)
        {
            advance(lexer);
        }
        if (ch == '{')
        {
            AtomStatus status = interpolation(lexer, nesting);
            if (status != ATOM_OK)
            {
                return status;
            }
        }
    }
    return failure(lexer, start, "unterminated text literal");
}

static TokenKind punctuation(Lexer *lexer)
{
    unsigned char ch = peek(lexer, 0), next = peek(lexer, 1);
    advance(lexer);
#define ONE(c, t) case c: return T_##t
#define TWO(c, t, s, u) case c: if (next == s) { advance(lexer); return T_##u; } return T_##t
    switch (ch)
    {
        ONE('(', LP);
        ONE(')', RP);
        ONE('[', LB);
        ONE(']', RB);
        ONE('{', LC);
        ONE('}', RC);
        ONE(':', COLON);
        ONE(',', COMMA);
        ONE('&', BAND);
        ONE('|', BOR);
        ONE('^', BXOR);
        ONE('~', BNOT);
        TWO('=', ASSIGN, '=', EQ);
        TWO('+', PLUS, '=', ADD_ASSIGN);
        TWO('-', MINUS, '=', SUB_ASSIGN);
        TWO('/', SLASH, '=', DIV_ASSIGN);
        TWO('%', PERCENT, '=', MOD_ASSIGN);
        TWO('!', EOF, '=', NE);
    case '*':
        if (next == '*')
        {
            advance(lexer);
            return T_POWER;
        }
        if (next == '=')
        {
            advance(lexer);
            return T_MUL_ASSIGN;
        }
        return T_STAR;
    case '<':
    case '>':
        if (next == '=')
        {
            advance(lexer);
            return ch == '<' ? T_LE : T_GE;
        }
        if (next == ch)
        {
            advance(lexer);
            return ch == '<' ? T_SHL : T_SHR;
        }
        return ch == '<' ? T_LT : T_GT;
    case '.':
        if (next != '.')
        {
            return T_DOT;
        }
        advance(lexer);
        if (peek(lexer, 0) != '.')
        {
            return T_RANGE;
        }
        advance(lexer);
        return T_SPREAD;
    case '?':
        if (next == '.' || next == '?')
        {
            advance(lexer);
            return next == '.' ? T_OPTIONAL : T_COALESCE;
        }
        return T_EOF;
    default:
        return T_EOF;
    }
#undef ONE
#undef TWO
}

static AtomStatus block_comment(Lexer *lexer)
{
    Location start = lexer->loc;
    advance(lexer);
    advance(lexer);
    unsigned depth = 1;
    while (lexer->pos < lexer->source->length)
    {
        unsigned char ch = peek(lexer, 0), next = peek(lexer, 1);
        if (ch == '/' && next == '*')
        {
            advance(lexer);
            ++depth;
        }
        else if (ch == '*' && next == '/')
        {
            advance(lexer);
            if (--depth == 0)
            {
                advance(lexer);
                return ATOM_OK;
            }
        }
        else if (ch == '\n' && !lexer->line_start && lexer->indentation)
        {
            AtomStatus status = emit(lexer, T_NEWLINE, lexer->pos, lexer->loc);
            if (status != ATOM_OK)
            {
                return status;
            }
            lexer->line_start = true;
        }
        advance(lexer);
    }
    return failure(lexer, start, "unterminated block comment");
}

static AtomStatus start_line(Lexer *lexer, int width)
{
    if (!lexer->indentation)
    {
        return ATOM_OK;
    }
    int *levels = lexer->indents;
    if (width > levels[lexer->depth])
    {
        if (lexer->depth == 127)
        {
            return failure(lexer, lexer->loc, "indentation is too deep");
        }
        levels[++lexer->depth] = width;
        lexer->indent_tokens[lexer->depth] = lexer->out->count;
        return emit(lexer, T_INDENT, lexer->pos, lexer->loc);
    }
    while (width < levels[lexer->depth])
    {
        // An indentation token's length stores the matching dedent index.
        lexer->out->items[lexer->indent_tokens[lexer->depth]].length = lexer->out->count;
        --lexer->depth;
        AtomStatus status = emit(lexer, T_DEDENT, lexer->pos, lexer->loc);
        if (status != ATOM_OK)
        {
            return status;
        }
    }
    if (width != levels[lexer->depth])
    {
        return failure(lexer, lexer->loc, "indentation does not match an earlier line");
    }
    return ATOM_OK;
}

AtomStatus lex_editor(
    AtomVM *vm, const AtomSource *source, Location origin, bool indentation, Tokens *out, SourceIssue issue)
{
    Lexer lexer = { .vm = vm,
                    .source = source,
                    .out = out,
                    .loc = origin,
                    .line_start = true,
                    .indentation = indentation,
                    .issue = issue };
    AtomStatus locations = check_locations(&lexer);
    if (locations != ATOM_OK)
    {
        return locations;
    }
    int width = 0;
    while (lexer.pos < source->length)
    {
        unsigned char ch = peek(&lexer, 0);
        if (ch == ' ' || ch == '\t' || ch == '\r')
        {
            if (lexer.line_start && indentation && ch == '\t')
            {
                AtomStatus status = failure(&lexer, lexer.loc, "use spaces for indentation");
                if (!issue.report)
                {
                    return status;
                }
                width += 4;
            }
            if (lexer.line_start && ch == ' ')
            {
                if (width == INT_MAX)
                {
                    return failure(&lexer, lexer.loc, "indentation is too wide");
                }
                ++width;
            }
            advance(&lexer);
            continue;
        }
        if (ch == '/' && peek(&lexer, 1) == '*')
        {
            uint32_t line = lexer.loc.line;
            size_t start = lexer.pos;
            Location loc = lexer.loc;
            size_t index = out->count;
            if (issue.report && emit(&lexer, T_COMMENT, start, loc) != ATOM_OK)
            {
                return ATOM_NO_MEMORY;
            }
            AtomStatus status = block_comment(&lexer);
            if (status != ATOM_OK && (!issue.report || status != ATOM_SYNTAX_ERROR))
            {
                return status;
            }
            if (issue.report)
            {
                out->items[index].length = lexer.pos - start;
            }
            if (lexer.loc.line != line)
            {
                width = 0;
            }
            continue;
        }
        if (ch == '/' && peek(&lexer, 1) == '/')
        {
            size_t start = lexer.pos;
            Location loc = lexer.loc;
            while (lexer.pos < source->length && peek(&lexer, 0) != '\n')
            {
                advance(&lexer);
            }
            if (issue.report && emit(&lexer, T_COMMENT, start, loc) != ATOM_OK)
            {
                return ATOM_NO_MEMORY;
            }
            continue;
        }
        if (ch == '\n')
        {
            if (!lexer.line_start && indentation)
            {
                AtomStatus status = emit(&lexer, T_NEWLINE, lexer.pos, lexer.loc);
                if (status != ATOM_OK)
                {
                    return status;
                }
            }
            advance(&lexer);
            lexer.line_start = true;
            width = 0;
            continue;
        }
        if (lexer.line_start)
        {
            AtomStatus status = start_line(&lexer, width);
            if (status != ATOM_OK && (!issue.report || status != ATOM_SYNTAX_ERROR))
            {
                return status;
            }
            lexer.line_start = false;
        }
        size_t start = lexer.pos;
        Location loc = lexer.loc;
        TokenKind kind;
        if (letter(ch))
        {
            while (++lexer.pos < source->length)
            {
                unsigned char next = (unsigned char)source->source[lexer.pos];
                if (!letter(next) && !digit(next))
                {
                    break;
                }
            }
            lexer.loc.column += (uint32_t)(lexer.pos - start);
            kind = keyword(source->source + start, lexer.pos - start);
        }
        else if (digit(ch))
        {
            kind = number(&lexer);
        }
        else if (ch == '\'')
        {
            AtomStatus status = quoted(&lexer, &kind, 0);
            if (status != ATOM_OK)
            {
                if (!issue.report || status != ATOM_SYNTAX_ERROR)
                {
                    return status;
                }
                lexer.pos = start;
                lexer.loc = loc;
                while (lexer.pos < source->length && peek(&lexer, 0) != '\n')
                {
                    advance(&lexer);
                }
                kind = T_INVALID;
            }
        }
        else
        {
            kind = punctuation(&lexer);
            if (kind == T_EOF)
            {
                AtomStatus status = failure(&lexer, loc, "unexpected character");
                if (!issue.report)
                {
                    return status;
                }
                while ((peek(&lexer, 0) & 0xc0) == 0x80)
                {
                    advance(&lexer);
                }
                kind = T_INVALID;
            }
        }
        AtomStatus status = emit(&lexer, kind, start, loc);
        if (status != ATOM_OK)
        {
            return status;
        }
    }
    if (indentation && !lexer.line_start)
    {
        AtomStatus status = emit(&lexer, T_NEWLINE, lexer.pos, lexer.loc);
        if (status != ATOM_OK)
        {
            return status;
        }
    }
    AtomStatus status = start_line(&lexer, 0);
    return status == ATOM_OK ? emit(&lexer, T_EOF, lexer.pos, lexer.loc) : status;
}

AtomStatus lex(AtomVM *vm, const AtomSource *source, Location origin, bool indentation, Tokens *out)
{
    return lex_editor(vm, source, origin, indentation, out, (SourceIssue){ 0 });
}
