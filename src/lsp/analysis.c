#include "lsp.h"
#include <stdlib.h>

void issue_add(
    Document *doc, Location loc, const char *message, const char *code, unsigned severity, const Node *related)
{
    if (doc->issue_count >= LSP_MAX_ISSUES)
    {
        return;
    }
    if (doc->issue_count)
    {
        Issue last = doc->issues[doc->issue_count - 1];
        if (last.loc.line == loc.line && last.loc.column == loc.column && !strcmp(last.message, message))
        {
            return;
        }
    }
    if (mem_grow((void **)&doc->issues, &doc->issue_capacity, doc->issue_count + 1, sizeof(Issue), false))
    {
        doc->issues[doc->issue_count++] = (Issue){ message, code, loc, severity, related };
    }
}

static void syntax_issue(void *context, Location loc, const char *message)
{
    Document *doc = context;
    doc->syntax_error = true;
    issue_add(doc, loc, message, "syntax", 1, NULL);
}

static void binding_issue(void *context, Location loc, const char *message)
{
    issue_add(context, loc, message, "binding", 1, NULL);
}

static int compare_bindings(const void *left, const void *right)
{
    uintptr_t a = (uintptr_t)((const Symbol *)left)->binding;
    uintptr_t b = (uintptr_t)((const Symbol *)right)->binding;
    return (a > b) - (a < b);
}

Symbol *symbol_for(Document *doc, Binding *binding)
{
    if (!binding || !doc->symbol_count)
    {
        return NULL;
    }
    Symbol key = { .binding = binding };
    return bsearch(&key, doc->symbols, doc->symbol_count, sizeof(Symbol), compare_bindings);
}

static void record_scope(Document *doc, Scope *scope, Node *function)
{
    if (!scope)
    {
        return;
    }
    size_t start = function ? text_offset(doc, function->loc) : 0;
    size_t end = function ? text_offset(doc, function->end) : doc->size + 1;
    if (function && (end <= start || end == doc->size))
    {
        end = doc->size + 1;
    }
    if (mem_grow((void **)&doc->regions, &doc->region_capacity, doc->region_count + 1, sizeof(Region), false))
    {
        doc->regions[doc->region_count++] = (Region){ scope, function, start, end };
    }
    if (!mem_grow((void **)&doc->symbols,
                  &doc->symbol_capacity,
                  doc->symbol_count + scope->local_count,
                  sizeof(Symbol),
                  false))
    {
        return;
    }
    for (unsigned i = 0; i < scope->local_count; ++i)
    {
        doc->symbols[doc->symbol_count++] = (Symbol){ .binding = scope->locals[i] };
    }
}

static void gather_scopes(Document *doc, Node *nodes, unsigned depth)
{
    if (depth > 256)
    {
        return;
    }
    for (Node *n = nodes; n; n = n->next)
    {
        if (n->kind == N_FUNCTION)
        {
            record_scope(doc, n->scope, n);
        }
        gather_scopes(doc, n->left, depth + 1);
        gather_scopes(doc, n->right, depth + 1);
        gather_scopes(doc, n->body, depth + 1);
        gather_scopes(doc, n->extra, depth + 1);
    }
}

Scope *scope_at(Document *doc, size_t offset)
{
    Scope *scope = doc->scope;
    for (size_t i = doc->region_count; i-- > 0;)
    {
        if (doc->regions[i].start <= offset && offset < doc->regions[i].end)
        {
            return doc->regions[i].scope;
        }
    }
    return scope;
}

static Location name_location(Node *n)
{
    return n->kind == N_USE ? n->name_loc : n->loc;
}

static void record(Document *doc, Scope *scope, Node *n, bool write)
{
    if (!n || !n->name)
    {
        return;
    }
    size_t start = text_offset(doc, name_location(n));
    size_t length = strlen(n->name);
    if (length > doc->size - start || memcmp(doc->text + start, n->name, length))
    {
        return;
    }
    if (mem_grow((void **)&doc->occurrences,
                 &doc->occurrence_capacity,
                 doc->occurrence_count + 1,
                 sizeof(Occurrence),
                 false))
    {
        doc->occurrences[doc->occurrence_count++] = (Occurrence){ n, scope, start, start + length, write };
    }
    Symbol *symbol = symbol_for(doc, n->binding);
    if (symbol && !write)
    {
        ++symbol->reads;
    }
}

