#include "lsp.h"

bool text_set(Document *doc, const char *text, size_t size)
{
    size_t count = 1;
    if (size > LSP_MAX_SOURCE)
    {
        return false;
    }
    for (size_t i = 0; i < size; ++i)
    {
        count += text[i] == '\n';
    }
    size_t *lines = mem_atomic(count * sizeof(*lines));
    char *copy = mem_text(text, size);
    unsigned char *wide = mem_atomic(count);
    if (!lines || !copy || !wide)
    {
        return false;
    }
    memset(wide, 0, count);
    lines[0] = 0;
    for (size_t i = 0, line = 0; i < size; ++i)
    {
        if (text[i] == '\n')
        {
            lines[++line] = i + 1;
        }
        else if ((unsigned char)text[i] >= 128)
        {
            wide[line] = 1;
        }
    }
    doc->text = copy;
    doc->size = size;
    doc->lines = lines;
    doc->wide_lines = wide;
    doc->line_count = count;
    doc->analyzed = false;
    doc->dirty = true;
    return true;
}

static size_t line_end(Document *doc, size_t line)
{
    if (line + 1 == doc->line_count)
    {
        return doc->size;
    }
    size_t end = doc->lines[line + 1] - 1;
    return end && doc->text[end - 1] == '\r' ? end - 1 : end;
}

static size_t scalar(Document *doc, size_t at, size_t end, size_t *units, bool utf8)
{
    uint32_t code = 0;
    size_t width = utf8_read(doc->text + at, end - at, &code);
    if (!width)
    {
        width = 1;
    }
    *units = utf8 ? width : (code > 0xffff ? 2 : 1);
    return width;
}

bool text_position(Server *s, Document *doc, Json *pos, size_t *offset)
{
    Json *line_value = get(pos, "line"), *col_value = get(pos, "character");
    if (!yyjson_is_int(line_value) || !yyjson_is_int(col_value) || yyjson_get_sint(line_value) < 0 ||
        yyjson_get_sint(col_value) < 0)
    {
        return false;
    }
    uint64_t line = yyjson_get_uint(line_value), column = yyjson_get_uint(col_value);
    if (line >= doc->line_count)
    {
        return false;
    }
    size_t at = doc->lines[line], end = line_end(doc, (size_t)line);
    if (!doc->wide_lines[line])
    {
        *offset = column > end - at ? end : at + (size_t)column;
        return true;
    }
    while (column && at < end)
    {
        size_t units;
        size_t width = scalar(doc, at, end, &units, s->utf8);
        if (column < units)
        {
            return false;
        }
        at += width;
        column -= units;
    }
    *offset = at;
    return true;
}

size_t text_line(Document *doc, size_t offset)
{
    size_t lo = 0, hi = doc->line_count;
    while (lo + 1 < hi)
    {
        size_t mid = lo + (hi - lo) / 2;
        if (doc->lines[mid] <= offset)
        {
            lo = mid;
        }
        else
        {
            hi = mid;
        }
    }
    return lo;
}

size_t text_offset(Document *doc, Location loc)
{
    if (!loc.line)
    {
        return 0;
    }
    size_t line = loc.line - 1;
    if (line >= doc->line_count)
    {
        return doc->size;
    }
    size_t i = doc->lines[line], end = line_end(doc, line);
    if (!doc->wide_lines[line])
    {
        size_t column = loc.column ? loc.column - 1 : 0;
        return column > end - i ? end : i + column;
    }
    for (uint32_t col = 1; col < loc.column && i < end; ++col)
    {
        size_t units;
        i += scalar(doc, i, end, &units, true);
    }
    return i;
}

Value *position(Reply *r, Server *s, Document *doc, size_t offset)
{
    size_t line = text_line(doc, offset);
    size_t end = line_end(doc, line);
    if (offset > end)
    {
        offset = end;
    }
    size_t col = 0;
    if (s->utf8 || !doc->wide_lines[line])
    {
        col = offset - doc->lines[line];
    }
    else
    {
        for (size_t at = doc->lines[line]; at < offset;)
        {
            size_t units;
            at += scalar(doc, at, offset, &units, false);
            col += units;
        }
    }
    Value *pos = object(r);
    integer(pos, r, "line", line);
    integer(pos, r, "character", col);
    return pos;
}

