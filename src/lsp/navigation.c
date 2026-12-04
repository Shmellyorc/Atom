#include "lsp.h"

typedef struct
{
    Document *doc;
    Symbol *symbol;
    Node *decl;
    size_t start, end;
    const char *name;
} Target;

static Location binding_location(Node *decl)
{
    return decl->kind == N_USE ? decl->name_loc : decl->loc;
}

static size_t target_length(Document *doc, Node *node, const char *name)
{
    size_t start = text_offset(doc, binding_location(node)), i = token_at(doc, start);
    if (i && doc->tokens.items[i - 1].text == doc->text + start && token_length(doc->tokens.items[i - 1]))
    {
        return token_length(doc->tokens.items[i - 1]);
    }
    return strlen(name);
}

static Target resolve_target(Request *req)
{
    Token token = request_token(req);
    Member m = member_at(req, token);
    if (m.doc && m.decl)
    {
        Symbol *sym = symbol_for(m.doc, m.decl->binding);
        size_t start = (size_t)(token.text - req->doc->text);
        return (Target){ m.doc, sym, m.decl, start, start + token.length, m.name };
    }
    Occurrence *occ = occurrence_at(req->doc, req->offset);
    if (!occ)
    {
        return (Target){ 0 };
    }
    Symbol *sym = symbol_for(req->doc, occ->node->binding);
    return sym && sym->decl ? (Target){ req->doc, sym, sym->decl, occ->start, occ->end, sym->binding->name }
                            : (Target){ 0 };
}

static Value *location(Request *req, Document *doc, size_t start, size_t end)
{
    Value *item = object(req->reply);
    string(item, req->reply, "uri", doc->uri);
    put(item, req->reply, "range", range(req->reply, req->server, doc, start, end));
    return item;
}

static bool valid_name(Server *s, const char *name)
{
    if (!name || !*name || strlen(name) > 1024 || metadata("", name) || descriptor(name))
    {
        return false;
    }
    AtomSource source = { "", name, strlen(name) };
    Tokens tokens = { 0 };
    return lex(&s->vm, &source, (Location){ 1, 1 }, false, &tokens) == ATOM_OK && tokens.count == 2 &&
           tokens.items[0].kind == T_ID && tokens.items[0].length == source.length;
}

static bool scope_contains(Scope *scope, Scope *owner)
{
    for (; scope; scope = scope->parent)
    {
        if (scope == owner)
        {
            return true;
        }
    }
    return false;
}

static bool conflicts(Document *doc, Symbol *symbol, const char *name)
{
    Binding *binding = symbol->binding;
    if (resolve_lookup(binding->owner, name))
    {
        return true;
    }
    for (size_t i = 0; i < doc->occurrence_count; ++i)
    {
        Occurrence *occ = doc->occurrences + i;
        if (!scope_contains(occ->scope, binding->owner))
        {
            continue;
        }
        if (occ->node->binding == binding && resolve_lookup(occ->scope, name))
        {
            return true;
        }
        if (!strcmp(occ->node->name, name))
        {
            return true;
        }
    }
    return false;
}

static Value *edit(Request *req, Document *doc, size_t start, size_t end, const char *text)
{
    Value *item = object(req->reply);
    put(item, req->reply, "range", range(req->reply, req->server, doc, start, end));
    string(item, req->reply, "newText", text);
    return item;
}

static void append_occurrence(
    Request *req, Value *out, Document *doc, Occurrence *occ, bool highlight, const char *rename, Target target)
{
    if (rename)
    {
        Node *n = occ->node;
        if (n->kind == N_USE && !n->flag)
        {
            size_t i = token_at(doc, occ->start);
            while (i > 1 && !token_length(doc->tokens.items[i - 2]))
            {
                --i;
            }
            if (i > 1 && doc->tokens.items[i - 2].kind == T_USE)
            {
                Buffer alias = { 0 };
                if (buf_format(&alias, " as %s", rename))
                {
                    push(out, edit(req, doc, occ->end, occ->end, alias.data));
                }
                return;
            }
        }
        push(out, edit(req, doc, occ->start, occ->end, rename));
    }
    else if (highlight)
    {
        Value *item = object(req->reply);
        put(item, req->reply, "range", range(req->reply, req->server, doc, occ->start, occ->end));
        integer(item, req->reply, "kind", occ->write || occ->node == target.decl ? 3 : 2);
        push(out, item);
    }
    else
    {
        push(out, location(req, doc, occ->start, occ->end));
    }
}

