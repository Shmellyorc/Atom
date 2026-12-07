#include "lsp.h"

static Shape shaped(Document *doc, Node *node, ShapeKind kind, const char *type)
{
    return (Shape){ .kind = kind, .doc = doc, .node = node, .type = type };
}

static Shape binding_value(Server *s, Document *doc, Symbol *sym, unsigned depth)
{
    if (!sym || depth > LSP_INFERENCE_DEPTH)
    {
        return (Shape){ 0 };
    }
    if (sym->import)
    {
        if (!sym->import->flag)
        {
            return (Shape){ .kind = SH_MODULE, .type = "module", .module = atom_text(sym->import->value) };
        }
        Document *other = module_document(s, doc, sym->import);
        return shaped(other, NULL, SH_MODULE, "module");
    }
    if (sym->receiver)
    {
        return shaped(doc, sym->receiver, SH_DICT, "dict");
    }
    if (sym->unknown_assignment)
    {
        return (Shape){ 0 };
    }
    if (sym->parameter)
    {
        return sym->native_type ? shaped(doc, sym->decl, SH_LITERAL, sym->native_type) : (Shape){ 0 };
    }
    Shape result = infer(s, doc, sym->binding->owner, sym->value, depth + 1);
    if (sym->ambiguous)
    {
        if (result.kind != SH_DICT && result.kind != SH_PACKED && result.kind != SH_LAYOUT)
        {
            return (Shape){ 0 };
        }
        Shape choices[4] = { result };
        for (unsigned i = 0; i < sym->alternative_count; ++i)
        {
            Shape other = infer(s, doc, sym->binding->owner, sym->alternatives[i], depth + 1);
            if (other.kind != result.kind)
            {
                return (Shape){ 0 };
            }
            choices[i + 1] = other;
        }
        Shape *variants = mem_alloc((sym->alternative_count + 1) * sizeof(*variants));
        if (!variants)
        {
            return (Shape){ 0 };
        }
        memcpy(variants, choices, (sym->alternative_count + 1) * sizeof(*variants));
        return (Shape){ .kind = SH_UNION,
                        .type = result.type,
                        .variants = variants,
                        .variant_count = sym->alternative_count + 1 };
    }
    if (result.kind == SH_NATIVE && !result.native)
    {
        result.binding = sym->binding;
    }
    return result;
}

static Shape exported_shape(Server *s, Document *doc, Symbol *sym, unsigned depth)
{
    if (!sym || s->inference_count == LSP_INFERENCE_DEPTH)
    {
        return (Shape){ 0 };
    }
    for (unsigned i = 0; i < s->inference_count; ++i)
    {
        if (s->inference_bindings[i] == sym->binding)
        {
            return (Shape){ 0 };
        }
    }
    s->inference_bindings[s->inference_count++] = sym->binding;
    Shape shape = binding_value(s, doc, sym, depth);
    s->inference_bindings[--s->inference_count] = NULL;
    return shape;
}

static Shape meta_shape(const Metadata *meta)
{
    if (!meta)
    {
        return (Shape){ 0 };
    }
    return (Shape){ .kind = meta->parameters ? SH_FUNCTION : SH_LITERAL,
                    .type = meta->parameters ? "function" : meta->result,
                    .meta = meta };
}

static Shape return_shape(Server *s, Shape fn, unsigned depth)
{
    if (depth > LSP_INFERENCE_DEPTH)
    {
        return (Shape){ 0 };
    }
    if (fn.native)
    {
        Node *arguments = fn.native->call->body->next->next;
        Node *result = arguments ? arguments->next : NULL;
        Shape shape = infer(s, fn.doc, fn.native->scope, result, depth + 1);
        if (shape.kind == SH_DESCRIPTOR)
        {
            return shaped(fn.doc, result, SH_LITERAL, !strcmp(shape.type, "void") ? "null" : shape.type);
        }
        return (Shape){ 0 };
    }
    if (fn.meta && fn.meta->result)
    {
        return shaped(NULL, NULL, SH_LITERAL, fn.meta->result);
    }
    if (fn.kind != SH_FUNCTION || !fn.node || !fn.doc)
    {
        return (Shape){ 0 };
    }
    for (Node *statement = fn.node->body; statement; statement = statement->next)
    {
        if (statement->kind == N_RETURN)
        {
            return statement->left ? infer(s, fn.doc, fn.node->scope, statement->left, depth + 1)
                                   : shaped(fn.doc, statement, SH_LITERAL, "null");
        }
        // Branches can return a different value. A local assignment can still
        // be resolved by the function's own scope.
        if (statement->kind == N_IF || statement->kind == N_FOR || statement->kind == N_WHILE ||
            statement->kind == N_TRY)
        {
            break;
        }
    }
    return (Shape){ 0 };
}