Value *range(Reply *r, Server *s, Document *doc, size_t start, size_t end)
{
    Value *v = object(r);
    put(v, r, "start", position(r, s, doc, start));
    put(v, r, "end", position(r, s, doc, end));
    return v;
}

size_t tokens_at(Document *doc, Tokens tokens, size_t offset)
{
    size_t lo = 0, hi = tokens.count;
    while (lo < hi)
    {
        size_t mid = lo + (hi - lo) / 2;
        if ((size_t)(tokens.items[mid].text - doc->text) <= offset)
        {
            lo = mid + 1;
        }
        else
        {
            hi = mid;
        }
    }
    return lo;
}

size_t token_at(Document *doc, size_t offset)
{
    return tokens_at(doc, doc->tokens, offset);
}

size_t token_length(Token t)
{
    return t.kind == T_INDENT || t.kind == T_DEDENT || t.kind == T_EOF ? 0 : t.length;
}

static int hexadecimal(unsigned char c)
{
    if (c >= '0' && c <= '9')
    {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f')
    {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F')
    {
        return c - 'A' + 10;
    }
    return -1;
}

const char *uri_path(const char *uri)
{
    if (!uri || strncmp(uri, "file://", 7))
    {
        return NULL;
    }
    const char *p = uri + 7;
    if (!strncmp(p, "localhost/", 10))
    {
        p += 9;
    }
#ifndef _WIN32
    if (*p != '/')
    {
        return NULL;
    }
#else
    bool unc = *p != '/';
    if (p[0] == '/' && p[1] && (p[2] == ':' || p[2] == '%'))
    {
        ++p;
    }
#endif
    char *out = mem_atomic(strlen(p) + 3);
    if (!out)
    {
        return NULL;
    }
    size_t n = 0;
#ifdef _WIN32
    if (unc)
    {
        out[n++] = '/';
        out[n++] = '/';
    }
#endif
    while (*p)
    {
        unsigned char c = (unsigned char)*p++;
        if (c == '#' || c == '?')
        {
            return NULL;
        }
        if (c == '%')
        {
            if (!p[0] || !p[1])
            {
                return NULL;
            }
            int a = hexadecimal((unsigned char)p[0]), b = hexadecimal((unsigned char)p[1]);
            if (a < 0 || b < 0)
            {
                return NULL;
            }
            c = (unsigned char)(16 * a + b);
            p += 2;
        }
        if (!c)
        {
            return NULL;
        }
        out[n++] = (char)c;
    }
    out[n] = 0;
    return out;
}

const char *path_uri(const char *path)
{
    Buffer out = { 0 };
    if (!buf_write(&out, "file://", 7))
    {
        return NULL;
    }
#ifdef _WIN32
    if ((path[0] == '/' && path[1] == '/') || (path[0] == '\\' && path[1] == '\\'))
    {
        path += 2;
    }
    else if (!buf_write(&out, "/", 1))
    {
        return NULL;
    }
#endif
    for (; *path; ++path)
    {
        unsigned char c = (unsigned char)*path;
#ifdef _WIN32
        if (c == '\\')
        {
            c = '/';
        }
#endif
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || strchr("/:-._~", c))
        {
            if (!buf_write(&out, (const char *)&c, 1))
            {
                return NULL;
            }
        }
        else if (!buf_format(&out, "%%%02X", (unsigned)c))
        {
            return NULL;
        }
    }
    return out.data;
}

const char *atom_text(AtomValue value)
{
    const char *text;
    size_t length;
    if (atom_string_bytes(value, &text, &length))
    {
        return memchr(text, 0, length) ? NULL : text;
    }
    return NULL;
}
