#include "lsp.h"
#include "tooling/format.h"

static bool write_buffer(void *data, const char *bytes, size_t size)
{
    return buf_write(data, bytes, size);
}

static bool formatter_output(Request *req, Buffer *text, bool partial)
{
    Document *doc = req->doc;
    AtomSource source = { doc->uri, doc->text, doc->size };
    unsigned width = req->server->settings.indent;
    if (!width)
    {
        uint64_t tab_size = yyjson_get_uint(get(get(req->params, "options"), "tabSize"));
        if (tab_size >= 1 && tab_size <= 16)
        {
            width = (unsigned)tab_size;
        }
    }
    if (partial)
    {
        width = 0;
    }
    return atom_format_source_options(&req->server->vm, &source, write_buffer, text, width) == ATOM_OK;
}

static Value *text_edit(Request *req, size_t start, size_t end, const char *text, size_t length)
{
    Value *item = object(req->reply);
    put(item, req->reply, "range", range(req->reply, req->server, req->doc, start, end));
    put(item, req->reply, "newText", yyjson_mut_strncpy(req->reply, text, length));
    return item;
}

Value *formatting(Request *req, bool partial)
{
    Value *out = array(req->reply);
    Document *doc = req->doc;
    if (doc->syntax_error)
    {
        return out;
    }
    Buffer text = { 0 };
    if (!formatter_output(req, &text, partial) || !text.data)
    {
        return out;
    }
    size_t start = 0, end = doc->size, from = 0, to = text.length;
    if (partial)
    {
        Json *span = get(req->params, "range");
        if (!text_position(req->server, doc, get(span, "start"), &start) ||
            !text_position(req->server, doc, get(span, "end"), &end) || end <= start)
        {
            return out;
        }
        size_t first = text_line(doc, start), last = text_line(doc, end);
        if (doc->lines[last] == end && last > first)
        {
            --last;
        }
        start = doc->lines[first];
        end = last + 1 < doc->line_count ? doc->lines[last + 1] : doc->size;
        for (size_t i = 0, line = 0; i < text.length; ++i)
        {
            if (text.data[i] == '\n')
            {
                ++line;
                if (line == first)
                {
                    from = i + 1;
                }
                if (line == last + 1)
                {
                    to = i + 1;
                    break;
                }
            }
        }
    }
    if (to - from != end - start || memcmp(text.data + from, doc->text + start, end - start))
    {
        push(out, text_edit(req, start, end, text.data + from, to - from));
    }
    return out;
}

enum SemanticType
{
    SEM_KEYWORD,
    SEM_FUNCTION,
    SEM_METHOD,
    SEM_PARAMETER,
    SEM_VARIABLE,
    SEM_CONSTANT,
    SEM_MODULE,
    SEM_PROPERTY,
    SEM_TYPE,
    SEM_STRING,
    SEM_NUMBER,
    SEM_OPERATOR,
    SEM_COMMENT,
    SEM_NATIVE,
    SEM_CHARACTER
};

static int classify(Request *req, Token token, bool interpolation)
{
    if (token.kind == T_COMMENT)
    {
        return SEM_COMMENT;
    }
    if (token.kind == T_QUOTE || token.kind == T_MULTILINE)
    {
        return SEM_STRING;
    }
    if (token.kind == T_INT || token.kind == T_FLOAT)
    {
        return SEM_NUMBER;
    }
    if (token.kind >= T_ASSIGN && token.kind <= T_SHR)
    {
        return SEM_OPERATOR;
    }
    if (token.kind == T_RANGE || token.kind == T_SPREAD || token.kind == T_COALESCE)
    {
        return SEM_OPERATOR;
    }
    if (token.kind != T_ID && !keyword_doc(token.kind))
    {
        return -1;
    }
    size_t start = (size_t)(token.text - req->doc->text);
    if (!interpolation)
    {
        size_t i = token_at(req->doc, start);
        if (i >= 2 &&
            (req->doc->tokens.items[i - 2].kind == T_DOT || req->doc->tokens.items[i - 2].kind == T_OPTIONAL))
        {
            Member m = member_at(req, token);
            if (m.shape.native || m.shape.native_backed)
            {
                return SEM_NATIVE;
            }
            if (m.shape.kind == SH_FUNCTION)
            {
                return m.shape.receiver ? SEM_METHOD : SEM_FUNCTION;
            }
            if (m.constant)
            {
                return SEM_CONSTANT;
            }
            return SEM_PROPERTY;
        }
        if (i < req->doc->tokens.count && req->doc->tokens.items[i].kind == T_ASSIGN &&
            !occurrence_at(req->doc, start))
        {
            return SEM_PROPERTY;
        }
    }
    if (keyword_doc(token.kind))
    {
        return SEM_KEYWORD;
    }
    Occurrence *occ = occurrence_at(req->doc, start);
    if (!occ || occ->start != start)
    {
        return SEM_VARIABLE;
    }
    Symbol *sym = symbol_for(req->doc, occ->node->binding);
    if (sym && sym->import)
    {
        return SEM_MODULE;
    }
    if (sym && sym->parameter)
    {
        return SEM_PARAMETER;
    }
    if (sym && sym->receiver)
    {
        return SEM_PARAMETER;
    }
    if (descriptor(occ->node->name) && !sym)
    {
        return SEM_TYPE;
    }
    Shape shape = infer(req->server, req->doc, occ->scope, occ->node, 0);
    if (shape.native || shape.native_backed)
    {
        return SEM_NATIVE;
    }
    if (shape.kind == SH_FUNCTION)
    {
        return SEM_FUNCTION;
    }
    return sym && sym->binding->constant ? SEM_CONSTANT : SEM_VARIABLE;
}