static void target(Document *doc, Scope *scope, Node *n, Node *value, bool exported, bool parameter);

static void index_nodes(Document *doc, Scope *scope, Node *n, unsigned depth, bool exported)
{
    if (depth > 256)
    {
        return;
    }
    for (; n; n = n->next)
    {
        switch (n->kind)
        {
        case N_NAME:
            record(doc, scope, n, false);
            break;
        case N_ASSIGN:
        case N_CONST:
        case N_BIND_FUNCTION:
            if (n->left && (n->left->kind == N_MEMBER || n->left->kind == N_INDEX))
            {
                index_nodes(doc, scope, n->left, depth + 1, false);
            }
            else
            {
                target(doc,
                       scope,
                       n->left,
                       n->op == T_ASSIGN || n->kind != N_ASSIGN ? n->right : NULL,
                       exported,
                       false);
            }
            index_nodes(doc, scope, n->right, depth + 1, false);
            break;
        case N_EXPORT:
            index_nodes(doc, scope, n->left, depth + 1, true);
            break;
        case N_USE:
            target(doc, scope, n, NULL, false, false);
            break;
        case N_FUNCTION:
            for (Node *p = n->left; p; p = p->next)
            {
                target(doc, n->scope, p, p->right, false, true);
                index_nodes(doc, n->scope, p->right, depth + 1, false);
            }
            index_nodes(doc, n->scope, n->body, depth + 1, false);
            break;
        case N_DICT:
            index_nodes(doc, scope, n->body, depth + 1, false);
            for (Node *item = n->body; item; item = item->next)
            {
                Node *fn = item->kind == N_ENTRY ? item->right : NULL;
                if (fn && fn->kind == N_FUNCTION && fn->left && !fn->left->flag && !fn->left->right &&
                    !strcmp(fn->left->name, "self"))
                {
                    Symbol *self = symbol_for(doc, fn->left->binding);
                    if (self)
                    {
                        self->receiver = n;
                    }
                }
            }
            break;
        case N_FOR:
        case N_TRY:
            target(doc, scope, n->left, NULL, false, false);
            if (n->kind == N_FOR)
            {
                target(doc, scope, n->extra, NULL, false, false);
            }
            else
            {
                index_nodes(doc, scope, n->extra, depth + 1, false);
            }
            index_nodes(doc, scope, n->right, depth + 1, false);
            index_nodes(doc, scope, n->body, depth + 1, false);
            break;
        default:
            index_nodes(doc, scope, n->left, depth + 1, false);
            index_nodes(doc, scope, n->right, depth + 1, false);
            index_nodes(doc, scope, n->body, depth + 1, false);
            index_nodes(doc, scope, n->extra, depth + 1, false);
            break;
        }
    }
}

static void target(Document *doc, Scope *scope, Node *n, Node *value, bool exported, bool parameter)
{
    if (!n)
    {
        return;
    }
    if (n->kind == N_ARRAY || n->kind == N_DICT)
    {
        for (Node *part = n->body; part; part = part->next)
        {
            if (part->kind == N_NAME || (part->kind == N_SPREAD && part->left && part->left->kind == N_NAME))
            {
                target(doc, scope, part->kind == N_SPREAD ? part->left : part, NULL, false, false);
            }
        }
        return;
    }
    if (n->kind != N_NAME && n->kind != N_USE)
    {
        return;
    }
    record(doc, scope, n, true);
    Symbol *symbol = symbol_for(doc, n->binding);
    if (!symbol)
    {
        return;
    }
    symbol->exported |= exported;
    if (symbol->decl && symbol->decl != n)
    {
        symbol->ambiguous = true;
        if (value && symbol->alternative_count < 3)
        {
            symbol->alternatives[symbol->alternative_count++] = value;
        }
        else
        {
            symbol->unknown_assignment = true;
        }
        return;
    }
    symbol->decl = n;
    symbol->value = value;
    symbol->parameter = parameter;
    if (n->kind == N_USE)
    {
        symbol->import = n;
    }
}

