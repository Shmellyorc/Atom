#include "lsp.h"

static void error(Document *doc, Node *node, const char *message, const char *code)
{
    issue_add(doc, node->loc, message, code, 1, NULL);
}

static void check_layout(Server *s, Document *doc, Scope *scope, Shape value, Node *site, bool native)
{
    if (!value.kind)
    {
        return;
    }
    if (value.kind == SH_DESCRIPTOR)
    {
        if (!strcmp(value.type, "void") ||
            (native &&
             (strstr(value.type, "fixed") ||
              (!strstr(" i8 i16 i32 i64 u8 u16 u32 u64 f32 f64 bool char ptr cstring ", value.type)))))
        {
            error(doc,
                  site,
                  "This representation is invalid in the descriptor.",
                  native ? "ffiDescriptor" : "layout");
        }
        return;
    }
    if (value.kind == SH_DICT || value.kind == SH_LAYOUT)
    {
        for (Node *entry = value.node ? value.node->body : NULL; entry; entry = entry->next)
        {
            if (entry->kind != N_ENTRY)
            {
                if (entry->kind != N_SPREAD)
                {
                    error(doc, site, "Packed layouts require named fields.", "layout");
                }
                continue;
            }
            Shape field =
                infer(s, value.doc, scope_at(value.doc, text_offset(value.doc, entry->loc)), entry->right, 0);
            if (field.kind == SH_LITERAL || field.kind == SH_FUNCTION || field.kind == SH_MODULE)
            {
                error(doc,
                      value.doc == doc ? entry->right : site,
                      "Expected a packed representation descriptor.",
                      "layout");
            }
        }
    }
    else if (value.kind == SH_LITERAL || value.kind == SH_FUNCTION || value.kind == SH_MODULE)
    {
        error(doc, site, "Expected a representation descriptor.", native ? "ffiDescriptor" : "layout");
    }
    (void)scope;
}

static void check_call(Server *s, Document *doc, Scope *scope, Node *node)
{
    Shape callee = infer(s, doc, scope, node->left, 0);
    // Counts for arguments with statically known arity. A spread can supply
    // any number at runtime, and an unknown FFI parameter list proves nothing.
    if (callee.kind != SH_FUNCTION)
    {
        return;
    }
    if (callee.native)
    {
        Node *descriptors = callee.native->call->body->next->next;
        if (!descriptors || descriptors->kind != N_ARRAY)
        {
            return;
        }
        for (Node *part = descriptors->body; part; part = part->next)
        {
            if (part->kind == N_SPREAD)
            {
                return;
            }
        }
    }
    size_t args = 0;
    for (Node *a = node->body; a; a = a->next)
    {
        if (a->kind == N_SPREAD)
        {
            return;
        }
        ++args;
    }
    const char *labels[254];
    size_t count, min = 0;
    bool variadic = false;
    if (!signature(callee, NULL, labels, &count))
    {
        return;
    }
    for (size_t i = 0; i < count; ++i)
    {
        if (!strncmp(labels[i], "...", 3))
        {
            variadic = true;
        }
        else if (!strchr(labels[i], '?') && !strchr(labels[i], '='))
        {
            ++min;
        }
    }
    if (args < min || (!variadic && args > count))
    {
        Buffer message = { 0 };
        bool ok = variadic ? buf_format(&message, "Expected at least %zu arguments, received %zu.", min, args)
                  : min != count
                      ? buf_format(&message, "Expected %zu to %zu arguments, received %zu.", min, count, args)
                      : buf_format(&message, "Expected %zu arguments, received %zu.", count, args);
        if (ok)
        {
            issue_add(doc,
                      node->loc,
                      message.data,
                      "argumentCount",
                      1,
                      callee.doc == doc && callee.node ? callee.node : NULL);
        }
    }
    const Metadata *meta = callee.meta;
    if (!meta || !node->body)
    {
        return;
    }
    Node *first = node->body, *second = first->next, *third = second ? second->next : NULL;
    if ((!strcmp(meta->module, "binary") && !strcmp(meta->name, "layout")) ||
        (!*meta->module && !strcmp(meta->name, "create")))
    {
        Shape value = infer(s, doc, scope, first, 0);
        if (value.kind == SH_DICT || value.kind == SH_LAYOUT)
        {
            check_layout(s, doc, scope, value, first, false);
        }
    }
    bool bind = !strcmp(meta->module, "ffi") && !strcmp(meta->name, "bind");
    bool callback = !strcmp(meta->module, "ffi") && !strcmp(meta->name, "callback");
    Node *parameters = bind ? third : callback ? second : NULL;
    if (parameters && parameters->kind == N_ARRAY)
    {
        for (Node *arg = parameters->body; arg; arg = arg->next)
        {
            check_layout(s, doc, scope, infer(s, doc, scope, arg, 0), arg, true);
        }
    }
    else if (parameters && parameters->kind == N_VALUE)
    {
        error(doc, parameters, "Native parameters require a descriptor array.", "ffiDescriptor");
    }
    if (parameters && parameters->next)
    {
        Node *result = parameters->next;
        Shape value = infer(s, doc, scope, result, 0);
        if (value.kind != SH_DESCRIPTOR || strcmp(value.type, "void"))
        {
            check_layout(s, doc, scope, value, result, true);
        }
        Node *fixed = result->next;
        if (bind && fixed && fixed->kind == N_VALUE && parameters->kind == N_ARRAY)
        {
            size_t max = 0;
            for (Node *arg = parameters->body; arg; arg = arg->next)
            {
                if (arg->kind == N_SPREAD)
                {
                    return;
                }
                ++max;
            }
            if (fixed->value.type != ATOM_INT || fixed->value.as.integer <= 0 ||
                (uint64_t)fixed->value.as.integer >= max)
            {
                error(doc,
                      fixed,
                      "Invalid fixed parameter count for a variadic native binding.",
                      "ffiDescriptor");
            }
        }
    }
}