static bool unsafe_alias_use(Server *s, Document *doc, Document *origin)
{
    for (size_t i = 0; i < doc->symbol_count; ++i)
    {
        Symbol *sym = doc->symbols + i;
        if (!sym->import || !sym->import->flag || module_document(s, doc, sym->import) != origin)
        {
            continue;
        }
        if (doc->syntax_error)
        {
            return true;
        }
        for (size_t j = 0; j < doc->occurrence_count; ++j)
        {
            Occurrence *occ = doc->occurrences + j;
            if (occ->node->binding != sym->binding || occ->node == sym->decl)
            {
                continue;
            }
            size_t at = token_at(doc, occ->end - 1);
            if (at >= doc->tokens.count)
            {
                return true;
            }
            Token next = doc->tokens.items[at];
            if (next.kind != T_DOT && next.kind != T_OPTIONAL)
            {
                return true;
            }
            // The direct access must have a member token on this line.
            if (at + 1 >= doc->tokens.count ||
                (doc->tokens.items[at + 1].kind != T_ID && !keyword_doc(doc->tokens.items[at + 1].kind)))
            {
                return true;
            }
        }
    }
    return false;
}

static bool
member_occurrences(Request *req, Value *out, Document *doc, Target target, bool highlight, const char *rename)
{
    if (rename && unsafe_alias_use(req->server, doc, target.doc))
    {
        return false;
    }
    size_t n = strlen(target.name);
    Request lookup = *req;
    lookup.doc = doc;
    for (size_t i = 1; i < doc->tokens.count; ++i)
    {
        Token t = doc->tokens.items[i];
        TokenKind prev = doc->tokens.items[i - 1].kind;
        if ((prev != T_DOT && prev != T_OPTIONAL) || !token_length(t) || t.length != n ||
            memcmp(t.text, target.name, n))
        {
            continue;
        }
        Member m = member_at(&lookup, t);
        if (m.doc != target.doc || m.decl != target.decl)
        {
            continue;
        }
        size_t start = (size_t)(t.text - doc->text);
        if (rename)
        {
            push(out, edit(req, doc, start, start + n, rename));
        }
        else if (highlight)
        {
            Value *item = object(req->reply);
            put(item, req->reply, "range", range(req->reply, req->server, doc, start, start + n));
            integer(item, req->reply, "kind", 2);
            push(out, item);
        }
        else
        {
            push(out, location(req, doc, start, start + n));
        }
    }
    return true;
}

static bool doc_has_export(Document *doc, const char *name)
{
    for (size_t i = 0; i < doc->symbol_count; ++i)
    {
        if (doc->symbols[i].exported && !strcmp(doc->symbols[i].binding->name, name))
        {
            return true;
        }
    }
    return false;
}

static Value *rename_error(Request *req, const char *message)
{
    req->error = message;
    req->error_code = -32803;
    return NULL;
}

