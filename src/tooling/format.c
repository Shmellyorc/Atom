#include "format.h"
#include "parser/parser.h"
#include "vm/vm.h"

static bool layout_token(TokenKind kind)
{
    return kind == T_NEWLINE || kind == T_INDENT || kind == T_DEDENT || kind == T_EOF;
}

static bool opening(TokenKind kind)
{
    return kind == T_LP || kind == T_LB || kind == T_LC;
}
static bool closing(TokenKind kind)
{
    return kind == T_RP || kind == T_RB || kind == T_RC;
}

static bool unary(TokenKind kind, TokenKind before)
{
    if (kind == T_BNOT)
    {
        return true;
    }
    if (kind != T_PLUS && kind != T_MINUS)
    {
        return false;
    }
    return before == T_EOF || opening(before) || before == T_COMMA || before == T_RETURN || before == T_THROW ||
           before == T_YIELD || before == T_IF || before == T_WHILE || before == T_AND || before == T_OR ||
           before == T_NOT || before == T_COALESCE || before == T_RANGE ||
           (before >= T_ASSIGN && before <= T_SHR);
}

static bool tight(TokenKind left, TokenKind right, bool prefix)
{
    if (right == T_COMMA || right == T_COLON || closing(right) || opening(left))
    {
        return true;
    }
    if (right == T_DOT || right == T_OPTIONAL || left == T_DOT || left == T_OPTIONAL)
    {
        return true;
    }
    if (right == T_RANGE || left == T_RANGE || left == T_SPREAD || prefix)
    {
        return true;
    }
    if (right == T_LP && (left == T_ID || left == T_FUNC || closing(left)))
    {
        return true;
    }
    if (right == T_LB && (left == T_ID || left == T_QUOTE || left == T_MULTILINE || closing(left)))
    {
        return true;
    }
    return false;
}

static bool horizontal(const char *bytes, size_t size)
{
    for (size_t i = 0; i < size; ++i)
    {
        if (bytes[i] != ' ' && bytes[i] != '\t')
        {
            return false;
        }
    }
    return true;
}

AtomStatus atom_format_source_options(
    AtomVM *vm, const AtomSource *source, AtomWrite write, void *context, unsigned indent_width)
{
    if (!vm || !source || !source->source || !write)
    {
        return ATOM_IO_ERROR;
    }
    vm_clear(vm);
    Tokens tokens = { 0 };
    AtomStatus status = lex(vm, source, (Location){ 1, 1 }, true, &tokens);
    if (status != ATOM_OK)
    {
        return status;
    }
    const char *last = source->source;
    TokenKind previous = T_EOF, older = T_EOF;
    bool across_line = true;
    unsigned indent = 0;
    if (indent_width > 16)
    {
        indent_width = 16;
    }
    for (size_t i = 0; i < tokens.count; ++i)
    {
        Token token = tokens.items[i];
        if (layout_token(token.kind))
        {
            if (token.kind == T_INDENT)
            {
                ++indent;
            }
            else if (token.kind == T_DEDENT && indent)
            {
                --indent;
            }
            across_line = true;
            continue;
        }
        size_t gap = (size_t)(token.text - last);
        bool can_format = !across_line && horizontal(last, gap);
        if (can_format)
        {
            if (!tight(previous, token.kind, unary(previous, older)) && !write(context, " ", 1))
            {
                return ATOM_IO_ERROR;
            }
        }
        else
        {
            const char *leading = token.text;
            if (across_line && indent_width)
            {
                while (leading > last && leading[-1] == ' ')
                {
                    --leading;
                }
                if (leading == source->source || leading[-1] == '\n')
                {
                    if (leading > last && !write(context, last, (size_t)(leading - last)))
                    {
                        return ATOM_IO_ERROR;
                    }
                    static const char spaces[] = "                ";
                    for (unsigned level = 0; level < indent; ++level)
                    {
                        if (!write(context, spaces, indent_width))
                        {
                            return ATOM_IO_ERROR;
                        }
                    }
                }
                else if (gap && !write(context, last, gap))
                {
                    return ATOM_IO_ERROR;
                }
            }
            else if (gap && !write(context, last, gap))
            {
                return ATOM_IO_ERROR;
            }
        }
        if (!write(context, token.text, token.length))
        {
            return ATOM_IO_ERROR;
        }
        last = token.text + token.length;
        older = across_line ? T_EOF : previous;
        previous = token.kind;
        across_line = false;
    }
    size_t tail = (size_t)(source->source + source->length - last);
    if (tail && !write(context, last, tail))
    {
        return ATOM_IO_ERROR;
    }
    if (source->length && source->source[source->length - 1] != '\n' && !write(context, "\n", 1))
    {
        return ATOM_IO_ERROR;
    }
    return ATOM_OK;
}

AtomStatus atom_format_source(AtomVM *vm, const AtomSource *source, AtomWrite write, void *context)
{
    return atom_format_source_options(vm, source, write, context, 0);
}

bool atom_source_continues(AtomVM *vm, const AtomSource *source)
{
    if (!vm || !source || !source->source)
    {
        return false;
    }
    AtomDiagnostic saved = vm->diagnostic;
    Tokens tokens = { 0 };
    AtomStatus status = lex(vm, source, (Location){ 1, 1 }, false, &tokens);
    if (status != ATOM_OK)
    {
        bool result = vm->diagnostic.message && (strstr(vm->diagnostic.message, "unterminated") != NULL);
        vm->diagnostic = saved;
        return result;
    }
    size_t depth = 0;
    TokenKind last = T_EOF;
    for (size_t i = 0; i < tokens.count; ++i)
    {
        TokenKind kind = tokens.items[i].kind;
        if (kind == T_EOF)
        {
            break;
        }
        if (opening(kind))
        {
            ++depth;
        }
        else if (closing(kind) && depth)
        {
            --depth;
        }
        last = kind;
    }
    return depth != 0 || last == T_COLON;
}