static Shape packed_shape(Shape layout, bool array)
{
    if (layout.kind != SH_DICT && layout.kind != SH_LAYOUT)
    {
        return (Shape){ 0 };
    }
    layout.kind = array ? SH_PACKED_ARRAY : SH_PACKED;
    layout.type = array ? "packed array" : "packed record";
    return layout;
}

static Shape call_shape(Server *s, Document *doc, Scope *scope, Node *node, unsigned depth)
{
    Shape result = infer(s, doc, scope, node->left, depth + 1);
    const Metadata *meta = result.meta;
    Node *arg = node->body;
    if (meta && arg)
    {
        if (!*meta->module && !strcmp(meta->name, "create"))
        {
            Shape layout = infer(s, doc, scope, arg, depth + 1);
            if (layout.kind == SH_DESCRIPTOR && !arg->next)
            {
                return shaped(doc, node, SH_LITERAL, layout.type);
            }
            return packed_shape(layout, arg->next != NULL);
        }
        if (!*meta->module && !strcmp(meta->name, "convert"))
        {
            Shape type = infer(s, doc, scope, arg, depth + 1);
            if (type.kind == SH_DESCRIPTOR)
            {
                return shaped(doc, node, SH_LITERAL, type.type);
            }
        }
        if (!strcmp(meta->module, "binary") && !strcmp(meta->name, "layout"))
        {
            Shape layout = infer(s, doc, scope, arg, depth + 1);
            if (layout.kind == SH_DICT)
            {
                layout.kind = SH_LAYOUT;
                layout.type = "layout";
                return layout;
            }
        }
        if (!strcmp(meta->module, "binary") && !strcmp(meta->name, "fixed"))
        {
            return shaped(doc, node, SH_DESCRIPTOR, "fixed layout");
        }
        if (!strcmp(meta->module, "ffi"))
        {
            if (!strcmp(meta->name, "load") || !strcmp(meta->name, "extension"))
            {
                return shaped(doc, node, SH_NATIVE, "library");
            }
            if (!strcmp(meta->name, "bind"))
            {
                for (size_t i = 0; i < doc->native_count; ++i)
                {
                    if (doc->natives[i].call == node)
                    {
                        return (Shape){
                            .kind = SH_FUNCTION, .type = "function", .doc = doc, .native = &doc->natives[i]
                        };
                    }
                }
            }
        }
    }
    return return_shape(s, result, depth + 1);
}

Shape infer(Server *s, Document *doc, Scope *scope, Node *node, unsigned depth)
{
    if (!node || !doc || depth > LSP_INFERENCE_DEPTH)
    {
        return (Shape){ 0 };
    }
    switch (node->kind)
    {
    case N_VALUE:
        return shaped(doc, node, SH_LITERAL, value_name(node->value));
    case N_INTERPOLATE:
        return shaped(doc, node, SH_LITERAL, "string");
    case N_DICT:
        return shaped(doc, node, SH_DICT, "dict");
    case N_ARRAY:
        return shaped(doc, node, SH_ARRAY, "array");
    case N_FUNCTION:
        return shaped(doc, node, SH_FUNCTION, "function");
    case N_NAME:
    {
        Binding *binding = node->binding ? node->binding : resolve_lookup(scope, node->name);
        if (binding)
        {
            return exported_shape(s, doc, symbol_for(doc, binding), depth + 1);
        }
        if (descriptor(node->name))
        {
            return shaped(doc, node, SH_DESCRIPTOR, node->name);
        }
        return meta_shape(metadata("", node->name));
    }
    case N_CALL:
        return call_shape(s, doc, scope, node, depth + 1);
    case N_MEMBER:
    case N_OPTIONAL:
    case N_INDEX:
    {
        Shape receiver = infer(s, doc, scope, node->left, depth + 1);
        if (!node->right)
        {
            return (Shape){ 0 };
        }
        if (node->kind == N_INDEX && receiver.kind == SH_PACKED_ARRAY)
        {
            return packed_shape((Shape){ .kind = SH_LAYOUT, .doc = receiver.doc, .node = receiver.node },
                                false);
        }
        if (node->kind == N_INDEX && receiver.kind == SH_ARRAY && receiver.node &&
            node->right->kind == N_VALUE && node->right->value.type == ATOM_INT)
        {
            int64_t index = node->right->value.as.integer;
            if (index < 0 || index > 1024)
            {
                return (Shape){ 0 };
            }
            for (Node *item = receiver.node->body; item; item = item->next)
            {
                if (item->kind == N_SPREAD)
                {
                    break;
                }
                if (!index--)
                {
                    return infer(s,
                                 receiver.doc,
                                 scope_at(receiver.doc, text_offset(receiver.doc, item->loc)),
                                 item,
                                 depth + 1);
                }
            }
        }
        const char *key = node->right->kind == N_VALUE ? atom_text(node->right->value) : NULL;
        if (!key)
        {
            return (Shape){ 0 };
        }
        Shape value = member(s, receiver, key, depth + 1).shape;
        if (node->kind == N_INDEX)
        {
            value.receiver = false;
        }
        return value;
    }
    case N_UNARY:
        if (node->op == T_NOT)
        {
            return shaped(doc, node, SH_LITERAL, "bool");
        }
        return infer(s, doc, scope, node->left, depth + 1);
    case N_BINARY:
    case N_CHAIN:
        if (node->op == T_RANGE)
        {
            return shaped(doc, node, SH_LITERAL, "range");
        }
        if (node->op >= T_EQ && node->op <= T_GE)
        {
            return shaped(doc, node, SH_LITERAL, "bool");
        }
        break;
    default:
        break;
    }
    return (Shape){ 0 };
}