Value *navigation(Request *req, const char *method)
{
    Target target = resolve_target(req);
    Reply *r = req->reply;
    bool prepare = !strcmp(method, "prepareRename"), rename = !strcmp(method, "rename");
    bool highlight = !strcmp(method, "documentHighlight");
    bool refs = !strcmp(method, "references");
    Value *out = array(r);
    if (!target.doc)
    {
        return rename ? rename_error(req, "Select an Atom binding to rename.") : NULL;
    }
    if (prepare || rename)
    {
        if (!target.symbol || (target.symbol->exported && !workspace_index_complete(req->server)))
        {
            return rename_error(
                req,
                "Renaming this symbol requires a lexical binding and a complete workspace index for exports.");
        }
        if (target.doc->syntax_error)
        {
            return rename_error(req, "Resolve syntax errors in the declaring document before renaming.");
        }
    }
    size_t decl = text_offset(target.doc, binding_location(target.decl));
    if (prepare)
    {
        Value *result = object(r);
        put(result, r, "range", range(r, req->server, req->doc, target.start, target.end));
        string(result, r, "placeholder", target.name);
        return result;
    }
    if (!rename && !refs && !highlight)
    {
        if (target.decl->kind == N_USE && target.decl->flag && !strcmp(method, "definition"))
        {
            Document *import = module_document(req->server, target.doc, target.decl);
            if (import)
            {
                return location(req, import, 0, 0);
            }
        }
        return location(req, target.doc, decl, decl + target_length(target.doc, target.decl, target.name));
    }
    const char *new_name = rename ? field(req->params, "newName") : NULL;
    if (rename && !valid_name(req->server, new_name))
    {
        return rename_error(req, "Enter an available Atom identifier.");
    }
    Value *changes = rename ? (req->server->document_changes ? array(r) : object(r)) : NULL;
    bool unchanged = rename && !strcmp(new_name, target.name);
    if (rename && !unchanged &&
        (conflicts(target.doc, target.symbol, new_name) ||
         (target.symbol->exported && doc_has_export(target.doc, new_name))))
    {
        return rename_error(req, "The new name would conflict with an existing binding.");
    }
    bool include_decl =
        highlight || rename || yyjson_get_bool(get(get(req->params, "context"), "includeDeclaration"));
    bool exported = target.symbol && target.symbol->exported;
    Document *docs[LSP_MAX_DOCUMENTS];
    size_t count = 0;
    if (highlight)
    {
        docs[count++] = req->doc;
    }
    else if (exported)
    {
        count = req->server->doc_count;
        if (count)
        {
            memcpy(docs, req->server->docs, count * sizeof(*docs));
        }
    }
    else
    {
        docs[count++] = target.doc;
    }
    for (size_t i = 0; i < count && !unchanged; ++i)
    {
        if (cancelled(req->server, req->id))
        {
            break;
        }
        Document *doc = docs[i];
        if (!doc->text)
        {
            continue;
        }
        analyze(req->server, doc);
        Value *items = rename ? array(r) : out;
        if (doc == target.doc && target.symbol)
        {
            for (size_t j = 0; j < doc->occurrence_count; ++j)
            {
                Occurrence *occ = doc->occurrences + j;
                if (occ->node->binding == target.symbol->binding && (include_decl || occ->node != target.decl))
                {
                    append_occurrence(req, items, doc, occ, highlight, new_name, target);
                }
            }
        }
        else if (doc == target.doc && include_decl)
        {
            size_t end = decl + target_length(doc, target.decl, target.name);
            if (!highlight)
            {
                push(items, location(req, doc, decl, end));
            }
        }
        if ((exported || !target.symbol) && !member_occurrences(req, items, doc, target, highlight, new_name))
        {
            return rename_error(req,
                                "An importing document contains dynamic access or incomplete syntax. Resolve "
                                "it before renaming this export.");
        }
        if (rename && yyjson_mut_arr_size(items))
        {
            if (doc->syntax_error)
            {
                return rename_error(
                    req, "Resolve syntax errors in importing documents before renaming this export.");
            }
            if (req->server->document_changes)
            {
                Value *item = object(r), *text_document = object(r);
                string(text_document, r, "uri", doc->uri);
                if (doc->open)
                {
                    integer(text_document, r, "version", doc->version);
                }
                else
                {
                    put(text_document, r, "version", yyjson_mut_null(r));
                }
                put(item, r, "textDocument", text_document);
                put(item, r, "edits", items);
                push(changes, item);
            }
            else
            {
                yyjson_mut_obj_add(changes, yyjson_mut_strcpy(r, doc->uri), items);
            }
        }
    }
    if (!rename)
    {
        return out;
    }
    Value *result = object(r);
    put(result, r, req->server->document_changes ? "documentChanges" : "changes", changes);
    return result;
}

static int symbol_kind(Shape shape, Symbol *sym)
{
    if (shape.kind == SH_FUNCTION)
    {
        return shape.receiver ? 6 : 12;
    }
    if (shape.kind == SH_MODULE)
    {
        return 2;
    }
    if (shape.kind == SH_LAYOUT || shape.kind == SH_PACKED)
    {
        return 23;
    }
    if (sym && sym->binding->constant)
    {
        return 14;
    }
    return sym ? 13 : 7;
}

static Value *symbol_item(Request *req,
                          Document *doc,
                          Node *decl,
                          const char *name,
                          int kind,
                          const char *detail,
                          size_t extent,
                          bool hierarchical)
{
    Reply *r = req->reply;
    Value *item = object(r);
    size_t start = text_offset(doc, binding_location(decl));
    size_t end = start + target_length(doc, decl, name);
    string(item, r, "name", name);
    integer(item, r, "kind", kind);
    if (hierarchical)
    {
        string(item, r, "detail", detail);
        put(item, r, "range", range(r, req->server, doc, start, extent > end ? extent : end));
        put(item, r, "selectionRange", range(r, req->server, doc, start, end));
    }
    else
    {
        put(item, r, "location", location(req, doc, start, end));
    }
    return item;
}

