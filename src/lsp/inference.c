#include "lsp.h"

struct InferenceCall
{
    const InferenceCall *parent;
    Scope *callee;
    Document *doc;
    Scope *scope;
    Node *args;
};

static Expression argument(Server *s, Expression expression)
{
    const InferenceCall *frame = s->inference_call;
    while (expression.node && expression.node->kind == N_NAME && expression.node->binding)
    {
        Binding *binding = expression.node->binding;
        while (frame && frame->callee != binding->owner)
        {
            frame = frame->parent;
        }
        if (!frame || !frame->callee || binding->reg >= frame->callee->parameter_count)
        {
            break;
        }
        Node *actual = frame->args;
        for (unsigned i = 0; actual && actual->kind != N_SPREAD && i < binding->reg; ++i)
        {
            actual = actual->next;
        }
        if (!actual || actual->kind == N_SPREAD)
        {
            break;
        }
        expression = (Expression){ frame->doc, frame->scope, actual };
        frame = frame->parent;
    }
    return expression;
}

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
    if (result.kind == SH_DICT && result.node == sym->value && sym->write_count)
    {
        result.dictionary = sym;
        result.dictionary_offset = doc->size;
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

static bool has_return(Node *body);

static bool statement_returns(Node *statement)
{
    switch (statement->kind)
    {
    case N_RETURN:
    case N_YIELD:
        return true;
    case N_IF:
        return has_return(statement->body) || has_return(statement->extra);
    case N_FOR:
    case N_WHILE:
        return has_return(statement->body);
    case N_TRY:
        return has_return(statement->body) || has_return(statement->right) || has_return(statement->extra);
    default:
        return false;
    }
}

static bool has_return(Node *body)
{
    for (Node *n = body; n; n = n->next)
    {
        if (statement_returns(n))
        {
            return true;
        }
    }
    return false;
}

static Shape guarded_packed_return(Server *s, Shape function, unsigned depth)
{
    Document *doc = function.doc;
    Scope *scope = function.node->scope;
    for (Node *n = function.node->body; n; n = n->next)
    {
        if (!statement_returns(n) && n->kind != N_THROW)
        {
            continue;
        }
        Node *test = n->kind == N_IF ? n->left : NULL;
        if (!test || test->kind != N_BINARY || test->op != T_NE || !test->right ||
            test->right->kind != N_VALUE || test->right->value.type != ATOM_NULL)
        {
            break;
        }
        Expression operand = argument(s, (Expression){ doc, scope, test->left });
        if (operand.node == test->left)
        {
            break;
        }
        Shape layout = infer(s, operand.doc, operand.scope, operand.node, depth + 1);
        if (layout.kind != SH_LAYOUT && layout.kind != SH_DICT)
        {
            break;
        }
        for (Node *statement = n->body; statement; statement = statement->next)
        {
            if (statement->kind == N_RETURN)
            {
                return infer(s, doc, scope, statement->left, depth + 1);
            }
            if (statement_returns(statement) || statement->kind == N_THROW)
            {
                break;
            }
        }
        break;
    }
    return (Shape){ 0 };
}

static Shape native_wrapper(Server *s, Shape function, unsigned depth)
{
    Node *last = function.node->body;
    while (last && last->next)
    {
        last = last->next;
    }
    Node *call = last && last->kind == N_RETURN ? last->left : NULL;
    Node *callee = call && call->kind == N_CALL ? call->left : NULL;
    if (!callee || callee->kind != N_NAME)
    {
        return function;
    }
    Symbol *symbol = symbol_for(function.doc, callee->binding);
    if (!symbol || symbol->unknown_assignment)
    {
        return function;
    }
    Shape native = { 0 };
    if (!symbol->ambiguous)
    {
        native = infer(s, function.doc, symbol->binding->owner, symbol->value, depth + 1);
    }
    else if (symbol->value && symbol->value->kind == N_VALUE && symbol->value->value.type == ATOM_NULL)
    {
        for (unsigned i = 0; i < symbol->alternative_count; ++i)
        {
            Shape choice = infer(s, function.doc, symbol->binding->owner, symbol->alternatives[i], depth + 1);
            if (!choice.native ||
                (native.native && (choice.native_parameters.node != native.native_parameters.node ||
                                   choice.native_result.node != native.native_result.node)))
            {
                return function;
            }
            native = choice;
        }
    }
    if (!native.native)
    {
        return function;
    }
    function.native_backed = true;
    Node *parameter = function.node->left, *actual = call->body;
    bool other_return = false;
    for (Node *n = function.node->body; n != last && !other_return; n = n->next)
    {
        other_return = statement_returns(n);
    }
    if (parameter && parameter->flag && !parameter->next && actual && !actual->next &&
        actual->kind == N_SPREAD && actual->left && actual->left->kind == N_NAME &&
        actual->left->binding == parameter->binding && !other_return)
    {
        return native;
    }
    // A wrapper can allocate the record for a native output parameter itself.
    Shape returned = guarded_packed_return(s, function, depth);
    if (returned.kind == SH_PACKED)
    {
        Shape *hint = mem_alloc(sizeof(*hint));
        if (hint)
        {
            *hint = returned;
            function.return_hint = hint;
        }
    }
    return function;
}

static Shape return_shape(Server *s, Shape fn, unsigned depth)
{
    if (depth > LSP_INFERENCE_DEPTH)
    {
        return (Shape){ 0 };
    }
    if (fn.native)
    {
        Expression result = fn.native_result;
        Shape shape = infer(s, result.doc, result.scope, result.node, depth + 1);
        if (shape.kind == SH_DESCRIPTOR)
        {
            return shaped(
                result.doc, result.node, SH_LITERAL, !strcmp(shape.type, "void") ? "null" : shape.type);
        }
        return (Shape){ 0 };
    }
    if (fn.meta && fn.meta->result)
    {
        return shaped(NULL, NULL, SH_LITERAL, fn.meta->result);
    }
    if (fn.return_hint)
    {
        return *fn.return_hint;
    }
    if (fn.kind != SH_FUNCTION || !fn.node || !fn.doc)
    {
        return (Shape){ 0 };
    }
    Shape early = { 0 };
    for (Node *statement = fn.node->body; statement; statement = statement->next)
    {
        if (statement->kind == N_RETURN)
        {
            Shape result = statement->left ? infer(s, fn.doc, fn.node->scope, statement->left, depth + 1)
                                           : shaped(fn.doc, statement, SH_LITERAL, "null");
            if (result.kind == SH_FUNCTION && result.node && !result.native)
            {
                result = native_wrapper(s, result, depth);
            }
            if (!early.native ||
                (result.native && result.native_parameters.node == early.native_parameters.node &&
                 result.native_result.node == early.native_result.node))
            {
                return result;
            }
            break;
        }
        if (statement->kind == N_IF && !statement->extra && statement->body &&
            statement->body->kind == N_RETURN && !statement->body->next && !early.native)
        {
            early = infer(s, fn.doc, fn.node->scope, statement->body->left, depth + 1);
            if (early.native)
            {
                continue;
            }
        }
        if (statement_returns(statement) || statement->kind == N_THROW)
        {
            break;
        }
    }
    return (Shape){ 0 };
}

static Shape native_function(Server *s, Document *doc, const NativeBinding *native)
{
    Node *args = native->call->body->next->next;
    return (Shape){ .kind = SH_FUNCTION,
                    .type = "function",
                    .doc = doc,
                    .native = native,
                    .native_parameters = argument(s, (Expression){ doc, native->scope, args }),
                    .native_result =
                        argument(s, (Expression){ doc, native->scope, args ? args->next : NULL }) };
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
            Expression operand = argument(s, (Expression){ doc, scope, arg });
            Shape layout = infer(s, operand.doc, operand.scope, operand.node, depth + 1);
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
                        return native_function(s, doc, &doc->natives[i]);
                    }
                }
            }
        }
    }
    InferenceCall call = { s->inference_call, result.node ? result.node->scope : NULL, doc, scope, arg };
    s->inference_call = &call;
    Shape returned = return_shape(s, result, depth + 1);
    s->inference_call = call.parent;
    return returned;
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
            Symbol *symbol = symbol_for(doc, binding);
            Shape value = exported_shape(s, doc, symbol, depth + 1);
            if (value.dictionary && value.dictionary == symbol && node->loc.line)
            {
                value.dictionary_offset = text_offset(doc, node->loc);
            }
            return value;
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