static bool name_matches(const char *filter, const char *name)
{
    return name && (!filter || !strcmp(name, filter));
}

static size_t
collect_members(Server *s, Shape shape, const char *filter, Member *out, size_t max, unsigned depth)
{
    if (depth > LSP_INFERENCE_DEPTH || !max)
    {
        return 0;
    }
    size_t count = 0;
    if (shape.kind == SH_UNION && shape.variant_count)
    {
        count = collect_members(s, shape.variants[0], filter, out, max, depth + 1);
        size_t common = 0;
        for (size_t i = 0; i < count; ++i)
        {
            Member field = out[i];
            bool known = true;
            for (unsigned j = 1; j < shape.variant_count && known; ++j)
            {
                Member other = member(s, shape.variants[j], field.name, depth + 1);
                if (!other.name)
                {
                    known = false;
                }
                else if (field.decl != other.decl)
                {
                    field.decl = NULL;
                    if (!field.shape.type || !other.shape.type || strcmp(field.shape.type, other.shape.type) ||
                        field.shape.kind != SH_LITERAL || other.shape.kind != SH_LITERAL)
                    {
                        field.shape = (Shape){ 0 };
                    }
                }
            }
            if (known)
            {
                out[common++] = field;
            }
        }
        return common;
    }
    if (shape.kind == SH_MODULE && shape.module)
    {
        size_t n;
        const Metadata *all = metadata_all(&n);
        for (size_t i = 0; i < n && count < max; ++i)
        {
            if (!strcmp(all[i].module, shape.module) && name_matches(filter, all[i].name))
            {
                out[count++] = (Member){ all[i].name, meta_shape(all + i), NULL, NULL, shape.module };
            }
        }
    }
    else if (shape.kind == SH_MODULE && shape.doc)
    {
        Document *doc = shape.doc;
        for (size_t i = 0; i < doc->symbol_count && count < max; ++i)
        {
            Symbol *sym = doc->symbols + i;
            if (sym->exported && name_matches(filter, sym->binding->name))
            {
                out[count++] = (Member){
                    sym->binding->name, exported_shape(s, doc, sym, depth + 1), doc, sym->decl, doc->path
                };
            }
        }
    }
    else if (shape.kind == SH_NATIVE && shape.doc && shape.binding)
    {
        Document *doc = shape.doc;
        for (size_t i = 0; i < doc->native_count && count < max; ++i)
        {
            NativeBinding *native = doc->natives + i;
            if (native->receiver->kind == N_NAME && native->receiver->binding == shape.binding &&
                name_matches(filter, native->name))
            {
                Shape fn = { .kind = SH_FUNCTION, .type = "function", .doc = doc, .native = native };
                out[count++] = (Member){ native->name, fn, doc, native->call->body->next, doc->path };
            }
        }
    }
    else if ((shape.kind == SH_DICT || shape.kind == SH_PACKED || shape.kind == SH_LAYOUT) && shape.node)
    {
        Document *doc = shape.doc;
        for (Node *item = shape.node->body; item && count < max; item = item->next)
        {
            if (item->kind != N_ENTRY || !item->left || item->left->kind != N_VALUE)
            {
                continue;
            }
            const char *name = atom_text(item->left->value);
            if (!name_matches(filter, name))
            {
                continue;
            }
            Scope *scope = scope_at(doc, text_offset(doc, item->loc));
            Shape value = infer(s, doc, scope, item->right, depth + 1);
            if (shape.kind == SH_PACKED && value.kind == SH_DESCRIPTOR)
            {
                value.kind = SH_LITERAL;
            }
            if (shape.kind == SH_DICT && value.kind == SH_FUNCTION && value.node && value.node->left &&
                !value.node->left->flag && !value.node->left->right && !strcmp(value.node->left->name, "self"))
            {
                value.receiver = true;
            }
            out[count++] = (Member){ name, value, doc, item->left, NULL };
        }
    }
    return count;
}