static int compare_occurrences(const void *left, const void *right)
{
    size_t a = ((const Occurrence *)left)->start, b = ((const Occurrence *)right)->start;
    return (a > b) - (a < b);
}

static int compare_member_writes(const void *left, const void *right)
{
    const MemberWrite *a = left, *b = right;
    int name = strcmp(a->name, b->name);
    return name ? name : (a->offset > b->offset) - (a->offset < b->offset);
}

static void collect_member_writes(Document *doc)
{
    for (size_t i = 0; i < doc->region_count; ++i)
    {
        Region *region = doc->regions + i;
        Node *body = region->function ? region->function->body : doc->tree;
        for (Node *n = body; n; n = n->next)
        {
            Node *access = n->left;
            if (n->kind != N_ASSIGN || !access || (access->kind != N_MEMBER && access->kind != N_INDEX) ||
                !access->left || access->left->kind != N_NAME || !access->right ||
                access->right->kind != N_VALUE)
            {
                continue;
            }
            Symbol *sym = symbol_for(doc, access->left->binding);
            const char *name = atom_text(access->right->value);
            if (!sym || sym->binding->owner != region->scope || sym->ambiguous || !sym->value ||
                sym->value->kind != N_DICT || !name)
            {
                continue;
            }
            if (mem_grow((void **)&sym->writes,
                         &sym->write_capacity,
                         sym->write_count + 1,
                         sizeof(MemberWrite),
                         false))
            {
                // A read in the assignment's right-hand side still sees the old member.
                size_t after = n->next ? text_offset(doc, n->next->loc) : region->end - 1;
                sym->writes[sym->write_count++] =
                    (MemberWrite){ name, access->right, n->op == T_ASSIGN ? n->right : NULL, after };
            }
        }
    }
    for (size_t i = 0; i < doc->symbol_count; ++i)
    {
        Symbol *sym = doc->symbols + i;
        if (sym->write_count > 1)
        {
            qsort(sym->writes, sym->write_count, sizeof(MemberWrite), compare_member_writes);
        }
    }
}

Occurrence *occurrence_at(Document *doc, size_t offset)
{
    size_t lo = 0, hi = doc->occurrence_count;
    while (lo < hi)
    {
        size_t mid = lo + (hi - lo) / 2;
        if (doc->occurrences[mid].start <= offset)
        {
            lo = mid + 1;
        }
        else
        {
            hi = mid;
        }
    }
    if (!lo)
    {
        return NULL;
    }
    Occurrence *found = &doc->occurrences[lo - 1];
    return offset <= found->end ? found : NULL;
}

static void collect_bindings(Server *s, Document *doc, Node *nodes, unsigned depth)
{
    if (depth > 256 || doc->native_count >= 1024)
    {
        return;
    }
    for (Node *n = nodes; n; n = n->next)
    {
        Node *callee = n->left;
        if (n->kind == N_CALL && callee && callee->kind == N_MEMBER && callee->right && callee->left &&
            callee->left->kind == N_NAME && callee->left->binding)
        {
            const char *method = atom_text(callee->right->value);
            Symbol *sym = symbol_for(doc, callee->left->binding);
            const char *module =
                sym && sym->import && !sym->import->flag ? atom_text(sym->import->value) : NULL;
            Node *first = n->body, *second = first ? first->next : NULL;
            if (method && module && !strcmp(module, "ffi") && second)
            {
                if (!strcmp(method, "bind"))
                {
                    const char *name = second->kind == N_VALUE ? atom_text(second->value) : NULL;
                    if (mem_grow((void **)&doc->natives,
                                 &doc->native_capacity,
                                 doc->native_count + 1,
                                 sizeof(NativeBinding),
                                 false))
                    {
                        doc->natives[doc->native_count++] =
                            (NativeBinding){ first, n, scope_at(doc, text_offset(doc, n->loc)), name };
                    }
                }
                else if (!strcmp(method, "callback") && second->kind == N_ARRAY)
                {
                    Symbol *callback = first->kind == N_NAME ? symbol_for(doc, first->binding) : NULL;
                    Node *fn = callback && !callback->ambiguous ? callback->value : first;
                    if (fn && fn->kind == N_FUNCTION)
                    {
                        Node *param = fn->left, *arg = second->body;
                        for (; param && arg; param = param->next, arg = arg->next)
                        {
                            if (param->flag || arg->kind == N_SPREAD)
                            {
                                break;
                            }
                            Symbol *binding = symbol_for(doc, param->binding);
                            if (!binding || arg->kind != N_NAME || arg->binding || !descriptor(arg->name))
                            {
                                continue;
                            }
                            if (binding->native_type && strcmp(binding->native_type, arg->name))
                            {
                                binding->unknown_assignment = true;
                            }
                            else
                            {
                                binding->native_type = arg->name;
                            }
                        }
                    }
                }
            }
        }
        collect_bindings(s, doc, n->left, depth + 1);
        collect_bindings(s, doc, n->right, depth + 1);
        collect_bindings(s, doc, n->body, depth + 1);
        collect_bindings(s, doc, n->extra, depth + 1);
    }
}