static void list_symbols(
    Request *req, Document *doc, Scope *owner, Value *out, const char *query, bool hierarchical, unsigned depth)
{
    if (depth > 32)
    {
        return;
    }
    for (size_t i = 0; i < doc->occurrence_count && yyjson_mut_arr_size(out) < 500; ++i)
    {
        Occurrence *occ = doc->occurrences + i;
        if (!occ->write || (owner && occ->scope != owner))
        {
            continue;
        }
        Symbol *sym = symbol_for(doc, occ->node->binding);
        if (!sym || sym->parameter || sym->decl != occ->node)
        {
            continue;
        }
        const char *name = sym->binding->name;
        if (query && !strstr(name, query))
        {
            continue;
        }
        Node alias = { .kind = N_NAME, .name = name, .binding = sym->binding };
        Shape shape = infer(req->server, doc, occ->scope, &alias, 0);
        size_t extent = occ->end;
        if (shape.kind == SH_FUNCTION && shape.doc == doc && shape.node)
        {
            extent = text_offset(doc, shape.node->end);
        }
        if (shape.kind == SH_DICT && shape.doc == doc && shape.node)
        {
            TokenKind stack[128];
            size_t level = 0;
            for (size_t j = token_at(doc, text_offset(doc, shape.node->loc)) - 1; j < doc->tokens.count; ++j)
            {
                Token t = doc->tokens.items[j];
                if (t.kind == T_LC || t.kind == T_LB || t.kind == T_LP)
                {
                    if (level == 128)
                    {
                        break;
                    }
                    stack[level++] = t.kind;
                }
                else if (t.kind == T_RC || t.kind == T_RB || t.kind == T_RP)
                {
                    if (!level || stack[level - 1] + 1 != t.kind)
                    {
                        break;
                    }
                    if (!--level)
                    {
                        extent = (size_t)(t.text - doc->text) + t.length;
                        break;
                    }
                }
            }
        }
        Value *item = symbol_item(req,
                                  doc,
                                  sym->decl,
                                  name,
                                  symbol_kind(shape, sym),
                                  sym->exported ? "export" : shape.type,
                                  extent,
                                  hierarchical);
        Value *children = hierarchical ? array(req->reply) : NULL;
        if (children && shape.kind == SH_FUNCTION && shape.node && shape.doc == doc && shape.node->scope &&
            sym->value == shape.node)
        {
            list_symbols(req, doc, shape.node->scope, children, NULL, true, depth + 1);
        }
        if (children && shape.kind == SH_DICT && shape.doc == doc && sym->value == shape.node)
        {
            Member fields[64];
            size_t n = members(req->server, shape, fields, 64, 0);
            for (size_t j = 0; j < n; ++j)
            {
                if (fields[j].shape.kind == SH_FUNCTION)
                {
                    push(children,
                         symbol_item(req,
                                     doc,
                                     fields[j].decl,
                                     fields[j].name,
                                     symbol_kind(fields[j].shape, NULL),
                                     "dictionary method",
                                     extent,
                                     true));
                }
            }
        }
        if (children && yyjson_mut_arr_size(children))
        {
            put(item, req->reply, "children", children);
        }
        push(out, item);
    }
}

Value *document_symbols(Request *req)
{
    Value *out = array(req->reply);
    list_symbols(req,
                 req->doc,
                 req->server->hierarchical_symbols ? req->doc->scope : NULL,
                 out,
                 NULL,
                 req->server->hierarchical_symbols,
                 0);
    return out;
}

Value *workspace_symbols(Request *req)
{
    Value *out = array(req->reply);
    const char *query = field(req->params, "query");
    size_t count = req->server->doc_count;
    if (!query || !count)
    {
        return out;
    }
    Document *docs[LSP_MAX_DOCUMENTS];
    memcpy(docs, req->server->docs, count * sizeof(*docs));
    for (size_t i = 0; i < count && yyjson_mut_arr_size(out) < 500; ++i)
    {
        if (cancelled(req->server, req->id))
        {
            break;
        }
        Document *doc = docs[i];
        if (!doc->text || (!doc->open && !workspace_indexed(req->server, doc->path)))
        {
            continue;
        }
        analyze(req->server, doc);
        if (doc->scope)
        {
            list_symbols(req, doc, doc->scope, out, query, false, 0);
        }
    }
    return out;
}
