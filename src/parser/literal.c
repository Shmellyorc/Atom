#include "parser.h"

static unsigned hex_digit(unsigned char ch)
{
    if (ch >= '0' && ch <= '9')
    {
        return ch - '0';
    }
    if (ch >= 'A' && ch <= 'F')
    {
        return ch - 'A' + 10;
    }
    if (ch >= 'a' && ch <= 'f')
    {
        return ch - 'a' + 10;
    }
    return 16;
}

static bool escape(Parser *parser, Token token, size_t *at, size_t end, Buffer *text)
{
    if (*at == end)
    {
        return false;
    }
    char ch = token.text[(*at)++];
    switch (ch)
    {
    case 'n':
        ch = '\n';
        break;
    case 'r':
        ch = '\r';
        break;
    case 't':
        ch = '\t';
        break;
    case '0':
        ch = 0;
        break;
    case '\\':
    case '\'':
    case '{':
    case '}':
        break;
    case 'u':
    {
        if (*at == end || token.text[(*at)++] != '{')
        {
            return false;
        }
        uint32_t scalar = 0;
        unsigned digits = 0;
        while (*at < end && token.text[*at] != '}')
        {
            unsigned digit = hex_digit((unsigned char)token.text[(*at)++]);
            if (digit == 16 || ++digits > 6)
            {
                return false;
            }
            scalar = scalar * 16 + digit;
        }
        if (!digits || *at == end)
        {
            return false;
        }
        ++*at;
        char bytes[4];
        size_t length = utf8_write(bytes, scalar);
        if (!length)
        {
            return false;
        }
        if (!buf_write(text, bytes, length))
        {
            parser->status = ATOM_NO_MEMORY;
        }
        return true;
    }
    default:
        return false;
    }
    if (!buf_write(text, &ch, 1))
    {
        parser->status = ATOM_NO_MEMORY;
    }
    return true;
}

size_t interpolation_end(const char *bytes, size_t at, size_t end, unsigned recursion);

static size_t skip_quote(const char *bytes, size_t at, size_t end, unsigned recursion)
{
    size_t width = end - at >= 3 && !memcmp(bytes + at, "'''", 3) ? 3 : 1;
    for (at += width; at < end; ++at)
    {
        if (bytes[at] == '\\' && at + 1 < end)
        {
            ++at;
        }
        else if (bytes[at] == '{')
        {
            at = interpolation_end(bytes, at + 1, end, recursion + 1);
        }
        else if (bytes[at] == '\'' && end - at >= width && !memcmp(bytes + at, "'''", width))
        {
            return at + width - 1;
        }
        if (at == end)
        {
            break;
        }
    }
    return end;
}

size_t interpolation_end(const char *bytes, size_t at, size_t end, unsigned recursion)
{
    if (recursion >= 64)
    {
        return end;
    }
    size_t depth = 1;
    for (; at < end; ++at)
    {
        if (bytes[at] == '\'')
        {
            at = skip_quote(bytes, at, end, recursion);
        }
        else if (bytes[at] == '{')
        {
            ++depth;
        }
        else if (bytes[at] == '}' && --depth == 0)
        {
            return at;
        }
        if (at == end)
        {
            break;
        }
    }
    return end;
}

static Node *segment(Parser *parser, Token token, Buffer *buffer, bool force_string)
{
    Node *part = node(parser, N_VALUE, token.loc);
    if (!part)
    {
        return NULL;
    }
    AtomStatus status =
        value_text(buffer->data ? buffer->data : "", buffer->length, force_string, &part->value);
    if (status == ATOM_NO_MEMORY)
    {
        parser->status = status;
    }
    else if (status != ATOM_OK)
    {
        parse_error(parser, token.loc, "invalid UTF-8 in text literal");
    }
    buffer->length = 0;
    return part;
}

static Location offset_location(Token token, size_t offset)
{
    Location loc = token.loc;
    for (size_t i = 0; i < offset; ++i)
    {
        unsigned char byte = (unsigned char)token.text[i];
        if (byte == '\n')
        {
            ++loc.line;
            loc.column = 1;
        }
        else if ((byte & 0xc0) != 0x80)
        {
            ++loc.column;
        }
    }
    return loc;
}

Node *text_literal(Parser *parser, Token token)
{
    size_t width = token.kind == T_MULTILINE ? 3 : 1;
    size_t end = token.length - width;
    Buffer buffer = { 0 };
    Node *interpolation = NULL;
    Node **next = NULL;
    for (size_t at = width; at < end && parser->status == ATOM_OK;)
    {
        char ch = token.text[at++];
        if (ch == '\\')
        {
            size_t start = at - 1;
            if (!escape(parser, token, &at, end, &buffer))
            {
                parse_error(parser, offset_location(token, start), "invalid text escape");
            }
        }
        else if (ch == '{')
        {
            size_t closing = interpolation_end(token.text, at, end, 0);
            if (closing == end)
            {
                parse_error(parser, token.loc, "unterminated interpolation");
                break;
            }
            if (!interpolation)
            {
                interpolation = node(parser, N_INTERPOLATE, token.loc);
                if (!interpolation)
                {
                    break;
                }
                next = &interpolation->body;
            }
            *next = segment(parser, token, &buffer, true);
            if (!*next)
            {
                break;
            }
            next = &(*next)->next;
            AtomSource source = { parser->filename, token.text + at, closing - at };
            Parser nested = { .vm = parser->vm, .filename = parser->filename, .depth = parser->depth };
            nested.status = lex(parser->vm, &source, offset_location(token, at), false, &nested.tokens);
            if (nested.status == ATOM_OK)
            {
                *next = expression(&nested, 1);
                expect(&nested, T_EOF, "expected end of interpolation");
            }
            if (nested.status != ATOM_OK)
            {
                parser->status = nested.status;
                break;
            }
            if (!*next)
            {
                break;
            }
            next = &(*next)->next;
            at = closing + 1;
        }
        else if (!buf_write(&buffer, &ch, 1))
        {
            parser->status = ATOM_NO_MEMORY;
        }
    }
    if (parser->status != ATOM_OK)
    {
        return NULL;
    }
    Node *tail = segment(parser, token, &buffer, interpolation || width == 3);
    if (!interpolation)
    {
        return tail;
    }
    *next = tail;
    return interpolation;
}