void analyze(Server *s, Document *doc)
{
    if (!doc || !doc->text || doc->analyzed)
    {
        return;
    }
    doc->analyzed = true;
    doc->tokens = (Tokens){ 0 };
    doc->tree = NULL;
    doc->scope = NULL;
    doc->syntax_error = false;
    doc->issue_count = doc->symbol_count = doc->occurrence_count = doc->region_count = doc->native_count = 0;
    if (doc->issues)
    {
        memset(doc->issues, 0, doc->issue_capacity * sizeof(Issue));
    }
    if (doc->symbols)
    {
        memset(doc->symbols, 0, doc->symbol_capacity * sizeof(Symbol));
    }
    if (doc->occurrences)
    {
        memset(doc->occurrences, 0, doc->occurrence_capacity * sizeof(Occurrence));
    }
    if (doc->regions)
    {
        memset(doc->regions, 0, doc->region_capacity * sizeof(Region));
    }
    if (doc->natives)
    {
        memset(doc->natives, 0, doc->native_capacity * sizeof(NativeBinding));
    }
    if (doc->dependencies)
    {
        memset(doc->dependencies, 0, doc->dependency_capacity * sizeof(Document *));
    }
    doc->dependency_count = 0;
    AtomSource source = { doc->path ? doc->path : doc->uri, doc->text, doc->size };
    AtomStatus status =
        parse_editor(&s->vm, &source, &doc->tokens, &doc->tree, (SourceIssue){ syntax_issue, doc });
    if (status == ATOM_OK || status == ATOM_SYNTAX_ERROR)
    {
        ProgramData program = { .filename = source.filename };
        Compiler compiler = { .vm = &s->vm, .program = &program, .issue = { binding_issue, doc } };
        doc->scope = resolve(&compiler, NULL, NULL, doc->tree);
        record_scope(doc, doc->scope, NULL);
        gather_scopes(doc, doc->tree, 0);
        if (doc->symbol_count)
        {
            qsort(doc->symbols, doc->symbol_count, sizeof(Symbol), compare_bindings);
        }
        index_nodes(doc, doc->scope, doc->tree, 0, false);
        collect_member_writes(doc);
        if (doc->occurrence_count)
        {
            qsort(doc->occurrences, doc->occurrence_count, sizeof(Occurrence), compare_occurrences);
        }
        collect_bindings(s, doc, doc->tree, 0);
    }
    doc->syntax_count = doc->issue_count;
}

static Location scalar_location(Document *doc, size_t offset)
{
    size_t line = text_line(doc, offset);
    unsigned col = 1;
    for (size_t i = doc->lines[line]; i < offset; ++i)
    {
        col += ((unsigned char)doc->text[i] & 0xc0) != 0x80;
    }
    return (Location){ (uint32_t)line + 1, col };
}

