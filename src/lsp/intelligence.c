#include "lsp.h"

static bool identifier_byte(unsigned char ch)
{
    return (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '_';
}

Token request_token(Request *req)
{
    Document *doc = req->doc;
    Tokens tokens = { 0 };
    if (!interpolation_tokens(req->server, doc, req->offset, &tokens))
    {
        tokens = doc->tokens;
    }
    for (size_t i = tokens_at(doc, tokens, req->offset); i;)
    {
        Token t = tokens.items[--i];
        size_t end = (size_t)(t.text - doc->text) + token_length(t);
        if (token_length(t) && req->offset <= end)
        {
            return t;
        }
        if (end < req->offset)
        {
            break;
        }
    }
    return (Token){ 0 };
}

static size_t trim_left(Document *doc, size_t at)
{
    while (at && (doc->text[at - 1] == ' ' || doc->text[at - 1] == '\t'))
    {
        --at;
    }
    return at;
}

static Shape receiver_before(Request *req, size_t start, bool *dot)
{
    Document *doc = req->doc;
    size_t at = trim_left(doc, start);
    *dot = at && doc->text[at - 1] == '.' && (at < 2 || doc->text[at - 2] != '.');
    if (!*dot)
    {
        return (Shape){ 0 };
    }
    --at;
    if (at && doc->text[at - 1] == '?')
    {
        --at;
    }
    Node *receiver = expression_before(req->server, doc, at);
    return infer(req->server, doc, scope_at(doc, at), receiver, 0);
}

Member member_at(Request *req, Token token)
{
    if (token.kind != T_ID && !keyword_doc(token.kind))
    {
        return (Member){ 0 };
    }
    size_t start = (size_t)(token.text - req->doc->text);
    bool dot;
    Shape shape = receiver_before(req, start, &dot);
    return dot ? member(req->server, shape, mem_text(token.text, token.length), 0) : (Member){ 0 };
}

static bool prefix_matches(const char *name, const char *prefix, size_t len)
{
    return name && !strncmp(name, prefix, len);
}

static Value *markup(Reply *r, const char *content)
{
    Value *doc = object(r);
    string(doc, r, "kind", "markdown");
    string(doc, r, "value", content ? content : "");
    return doc;
}

static int item_kind(Shape shape, Symbol *symbol, bool field)
{
    if (shape.kind == SH_FUNCTION)
    {
        return shape.receiver ? 2 : 3;
    }
    if (shape.kind == SH_MODULE)
    {
        return 9;
    }
    if (shape.kind == SH_DESCRIPTOR || shape.kind == SH_LAYOUT)
    {
        return 25;
    }
    if (symbol && symbol->binding->constant)
    {
        return 21;
    }
    return field ? 5 : 6;
}

static bool has_label(Value *items, const char *name)
{
    size_t i, count;
    Value *item;
    yyjson_mut_arr_foreach(items, i, count, item)
    {
        const char *label = yyjson_mut_get_str(yyjson_mut_obj_get(item, "label"));
        if (label && !strcmp(label, name))
        {
            return true;
        }
    }
    return false;
}

static void add_completion(Request *req,
                           Value *items,
                           const char *name,
                           Shape shape,
                           const char *origin,
                           int kind,
                           unsigned rank,
                           const char *insert,
                           bool snippet)
{
    Reply *r = req->reply;
    Value *item = object(r);
    string(item, r, "label", name);
    integer(item, r, "kind", kind);
    Buffer sort = { 0 };
    buf_format(&sort, "%02u-%s", rank, name);
    string(item, r, "sortText", sort.data);
    size_t count;
    const char *detail = signature(shape, name, NULL, &count);
    if (!detail)
    {
        detail = origin ? origin : shape.type;
    }
    string(item, r, "detail", detail);
    if (shape.kind || shape.meta)
    {
        put(item, r, "documentation", markup(r, description(shape, name)));
    }
    string(item, r, "insertText", insert ? insert : name);
    if (snippet)
    {
        integer(item, r, "insertTextFormat", 2);
    }
    push(items, item);
}

static void add_global_completion(Request *req,
                                  Value *items,
                                  const char *name,
                                  Shape shape,
                                  const char *origin,
                                  int kind,
                                  unsigned rank,
                                  const char *insert,
                                  bool snippet)
{
    if (yyjson_mut_arr_size(items) < 200 && !has_label(items, name))
    {
        add_completion(req, items, name, shape, origin, kind, rank, insert, snippet);
    }
}

static Token import_token(Document *doc, size_t at)
{
    size_t line = text_line(doc, at);
    size_t i = token_at(doc, doc->lines[line]);
    if (i)
    {
        --i;
    }
    for (; i < doc->tokens.count; ++i)
    {
        Token t = doc->tokens.items[i];
        if (t.loc.line > line + 1 || (size_t)(t.text - doc->text) >= at)
        {
            break;
        }
        if (t.kind == T_USE)
        {
            return t;
        }
        if (token_length(t) && t.kind != T_COMMENT)
        {
            break;
        }
    }
    return (Token){ 0 };
}

static const char *const keywords[] = { "null",  "true",  "false", "const",  "func",  "if",       "elif",
                                        "else",  "while", "for",   "in",     "break", "continue", "return",
                                        "pass",  "use",   "as",    "export", "try",   "catch",    "finally",
                                        "throw", "yield", "and",   "or",     "not" };

Value *completion(Request *req)
{
    Document *doc = req->doc;
    Reply *r = req->reply;
    Value *items = array(r);
    size_t start = req->offset;
    while (start && identifier_byte((unsigned char)doc->text[start - 1]))
    {
        --start;
    }
    const char *prefix = doc->text + start;
    size_t length = req->offset - start;
    Token use = import_token(doc, req->offset);
    if (use.kind == T_USE)
    {
        size_t first = (size_t)(use.text - doc->text) + use.length;
        while (first < req->offset && doc->text[first] == ' ')
        {
            ++first;
        }
        if (first < req->offset && doc->text[first] == '\'' &&
            !memchr(doc->text + first + 1, '\'', req->offset - first - 1))
        {
            return path_completion(req, mem_text(doc->text + first + 1, req->offset - first - 1), first + 1);
        }
        if (first == start)
        {
            size_t n;
            const Metadata *all = metadata_all(&n);
            for (size_t i = 0; i < n; ++i)
            {
                if (*all[i].module && module_available(all[i].module) &&
                    prefix_matches(all[i].module, prefix, length))
                {
                    add_global_completion(
                        req,
                        items,
                        all[i].module,
                        (Shape){ .kind = SH_MODULE, .module = all[i].module, .type = "module" },
                        NULL,
                        9,
                        0,
                        NULL,
                        false);
                }
            }
            if (req->server->snippets && !length)
            {
                add_global_completion(req,
                                      items,
                                      "File import",
                                      (Shape){ 0 },
                                      NULL,
                                      15,
                                      1,
                                      "'./${1:module.atom}' as ${2:module}",
                                      true);
            }
        }
        return items;
    }
    Token token = request_token(req);
    if (token.kind == T_COMMENT || token.kind == T_QUOTE || token.kind == T_MULTILINE ||
        token.kind == T_INVALID)
    {
        return items;
    }
    bool dot;
    Shape receiver = receiver_before(req, start, &dot);
    if (dot)
    {
        enum
        {
            member_limit = 1024
        };
        Member *available = NULL;
        size_t count = completion_members(req->server, receiver, prefix, length, &available, member_limit + 1);
        for (size_t i = 0; i < count && i < member_limit; ++i)
        {
            Member m = available[i];
            if ((!m.shape.meta || metadata_available(m.shape.meta)) &&
                ((receiver.kind != SH_DICT && receiver.kind != SH_NATIVE) || !has_label(items, m.name)))
            {
                int kind = item_kind(m.shape, NULL, true);
                add_completion(
                    req, items, m.name, m.shape, m.origin, m.constant && kind == 5 ? 21 : kind, 0, NULL, false);
            }
        }
        if (count > member_limit)
        {
            Value *list = object(r);
            put_bool(list, r, "isIncomplete", true);
            put(list, r, "items", items);
            return list;
        }
        return items;
    }
    Scope *scope = scope_at(doc, req->offset);
    unsigned rank = 0;
    for (Scope *frame = scope; frame && rank < 30; frame = frame->parent, ++rank)
    {
        for (unsigned i = 0; i < frame->local_count; ++i)
        {
            Binding *binding = frame->locals[i];
            if (!prefix_matches(binding->name, prefix, length))
            {
                continue;
            }
            Symbol *sym = symbol_for(doc, binding);
            if (!sym || !sym->decl)
            {
                continue;
            }
            Node name = { .kind = N_NAME, .name = binding->name, .binding = binding };
            Shape shape = infer(req->server, doc, scope, &name, 0);
            add_global_completion(
                req, items, binding->name, shape, NULL, item_kind(shape, sym, false), rank, NULL, false);
        }
    }
    for (unsigned i = 0; i < D_COUNT; ++i)
    {
        if (descriptor(descriptor_names[i]) && prefix_matches(descriptor_names[i], prefix, length))
        {
            add_global_completion(req,
                                  items,
                                  descriptor_names[i],
                                  (Shape){ .kind = SH_DESCRIPTOR },
                                  "Representation descriptor",
                                  25,
                                  41,
                                  NULL,
                                  false);
        }
    }
    size_t n;
    const Metadata *all = metadata_all(&n);
    for (size_t i = 0; i < n; ++i)
    {
        if (!*all[i].module && metadata_available(all + i) && prefix_matches(all[i].name, prefix, length))
        {
            Shape shape = { .kind = SH_FUNCTION, .meta = all + i };
            add_global_completion(req, items, all[i].name, shape, "Core", 3, 40, NULL, false);
        }
    }
    for (size_t i = 0; i < sizeof(keywords) / sizeof(*keywords); ++i)
    {
        if (prefix_matches(keywords[i], prefix, length))
        {
            bool snippet = req->server->snippets && !strcmp(keywords[i], "func") &&
                           trim_left(doc, start) == doc->lines[text_line(doc, start)];
            add_global_completion(req,
                                  items,
                                  keywords[i],
                                  (Shape){ 0 },
                                  NULL,
                                  14,
                                  42,
                                  snippet ? "func ${1:name}(${2:parameters}):\n\t${0:pass}" : NULL,
                                  snippet);
        }
    }
    return items;
}

Value *hover(Request *req)
{
    Token token = request_token(req);
    Occurrence *occ = occurrence_at(req->doc, req->offset);
    Member m = member_at(req, token);
    const char *name = m.name, *docs = NULL;
    Shape shape = m.shape;
    if (!name && occ)
    {
        name = occ->node->name;
        if (occ->node->kind == N_USE)
        {
            Node alias = { .kind = N_NAME, .name = name, .binding = occ->node->binding };
            shape = infer(req->server, req->doc, occ->scope, &alias, 0);
        }
        else
        {
            shape = infer(req->server, req->doc, occ->scope, occ->node, 0);
        }
        if (!shape.kind)
        {
            Symbol *sym = symbol_for(req->doc, occ->node->binding);
            if (sym)
            {
                docs = sym->parameter           ? "Function parameter."
                       : sym->binding->constant ? "Constant binding."
                                                : "Variable.";
            }
        }
    }
    if (!name && keyword_doc(token.kind))
    {
        name = mem_text(token.text, token.length);
        docs = keyword_doc(token.kind);
    }
    if (!name)
    {
        return NULL;
    }
    const char *content = description(shape, name);
    if (docs)
    {
        Buffer detail = { 0 };
        if (buf_format(&detail, "%s\n\n%s", content ? content : name, docs))
        {
            content = detail.data;
        }
    }
    Value *result = object(req->reply);
    put(result, req->reply, "contents", markup(req->reply, content));
    if (token_length(token))
    {
        size_t start = (size_t)(token.text - req->doc->text);
        put(result, req->reply, "range", range(req->reply, req->server, req->doc, start, start + token.length));
    }
    return result;
}

Value *signature_help(Request *req)
{
    Document *doc = req->doc;
    Tokens tokens = { 0 };
    if (!interpolation_tokens(req->server, doc, req->offset, &tokens))
    {
        tokens = doc->tokens;
    }
    size_t i = tokens_at(doc, tokens, req->offset);
    unsigned depth = 0, argument = 0, scanned = 0;
    for (; i && scanned < 1024; ++scanned)
    {
        Token t = tokens.items[--i];
        size_t at = (size_t)(t.text - doc->text);
        if (at >= req->offset)
        {
            continue;
        }
        if (t.kind == T_RP || t.kind == T_RB || t.kind == T_RC)
        {
            ++depth;
        }
        else if (t.kind == T_LP || t.kind == T_LB || t.kind == T_LC)
        {
            if (depth)
            {
                --depth;
                continue;
            }
            if (t.kind != T_LP)
            {
                argument = 0;
                continue;
            }
            Node *callee = expression_before(req->server, doc, at);
            Shape shape = infer(req->server, doc, scope_at(doc, at), callee, 0);
            const char *name =
                callee && callee->kind == N_NAME ? callee->name
                : callee && (callee->kind == N_MEMBER || callee->kind == N_OPTIONAL) && callee->right
                    ? atom_text(callee->right->value)
                    : NULL;
            const char *labels[254];
            size_t count;
            const char *label = signature(shape, name, labels, &count);
            if (!label)
            {
                argument = 0;
                continue;
            }
            Reply *r = req->reply;
            Value *result = object(r), *signatures = array(r), *info = object(r), *parameters = array(r);
            string(info, r, "label", label);
            if (shape.meta)
            {
                put(info, r, "documentation", markup(r, shape.meta->docs));
            }
            for (size_t j = 0; j < count; ++j)
            {
                Value *param = object(r);
                string(param, r, "label", labels[j]);
                push(parameters, param);
            }
            put(info, r, "parameters", parameters);
            push(signatures, info);
            put(result, r, "signatures", signatures);
            integer(result, r, "activeSignature", 0);
            if (count)
            {
                integer(result, r, "activeParameter", argument < count ? argument : count - 1);
            }
            return result;
        }
        else if (!depth && t.kind == T_COMMA)
        {
            ++argument;
        }
        else if (!depth && t.kind == T_INVALID)
        {
            break;
        }
    }
    return NULL;
}

static void hint(Request *req, Value *out, size_t offset, const char *label, int kind)
{
    if (yyjson_mut_arr_size(out) >= 250)
    {
        return;
    }
    Value *item = object(req->reply);
    put(item, req->reply, "position", position(req->reply, req->server, req->doc, offset));
    string(item, req->reply, "label", label);
    integer(item, req->reply, "kind", kind);
    if (kind == 2)
    {
        put_bool(item, req->reply, "paddingRight", true);
    }
    push(out, item);
}

static void call_hints(Request *req, Value *out, Node *nodes, size_t start, size_t end, unsigned depth)
{
    if (depth > 256 || yyjson_mut_arr_size(out) >= 250)
    {
        return;
    }
    for (Node *n = nodes; n; n = n->next)
    {
        if (n->kind == N_CALL && n->body && n->left)
        {
            size_t offset = text_offset(req->doc, n->loc);
            if (offset >= start && offset <= end)
            {
                Shape fn = infer(req->server, req->doc, scope_at(req->doc, offset), n->left, 0);
                const char *labels[254];
                size_t argc;
                if (!fn.native && signature(fn, NULL, labels, &argc))
                {
                    size_t i = 0;
                    for (Node *arg = n->body; arg && i < argc; arg = arg->next, ++i)
                    {
                        if (arg->kind == N_SPREAD || !strncmp(labels[i], "...", 3))
                        {
                            break;
                        }
                        const char *label = labels[i];
                        size_t length = strcspn(label, " ?=");
                        size_t at = text_offset(req->doc,
                                                arg->left && arg->kind != N_UNARY ? arg->left->loc : arg->loc);
                        if (at < start || at > end ||
                            (arg->kind == N_NAME && strlen(arg->name) == length &&
                             !strncmp(arg->name, label, length)))
                        {
                            continue;
                        }
                        Buffer text = { 0 };
                        if (buf_format(&text, "%.*s:", (int)length, label))
                        {
                            hint(req, out, at, text.data, 2);
                        }
                    }
                }
            }
        }
        call_hints(req, out, n->left, start, end, depth + 1);
        call_hints(req, out, n->right, start, end, depth + 1);
        call_hints(req, out, n->body, start, end, depth + 1);
        call_hints(req, out, n->extra, start, end, depth + 1);
    }
}

Value *inlay_hints(Request *req)
{
    Value *out = array(req->reply);
    Document *doc = req->doc;
    Settings *settings = &req->server->settings;
    Json *r = get(req->params, "range");
    size_t start, end;
    if (!text_position(req->server, doc, get(r, "start"), &start) ||
        !text_position(req->server, doc, get(r, "end"), &end))
    {
        return out;
    }
    if (settings->parameter_hints)
    {
        call_hints(req, out, doc->tree, start, end, 0);
    }
    if (!settings->value_hints && !settings->return_hints && !settings->packed_hints)
    {
        return out;
    }
    for (size_t i = 0; i < doc->symbol_count; ++i)
    {
        Symbol *sym = doc->symbols + i;
        if (!sym->value || !sym->decl || sym->ambiguous)
        {
            continue;
        }
        size_t offset = text_offset(doc, sym->decl->loc);
        if (offset < start || offset > end)
        {
            continue;
        }
        Shape shape = infer(req->server, doc, sym->binding->owner, sym->value, 0);
        size_t at = offset + strlen(sym->binding->name);
        bool returns = shape.kind == SH_FUNCTION;
        if (returns && settings->return_hints)
        {
            shape = function_return(req->server, shape);
        }
        else if (returns || !settings->value_hints)
        {
            shape = (Shape){ 0 };
        }
        Buffer label = { 0 };
        if (shape.type && buf_format(&label, returns ? " → %s" : ": %s", shape.type))
        {
            hint(req, out, at, label.data, 1);
        }
        if (settings->packed_hints &&
            (sym->value->kind == N_DICT || (shape.kind == SH_LAYOUT && shape.doc == doc)))
        {
            Node *dict = sym->value->kind == N_DICT ? sym->value : shape.node;
            for (Node *entry = dict ? dict->body : NULL; entry; entry = entry->next)
            {
                if (entry->kind != N_ENTRY || !entry->right)
                {
                    continue;
                }
                Shape field = infer(req->server, doc, sym->binding->owner, entry->right, 0);
                const char *name = atom_text(entry->left->value);
                size_t field_offset = text_offset(doc, entry->loc);
                if (field.kind == SH_DESCRIPTOR && name && field_offset >= start && field_offset <= end)
                {
                    Buffer text = { 0 };
                    if (buf_format(&text, ": %s", field.type))
                    {
                        hint(req, out, field_offset + strlen(name), text.data, 1);
                    }
                }
            }
        }
    }
    return out;
}