static void
inspect(Server *s, Document *doc, Scope *scope, Node *nodes, unsigned depth, bool in_loop, bool statements)
{
    if (depth > 256 || doc->issue_count >= LSP_MAX_ISSUES)
    {
        return;
    }
    bool dead = false;
    for (Node *n = nodes; n; n = n->next)
    {
        if (dead && s->settings.unreachable)
        {
            issue_add(doc, n->loc, "This statement is unreachable.", "unreachable", 2, NULL);
            dead = false;
        }
        switch (n->kind)
        {
        case N_FUNCTION:
            for (Node *p = n->left; p; p = p->next)
            {
                inspect(s, doc, n->scope, p->right, depth + 1, false, false);
            }
            inspect(s, doc, n->scope, n->body, depth + 1, false, true);
            continue;
        case N_USE:
            if (n->flag && doc->path && !module_document(s, doc, n))
            {
                error(doc, n, "Cannot resolve the imported Atom file.", "missingModule");
            }
            else if (!n->flag && !module_available(atom_text(n->value)))
            {
                error(doc,
                      n,
                      module_known(atom_text(n->value)) ? "This module is unavailable in this toolchain build."
                                                        : "Unknown standard library module.",
                      "missingModule");
            }
            break;
        case N_BREAK:
        case N_CONTINUE:
            if (!in_loop)
            {
                error(doc, n, "Loop control must appear inside a loop.", "controlFlow");
            }
            break;
        case N_YIELD:
            if (!scope || !scope->parent)
            {
                error(doc, n, "Yield requires a function body.", "controlFlow");
            }
            break;
        case N_CALL:
            check_call(s, doc, scope, n);
            break;
        case N_EXPR:
            if (s->settings.suspicious && n->left && (n->left->kind == N_VALUE || n->left->kind == N_NAME))
            {
                issue_add(doc, n->left->loc, "This expression discards its value.", "discardedValue", 2, NULL);
            }
            break;
        case N_BINARY:
            if (s->settings.operations && (n->op == T_SLASH || n->op == T_PERCENT) && n->right &&
                n->right->kind == N_VALUE &&
                ((n->right->value.type == ATOM_INT && n->right->value.as.integer == 0) ||
                 (n->right->value.type == ATOM_FLOAT && n->right->value.as.real == 0)))
            {
                issue_add(doc, n->right->loc, "The divisor is zero.", "zeroDivisor", 2, NULL);
            }
            break;
        default:
            break;
        }
        inspect(s, doc, scope, n->left, depth + 1, in_loop, false);
        inspect(s, doc, scope, n->right, depth + 1, in_loop, n->kind == N_TRY);
        bool block = n->kind == N_IF || n->kind == N_FOR || n->kind == N_WHILE || n->kind == N_TRY;
        inspect(s, doc, scope, n->body, depth + 1, in_loop || n->kind == N_WHILE || n->kind == N_FOR, block);
        inspect(s, doc, scope, n->extra, depth + 1, in_loop, block && n->kind != N_FOR);
        dead = statements && (n->kind == N_RETURN || n->kind == N_THROW ||
                              ((n->kind == N_BREAK || n->kind == N_CONTINUE) && in_loop));
    }
}