typedef struct
{
    size_t line, column;
} PreviousToken;

static void
semantic_span(Request *req, Value *data, PreviousToken *previous, size_t start, size_t end, int kind)
{
    Document *doc = req->doc;
    if (!req->server->custom_tokens)
    {
        if (kind == SEM_NATIVE)
        {
            kind = SEM_FUNCTION;
        }
        if (kind == SEM_CHARACTER)
        {
            kind = SEM_STRING;
        }
    }
    for (size_t at = start; at < end;)
    {
        size_t line = text_line(doc, at);
        size_t line_break = line + 1 < doc->line_count ? doc->lines[line + 1] : doc->size;
        size_t stop = line_break < end ? line_break : end;
        size_t limit = stop;
        while (limit > at && (doc->text[limit - 1] == '\n' || doc->text[limit - 1] == '\r'))
        {
            --limit;
        }
        if (limit > at)
        {
            size_t col = at - doc->lines[line], length = limit - at;
            if (!req->server->utf8 && doc->wide_lines[line])
            {
                for (size_t i = doc->lines[line]; i < limit; ++i)
                {
                    unsigned char b = (unsigned char)doc->text[i];
                    size_t adjust = (b & 0xc0) == 0x80 ? 1 : 0;
                    if (i < at)
                    {
                        col -= adjust;
                    }
                    else
                    {
                        length -= adjust;
                    }
                    if (b >= 0xf0 && b < 0xf5)
                    {
                        if (i < at)
                        {
                            ++col;
                        }
                        else
                        {
                            ++length;
                        }
                    }
                }
            }
            size_t delta = line - previous->line;
            push(data, yyjson_mut_uint(req->reply, delta));
            push(data, yyjson_mut_uint(req->reply, delta ? col : col - previous->column));
            push(data, yyjson_mut_uint(req->reply, length));
            push(data, yyjson_mut_int(req->reply, kind));
            push(data, yyjson_mut_int(req->reply, 0));
            *previous = (PreviousToken){ line, col };
        }
        at = stop;
    }
}