typedef struct
{
    const char *text;
    size_t length;
} MemberFilter;

static bool name_matches(MemberFilter filter, const char *name)
{
    return name && (!filter.text || (filter.length == SIZE_MAX ? !strcmp(name, filter.text)
                                                               : !strncmp(name, filter.text, filter.length)));
}

static size_t first_write(const Symbol *symbol, MemberFilter filter)
{
    size_t lo = 0, hi = symbol->write_count;
    while (lo < hi)
    {
        size_t mid = lo + (hi - lo) / 2;
        int order = filter.length == SIZE_MAX ? strcmp(symbol->writes[mid].name, filter.text)
                                              : strncmp(symbol->writes[mid].name, filter.text, filter.length);
        if (order < 0)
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

static const MemberWrite *latest_write(Shape shape, size_t *index)
{
    const Symbol *symbol = shape.dictionary;
    const char *name = symbol->writes[*index].name;
    const MemberWrite *latest = NULL;
    do
    {
        const MemberWrite *write = symbol->writes + (*index)++;
        if (write->offset <= shape.dictionary_offset)
        {
            latest = write;
        }
    } while (*index < symbol->write_count && !strcmp(symbol->writes[*index].name, name));
    return latest;
}

static size_t
collect_members(Server *s, Shape shape, MemberFilter filter, Member *out, size_t max, unsigned depth)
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
                out[count++] =
                    (Member){ all[i].name, meta_shape(all + i), NULL, NULL, shape.module, !all[i].parameters };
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
                    sym->binding->name,    exported_shape(s, doc, sym, depth + 1), doc, sym->decl, doc->path,
                    sym->binding->constant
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
                out[count++] = (Member){ native->name, native_function(s, doc, native),
                                         doc,          native->call->body->next,
                                         doc->path,    false };
            }
        }
    }
    else if ((shape.kind == SH_DICT || shape.kind == SH_PACKED || shape.kind == SH_LAYOUT) && shape.node)
    {
        Document *doc = shape.doc;
        const Symbol *dictionary = shape.dictionary;
        if (dictionary)
        {
            size_t i = filter.text ? first_write(dictionary, filter) : 0;
            while (i < dictionary->write_count && count < max &&
                   name_matches(filter, dictionary->writes[i].name))
            {
                const MemberWrite *write = latest_write(shape, &i);
                if (write)
                {
                    Shape value = infer(s, doc, dictionary->binding->owner, write->value, depth + 1);
                    out[count++] = (Member){ write->name, value, doc, write->key, NULL, false };
                }
            }
        }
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
            if (dictionary)
            {
                size_t i = first_write(dictionary, (MemberFilter){ name, SIZE_MAX });
                if (i < dictionary->write_count && !strcmp(dictionary->writes[i].name, name) &&
                    latest_write(shape, &i))
                {
                    continue;
                }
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
            out[count++] = (Member){ name, value, doc, item->left, NULL, false };
        }
    }
    return count;
}