void semantic_diagnostics(Server *s, Document *doc)
{
    analyze(s, doc);
    if (doc->issue_count > doc->syntax_count)
    {
        memset(doc->issues + doc->syntax_count, 0, (doc->issue_count - doc->syntax_count) * sizeof(Issue));
        doc->issue_count = doc->syntax_count;
    }
    for (size_t i = 0; i < doc->occurrence_count; ++i)
    {
        Occurrence *occ = doc->occurrences + i;
        Node *n = occ->node;
        if (!occ->write && !n->binding && !descriptor(n->name) && !metadata_available(metadata("", n->name)) &&
            !doc->syntax_error)
        {
            error(doc, n, "Undefined identifier.", "undefinedName");
        }
    }
    if (!doc->syntax_error)
    {
        for (size_t i = 0; i < doc->symbol_count; ++i)
        {
            Symbol *sym = doc->symbols + i;
            if (!sym->decl)
            {
                continue;
            }
            Node *node = sym->decl;
            Location loc = sym->import ? node->name_loc : node->loc;
            if (!sym->reads && !sym->exported && *sym->binding->name != '_')
            {
                if (sym->import && s->settings.unused_imports)
                {
                    issue_add(doc, loc, "This import is unused.", "unusedImport", 2, NULL);
                }
                else if (!sym->import && !sym->parameter && sym->binding->owner->parent &&
                         s->settings.unused_locals)
                {
                    issue_add(doc, loc, "This local binding is unused.", "unusedLocal", 2, NULL);
                }
            }
            if (s->settings.shadow)
            {
                Symbol *outer =
                    symbol_for(doc, resolve_lookup(sym->binding->owner->parent, sym->binding->name));
                if (outer && outer->decl)
                {
                    issue_add(doc, loc, "This binding shadows an outer binding.", "shadowed", 2, outer->decl);
                }
            }
        }
    }
    inspect(s, doc, doc->scope, doc->tree, 0, false, true);
}

static Value *issue_range(Server *s, Reply *r, Document *doc, Location loc)
{
    size_t start = text_offset(doc, loc), end = start;
    size_t i = token_at(doc, start);
    if (i && doc->tokens.items[i - 1].text == doc->text + start)
    {
        end += token_length(doc->tokens.items[i - 1]);
    }
    if (start == end && end < doc->size && doc->text[end] != '\n')
    {
        uint32_t code;
        size_t width = utf8_read(doc->text + end, doc->size - end, &code);
        end += width ? width : 1;
    }
    return range(r, s, doc, start, end);
}

Value *diagnostics(Server *s, Reply *r, Document *doc)
{
    Value *out = array(r);
    if (!s->settings.diagnostics)
    {
        return out;
    }
    bool was_loading = doc->loading;
    doc->loading = true;
    semantic_diagnostics(s, doc);
    doc->loading = was_loading;
    for (size_t i = 0; i < doc->issue_count; ++i)
    {
        Issue issue = doc->issues[i];
        Value *item = object(r);
        put(item, r, "range", issue_range(s, r, doc, issue.loc));
        integer(item, r, "severity", issue.severity);
        string(item, r, "source", "atomls");
        string(item, r, "message", issue.message);
        string(item, r, "code", issue.code);
        if (s->diagnostic_tags && (!strncmp(issue.code, "unused", 6) || !strcmp(issue.code, "unreachable")))
        {
            Value *tags = array(r);
            push(tags, yyjson_mut_int(r, 1));
            put(item, r, "tags", tags);
        }
        if (s->related_diagnostics && issue.related)
        {
            Value *related = array(r), *detail = object(r), *where = object(r);
            string(where, r, "uri", doc->uri);
            Location loc = issue.related->kind == N_USE ? issue.related->name_loc : issue.related->loc;
            put(where, r, "range", issue_range(s, r, doc, loc));
            put(detail, r, "location", where);
            string(detail, r, "message", "Related declaration");
            push(related, detail);
            put(item, r, "relatedInformation", related);
        }
        push(out, item);
    }
    return out;
}

void publish_diagnostics(Server *s, Document *doc)
{
    if (!s->ready || s->shutdown)
    {
        return;
    }
    Reply *r = yyjson_mut_doc_new(NULL);
    if (!r)
    {
        return;
    }
    Value *params = object(r);
    string(params, r, "uri", doc->uri);
    if (doc->open && s->versioned_diagnostics)
    {
        integer(params, r, "version", doc->version);
    }
    put(params, r, "diagnostics", doc->open ? diagnostics(s, r, doc) : array(r));
    if (!newer_edits(s, doc))
    {
        notify(s, "textDocument/publishDiagnostics", r, params);
    }
    yyjson_mut_doc_free(r);
}