static void semantic_string(Request *req, Value *data, PreviousToken *previous, Token token, unsigned depth)
{
    size_t start = (size_t)(token.text - req->doc->text);
    size_t width = token.kind == T_MULTILINE ? 3 : 1;
    if (depth >= 16 || token.length < width * 2)
    {
        semantic_span(req, data, previous, start, start + token.length, SEM_STRING);
        return;
    }
    bool has_interpolation = false;
    size_t segment = 0, end = token.length - width;
    for (size_t i = width; i < end; ++i)
    {
        if (token.text[i] == '\\')
        {
            ++i;
            continue;
        }
        if (token.text[i] != '{')
        {
            continue;
        }
        size_t close = interpolation_end(token.text, i + 1, end, 0);
        if (close == end)
        {
            break;
        }
        semantic_span(req, data, previous, start + segment, start + i, SEM_STRING);
        semantic_span(req, data, previous, start + i, start + i + 1, SEM_OPERATOR);
        AtomSource source = { req->doc->uri, token.text + i + 1, close - i - 1 };
        Tokens pieces = { 0 };
        if (lex(&req->server->vm, &source, (Location){ 1, 1 }, false, &pieces) == ATOM_OK)
        {
            for (size_t j = 0; j + 1 < pieces.count; ++j)
            {
                Token piece = pieces.items[j];
                int kind = classify(req, piece, true);
                size_t off = (size_t)(piece.text - req->doc->text);
                if (kind == SEM_STRING)
                {
                    semantic_string(req, data, previous, piece, depth + 1);
                }
                else if (kind >= 0)
                {
                    semantic_span(req, data, previous, off, off + piece.length, kind);
                }
            }
        }
        semantic_span(req, data, previous, start + close, start + close + 1, SEM_OPERATOR);
        segment = close + 1;
        i = close;
        has_interpolation = true;
    }
    int kind = SEM_STRING;
    if (!has_interpolation && width == 1)
    {
        Parser parser = { .vm = &req->server->vm, .filename = req->doc->uri };
        Node *literal = text_literal(&parser, token);
        if (literal && literal->kind == N_VALUE && literal->value.type == ATOM_CHAR)
        {
            kind = SEM_CHARACTER;
        }
    }
    semantic_span(req, data, previous, start + segment, start + token.length, kind);
}

Value *semantic_tokens(Request *req)
{
    Value *result = object(req->reply), *data = array(req->reply);
    put(result, req->reply, "data", data);
    PreviousToken previous = { 0 };
    Document *doc = req->doc;
    for (size_t i = 0; i < doc->tokens.count && yyjson_mut_arr_size(data) < 500000; ++i)
    {
        if (!(i % 128) && cancelled(req->server, req->id))
        {
            break;
        }
        Token t = doc->tokens.items[i];
        if (!token_length(t))
        {
            continue;
        }
        int kind = classify(req, t, false);
        size_t start = (size_t)(t.text - doc->text);
        if (kind == SEM_STRING)
        {
            semantic_string(req, data, &previous, t, 0);
        }
        else if (kind >= 0)
        {
            semantic_span(req, data, &previous, start, start + t.length, kind);
        }
    }
    return result;
}

Value *folding_ranges(Request *req)
{
    Value *out = array(req->reply);
    Document *doc = req->doc;
    for (size_t i = 0; i < doc->tokens.count && yyjson_mut_arr_size(out) < 1000; ++i)
    {
        Token t = doc->tokens.items[i];
        size_t first = t.loc.line - 1, last;
        if (t.kind == T_INDENT && t.length < doc->tokens.count)
        {
            if (first)
            {
                --first;
            }
            last = doc->tokens.items[t.length].loc.line - 1;
            if (last)
            {
                --last;
            }
        }
        else if (t.kind == T_COMMENT || t.kind == T_MULTILINE)
        {
            last = text_line(doc, (size_t)(t.text - doc->text) + t.length);
        }
        else
        {
            continue;
        }
        if (last <= first)
        {
            continue;
        }
        Value *item = object(req->reply);
        integer(item, req->reply, "startLine", first);
        integer(item, req->reply, "endLine", last);
        if (t.kind == T_COMMENT)
        {
            string(item, req->reply, "kind", "comment");
        }
        push(out, item);
    }
    return out;
}

static Value *selection(Request *req, size_t start, size_t end, Value *parent)
{
    Value *item = object(req->reply);
    put(item, req->reply, "range", range(req->reply, req->server, req->doc, start, end));
    if (parent)
    {
        put(item, req->reply, "parent", parent);
    }
    return item;
}

Value *selection_ranges(Request *req)
{
    Value *out = array(req->reply);
    size_t i, n;
    Json *item;
    Document *doc = req->doc;
    yyjson_arr_foreach(get(req->params, "positions"), i, n, item)
    {
        size_t at;
        if (!text_position(req->server, doc, item, &at))
        {
            req->error = "Invalid selection position.";
            req->error_code = -32602;
            return NULL;
        }
        Value *current = selection(req, 0, doc->size, NULL);
        for (size_t j = 1; j < doc->region_count; ++j)
        {
            Region region = doc->regions[j];
            if (region.start <= at && region.end > at)
            {
                current =
                    selection(req, region.start, region.end > doc->size ? doc->size : region.end, current);
            }
        }
        size_t line = text_line(doc, at);
        size_t end = line + 1 < doc->line_count ? doc->lines[line + 1] - 1 : doc->size;
        req->offset = at;
        Token t = request_token(req);
        if (!token_length(t) || (size_t)(t.text - doc->text) + t.length <= end)
        {
            current = selection(req, doc->lines[line], end, current);
        }
        if (token_length(t))
        {
            size_t start = (size_t)(t.text - doc->text);
            current = selection(req, start, start + t.length, current);
        }
        push(out, current);
    }
    return out;
}