size_t members(Server *s, Shape shape, Member *out, size_t max, unsigned depth)
{
    return collect_members(s, shape, NULL, out, max, depth);
}

Member member(Server *s, Shape shape, const char *name, unsigned depth)
{
    Member result = { 0 };
    collect_members(s, shape, name, &result, 1, depth);
    return result;
}

static const char *source_token(Document *doc, Node *node)
{
    size_t start = text_offset(doc, node->loc), i = token_at(doc, start);
    if (!i)
    {
        return "?";
    }
    Token t = doc->tokens.items[i - 1];
    return t.text == doc->text + start && token_length(t) ? mem_text(t.text, t.length) : "?";
}

static void append_parameter(Buffer *text, const char **labels, size_t *count, const char *name)
{
    if (*count >= 254)
    {
        return;
    }
    if (*count)
    {
        buf_write(text, ", ", 2);
    }
    if (labels)
    {
        labels[*count] = name;
    }
    ++*count;
    buf_write(text, name, strlen(name));
}

const char *signature(Shape shape, const char *name, const char **labels, size_t *count)
{
    *count = 0;
    if (shape.kind != SH_FUNCTION)
    {
        return NULL;
    }
    Buffer text = { 0 };
    if (shape.meta && *shape.meta->module)
    {
        buf_format(&text, "%s.", shape.meta->module);
    }
    buf_format(&text, "%s(", name ? name : "func");
    const char *result = NULL;
    if (shape.meta)
    {
        const char *p = shape.meta->parameters;
        while (*p && *count < 254)
        {
            const char *comma = strchr(p, ',');
            size_t n = comma ? (size_t)(comma - p) : strlen(p);
            const char *label = mem_text(p, n);
            if (!label)
            {
                break;
            }
            append_parameter(&text, labels, count, label);
            p += n + (comma != NULL);
            while (*p == ' ')
            {
                ++p;
            }
        }
        result = shape.meta->result;
    }
    else if (shape.native)
    {
        Node *args = shape.native->call->body->next->next;
        if (args && args->kind == N_ARRAY)
        {
            for (Node *p = args->body; p && *count < 254; p = p->next)
            {
                append_parameter(&text, labels, count, source_token(shape.doc, p));
            }
        }
        if (args && args->next)
        {
            result = source_token(shape.doc, args->next);
        }
    }
    else if (shape.node)
    {
        Node *p = shape.node->left;
        if (shape.receiver && p)
        {
            p = p->next;
        }
        for (; p && *count < 254; p = p->next)
        {
            Buffer label = { 0 };
            buf_format(&label, "%s%s", p->flag ? "..." : "", p->name);
            if (p->right)
            {
                buf_format(&label, " = %s", source_token(shape.doc, p->right));
            }
            if (label.data)
            {
                append_parameter(&text, labels, count, label.data);
            }
        }
    }
    buf_write(&text, ")", 1);
    if (result)
    {
        buf_format(&text, " -> %s", result);
    }
    return text.data;
}

const char *description(Shape shape, const char *name)
{
    Buffer text = { 0 };
    size_t n;
    const char *sig = signature(shape, name, NULL, &n);
    if (sig)
    {
        buf_format(&text, "```atom\n%s\n```", sig);
    }
    else if (name)
    {
        buf_format(&text, "`%s`", name);
    }
    if (shape.meta)
    {
        buf_format(&text, "\n\n%s", shape.meta->docs);
        if (!metadata_available(shape.meta))
        {
            buf_write(&text,
                      "\n\nUnavailable in this toolchain build.",
                      sizeof("\n\nUnavailable in this toolchain build.") - 1);
        }
    }
    else if (shape.native)
    {
        buf_write(&text,
                  "\n\nNative function declared by `ffi.bind`.",
                  sizeof("\n\nNative function declared by `ffi.bind`.") - 1);
    }
    else if (shape.kind == SH_DESCRIPTOR)
    {
        buf_write(
            &text, "\n\nAtom representation descriptor.", sizeof("\n\nAtom representation descriptor.") - 1);
    }
    else if (shape.type && shape.kind != SH_FUNCTION)
    {
        if (shape.kind == SH_MODULE)
        {
            buf_format(&text,
                       "\n\nModule `%s`",
                       shape.module ? shape.module
                       : shape.doc  ? shape.doc->uri
                                    : name);
        }
        else
        {
            buf_format(&text, "\n\nInferred representation is `%s`.", shape.type);
        }
    }
    return text.data;
}

Shape function_return(Server *s, Shape fn)
{
    return return_shape(s, fn, 0);
}