size_t members(Server *s, Shape shape, Member *out, size_t max, unsigned depth)
{
    return collect_members(s, shape, (MemberFilter){ 0 }, out, max, depth);
}

size_t completion_members(Server *s, Shape shape, const char *prefix, size_t length, Member **out, size_t max)
{
    Shape base = shape;
    while (base.kind == SH_UNION && base.variant_count)
    {
        base = base.variants[0];
    }
    size_t upper = 0;
    if (base.kind == SH_MODULE)
    {
        if (base.module)
        {
            metadata_all(&upper);
        }
        else if (base.doc)
        {
            upper = base.doc->symbol_count;
        }
    }
    else if (base.kind == SH_NATIVE && base.doc)
    {
        upper = base.doc->native_count;
    }
    else if ((base.kind == SH_DICT || base.kind == SH_PACKED || base.kind == SH_LAYOUT) && base.node)
    {
        upper = base.dictionary ? base.dictionary->write_count : 0;
        for (Node *entry = base.node->body; entry && upper < max; entry = entry->next)
        {
            ++upper;
        }
    }
    if (!upper)
    {
        return 0;
    }
    size_t capacity = upper < max ? upper : max;
    *out = mem_alloc(capacity * sizeof(**out));
    return *out ? collect_members(s, shape, (MemberFilter){ prefix, length }, *out, capacity, 0) : 0;
}

Member member(Server *s, Shape shape, const char *name, unsigned depth)
{
    Member result = { 0 };
    if (name)
    {
        collect_members(s, shape, (MemberFilter){ name, SIZE_MAX }, &result, 1, depth);
    }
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
        Expression params = shape.native_parameters;
        Node *args = params.node;
        if (args && args->kind == N_ARRAY)
        {
            for (Node *p = args->body; p && *count < 254; p = p->next)
            {
                append_parameter(&text, labels, count, source_token(params.doc, p));
            }
        }
        else
        {
            append_parameter(&text, labels, count, "...arguments");
        }
        if (shape.native_result.node)
        {
            result = source_token(shape.native_result.doc, shape.native_result.node);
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
    else if (shape.native_backed)
    {
        buf_write(&text,
                  "\n\nAtom wrapper around a native function.",
                  sizeof("\n\nAtom wrapper around a native function.") - 1);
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