static void action(Request *req, Value *out, const char *title, const char *kind, Value *changes, Json *issue)
{
    Reply *r = req->reply;
    Value *item = object(r), *edit = object(r), *files = object(r);
    string(item, r, "title", title);
    string(item, r, "kind", kind);
    if (issue)
    {
        Value *items = array(r);
        push(items, yyjson_val_mut_copy(r, issue));
        put(item, r, "diagnostics", items);
    }
    yyjson_mut_obj_add(files, yyjson_mut_strcpy(r, req->doc->uri), changes);
    put(edit, r, "changes", files);
    put(item, r, "edit", edit);
    push(out, item);
}

static bool one_edit(const char *left, const char *right)
{
    size_t a = strlen(left), b = strlen(right);
    if (a < 3 || b < 3 || a > b + 1 || b > a + 1 || !strcmp(left, right))
    {
        return false;
    }
    while (*left && *left == *right)
    {
        ++left;
        ++right;
    }
    if (a == b)
    {
        if (!strcmp(left + 1, right + 1))
        {
            return true;
        }
        return left[1] && right[1] && left[0] == right[1] && left[1] == right[0] &&
               !strcmp(left + 2, right + 2);
    }
    return a > b ? !strcmp(left + 1, right) : !strcmp(left, right + 1);
}

static const char *spelling(Occurrence *occ)
{
    const char *choice = NULL;
    for (Scope *scope = occ->scope; scope; scope = scope->parent)
    {
        for (unsigned i = 0; i < scope->local_count; ++i)
        {
            const char *name = scope->locals[i]->name;
            if (!one_edit(occ->node->name, name))
            {
                continue;
            }
            if (choice && strcmp(choice, name))
            {
                return NULL;
            }
            choice = name;
        }
    }
    return choice;
}

static bool parses_with_edit(Request *req, size_t start, size_t end, const char *text, size_t length)
{
    Document *doc = req->doc;
    Buffer test = { 0 };
    if (!buf_write(&test, doc->text, start) || !buf_write(&test, text, length) ||
        !buf_write(&test, doc->text + end, doc->size - end))
    {
        return false;
    }
    AtomSource source = { doc->uri, test.data, test.length };
    Node *tree = NULL;
    return parse(&req->server->vm, &source, &tree) == ATOM_OK;
}

static void syntax_actions(Request *req, Value *out, Value *edits, Json *issue, size_t at)
{
    Document *doc = req->doc;
    const char *message = field(issue, "message");
    if (!message)
    {
        return;
    }
    if (!strcmp(message, "use spaces for indentation"))
    {
        size_t start = doc->lines[text_line(doc, at)], end = start;
        size_t width = 0;
        unsigned tab = req->server->settings.indent ? req->server->settings.indent : 4;
        while (end < doc->size && (doc->text[end] == '\t' || doc->text[end] == ' '))
        {
            width += doc->text[end++] == '\t' ? tab : 1;
            if (width > 2048)
            {
                return;
            }
        }
        char *spaces = mem_atomic(width + 1);
        if (!spaces || end - start == width)
        {
            return;
        }
        memset(spaces, ' ', width);
        if (!parses_with_edit(req, start, end, spaces, width))
        {
            return;
        }
        push(edits, text_edit(req, start, end, spaces, width));
        action(req, out, "Replace indentation tabs with spaces", "quickfix", edits, issue);
    }
    else if (!strcmp(message, "file imports require an alias"))
    {
        size_t i = token_at(doc, at);
        if (!i)
        {
            return;
        }
        Token t = doc->tokens.items[i - 1];
        if (t.kind != T_QUOTE || t.length < 8 || memcmp(t.text + t.length - 6, ".atom'", 6))
        {
            return;
        }
        const char *name = t.text + 1;
        size_t n = t.length - 7;
        for (size_t j = 0; j < t.length - 7; ++j)
        {
            if (t.text[j + 1] == '/')
            {
                name = t.text + j + 2;
                n = t.length - j - 8;
            }
        }
        if (!n || n > 80)
        {
            return;
        }
        AtomSource source = { "", name, n };
        Tokens tokens = { 0 };
        if (lex(&req->server->vm, &source, (Location){ 1, 1 }, false, &tokens) != ATOM_OK ||
            tokens.count != 2 || tokens.items[0].kind != T_ID || tokens.items[0].length != n)
        {
            return;
        }
        const char *alias = mem_text(name, n);
        if (!alias || resolve_lookup(scope_at(doc, at), alias))
        {
            return;
        }
        Buffer insertion = { 0 };
        size_t end = (size_t)(t.text - doc->text) + t.length;
        if (!buf_format(&insertion, " as %s", alias) ||
            !parses_with_edit(req, end, end, insertion.data, insertion.length))
        {
            return;
        }
        push(edits, text_edit(req, end, end, insertion.data, insertion.length));
        action(req, out, "Add module alias", "quickfix", edits, issue);
    }
}