static bool interpolation_span(Token token, size_t cursor, size_t *start, size_t *end)
{
    size_t width =
        token.kind == T_MULTILINE || (token.length >= 3 && token.text[1] == '\'' && token.text[2] == '\'') ? 3
                                                                                                           : 1;
    if (token.length < width || cursor < width || cursor > token.length)
    {
        return false;
    }
    size_t limit = token.kind == T_INVALID ? token.length : token.length - width;
    if (cursor > limit)
    {
        return false;
    }
    for (size_t at = width; at < cursor && at < limit; ++at)
    {
        if (token.text[at] == '\\')
        {
            ++at;
            continue;
        }
        if (token.text[at] != '{')
        {
            continue;
        }
        size_t close = interpolation_end(token.text, at + 1, limit, 0);
        if (cursor <= close)
        {
            *start = at + 1;
            *end = close;
            return true;
        }
        at = close;
    }
    return false;
}

bool interpolation_tokens(Server *s, Document *doc, size_t offset, Tokens *out)
{
    size_t i = token_at(doc, offset);
    while (i)
    {
        Token t = doc->tokens.items[--i];
        if (!token_length(t))
        {
            continue;
        }
        size_t begin = (size_t)(t.text - doc->text);
        if (offset - begin > t.length)
        {
            return false;
        }
        if (t.kind != T_QUOTE && t.kind != T_MULTILINE && (t.kind != T_INVALID || *t.text != '\''))
        {
            return false;
        }
        size_t start, end;
        if (!interpolation_span(t, offset - begin, &start, &end) || end - start > 16384)
        {
            return false;
        }
        AtomSource source = { doc->uri, t.text + start, end - start };
        return lex(&s->vm, &source, scalar_location(doc, begin + start), false, out) == ATOM_OK;
    }
    return false;
}

Node *expression_before(Server *s, Document *doc, size_t before)
{
    if (!before || !doc->tokens.count)
    {
        return NULL;
    }
    while (before && (doc->text[before - 1] == ' ' || doc->text[before - 1] == '\t'))
    {
        --before;
    }
    Tokens tokens = { 0 };
    if (!interpolation_tokens(s, doc, before, &tokens))
    {
        tokens = doc->tokens;
    }
    size_t end = before, i = tokens_at(doc, tokens, before - (before != 0));
    size_t start = before;
    unsigned nesting = 0, scanned = 0;
    while (i && scanned++ < 256)
    {
        Token t = tokens.items[--i];
        size_t at = (size_t)(t.text - doc->text);
        if (i == 0 && at == end)
        {
            return NULL;
        }
        switch (t.kind)
        {
        case T_RP:
        case T_RB:
        case T_RC:
            ++nesting;
            break;
        case T_LP:
        case T_LB:
        case T_LC:
            if (!nesting)
            {
                goto done;
            }
            --nesting;
            break;
        case T_INDENT:
        case T_DEDENT:
        case T_NEWLINE:
        case T_COMMA:
            if (!nesting)
            {
                goto done;
            }
            continue;
        case T_ID:
        case T_INT:
        case T_FLOAT:
        case T_QUOTE:
        case T_MULTILINE:
        case T_NULL:
        case T_TRUE:
        case T_FALSE:
        case T_DOT:
        case T_OPTIONAL:
            break;
        default:
            if (!nesting)
            {
                if (t.kind >= T_CONST && t.kind <= T_NOT && i &&
                    (tokens.items[i - 1].kind == T_DOT || tokens.items[i - 1].kind == T_OPTIONAL))
                {
                    break;
                }
                goto done;
            }
            break;
        }
        start = at;
    }
done:
    if (nesting || start >= end || end - start > 16384)
    {
        return NULL;
    }
    AtomSource source = { doc->uri, doc->text + start, end - start };
    Parser p = { .vm = &s->vm, .filename = source.filename };
    if (lex(&s->vm, &source, scalar_location(doc, start), false, &p.tokens) != ATOM_OK)
    {
        return NULL;
    }
    Node *node = expression(&p, 1);
    return p.status == ATOM_OK && current(&p).kind == T_EOF ? node : NULL;
}