Value *code_actions(Request *req)
{
    Value *out = array(req->reply);
    Document *doc = req->doc;
    Json *context = get(req->params, "context"), *only = get(context, "only");
    bool quick = !yyjson_arr_size(only), format = quick;
    size_t i, n;
    Json *item;
    yyjson_arr_foreach(only, i, n, item)
    {
        const char *kind = str(item);
        if (kind && !strcmp(kind, "quickfix"))
        {
            quick = true;
        }
        if (kind && (!strcmp(kind, "source") || !strcmp(kind, "source.fixAll")))
        {
            format = true;
        }
    }
    if (format)
    {
        Value *edits = formatting(req, false);
        if (yyjson_mut_arr_size(edits))
        {
            action(req, out, "Format Atom source", "source.fixAll", edits, NULL);
        }
    }
    if (!quick)
    {
        return out;
    }
    yyjson_arr_foreach(get(context, "diagnostics"), i, n, item)
    {
        const char *code = field(item, "code"), *source = field(item, "source");
        size_t offset;
        if (!code || !source || strcmp(source, "atomls") ||
            !text_position(req->server, doc, get(get(item, "range"), "start"), &offset))
        {
            continue;
        }
        Occurrence *occ = occurrence_at(doc, offset);
        Value *changes = array(req->reply);
        if (!strcmp(code, "unusedImport") && occ && occ->node->kind == N_USE)
        {
            Symbol *sym = symbol_for(doc, occ->node->binding);
            if (!sym || sym->reads || sym->import->flag || doc->syntax_error)
            {
                continue;
            }
            size_t start = text_offset(doc, occ->node->loc);
            push(changes, text_edit(req, start, occ->end, "", 0));
            action(req, out, "Remove unused standard library import", "quickfix", changes, item);
        }
        else if (!strcmp(code, "undefinedName") && occ && !occ->node->binding &&
                 module_available(occ->node->name) && *occ->node->name)
        {
            size_t k = token_at(doc, occ->end - 1);
            if (k >= doc->tokens.count || doc->tokens.items[k].kind != T_DOT ||
                resolve_lookup(doc->scope, occ->node->name))
            {
                continue;
            }
            Buffer import = { 0 };
            size_t start = 0;
            // Leave any leading license or documentation comments in place.
            while (start < doc->size &&
                   (doc->text[start] == '\n' ||
                    (doc->size - start > 1 && doc->text[start] == '/' && doc->text[start + 1] == '/')))
            {
                const char *next = memchr(doc->text + start, '\n', doc->size - start);
                if (!next)
                {
                    break;
                }
                start = (size_t)(next - doc->text) + 1;
            }
            if (buf_format(&import, "use %s\n", occ->node->name))
            {
                push(changes, text_edit(req, start, start, import.data, import.length));
                action(req, out, "Import standard library module", "quickfix", changes, item);
            }
        }
        else if (!strcmp(code, "undefinedName") && occ && !occ->node->binding)
        {
            const char *name = spelling(occ);
            if (!name)
            {
                continue;
            }
            Buffer title = { 0 };
            if (!buf_format(&title, "Change to '%s'", name))
            {
                continue;
            }
            push(changes, text_edit(req, occ->start, occ->end, name, strlen(name)));
            action(req, out, title.data, "quickfix", changes, item);
        }
        else if (!strcmp(code, "syntax"))
        {
            syntax_actions(req, out, changes, item, offset);
        }
    }
    return out;
}
