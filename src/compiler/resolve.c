#include "compiler.h"

void compile_error(Compiler *compiler, Location loc, const char *message)
{
    if (compiler->status != ATOM_OK)
    {
        return;
    }
    if (compiler->issue.report)
    {
        compiler->issue.report(compiler->issue.context, loc, message);
    }
    else
    {
        compiler->status =
            vm_fail(compiler->vm, ATOM_COMPILE_ERROR, compiler->program->filename, loc, "%s", message);
    }
}

static Binding *lookup(Scope *scope, const char *name)
{
    for (unsigned i = 0; i < scope->local_count; ++i)
    {
        if (!strcmp(scope->locals[i]->name, name))
        {
            return scope->locals[i];
        }
    }
    return NULL;
}

static Binding *find(Scope *scope, const char *name, bool include_module)
{
    for (; scope && (scope->parent || include_module); scope = scope->parent)
    {
        Binding *binding = lookup(scope, name);
        if (binding)
        {
            return binding;
        }
    }
    return NULL;
}

Binding *resolve_lookup(Scope *scope, const char *name)
{
    return find(scope, name, true);
}

static bool session_binding(Compiler *compiler, AtomValue scope, const char *name)
{
    AtomValue key, ignored;
    AtomStatus status = atom_string(name, strlen(name), &key);
    if (status != ATOM_OK)
    {
        compiler->status = status;
        return false;
    }
    return table_lookup(scope, key, &ignored);
}

static Binding *declare(Compiler *compiler, Scope *scope, Node *node, bool constant, bool explicit)
{
    if (compiler->status != ATOM_OK || !node)
    {
        return NULL;
    }
    Binding *binding = lookup(scope, node->name);
    if (binding)
    {
        if (explicit)
        {
            compile_error(compiler, node->loc, "duplicate binding in this scope");
        }
        return binding;
    }
    if (!scope->parent && compiler->program->interactive)
    {
        if (explicit && session_binding(compiler, compiler->vm->interactive, node->name))
        {
            compile_error(compiler, node->loc, "duplicate binding in interactive scope");
            return NULL;
        }
        constant |= session_binding(compiler, compiler->vm->interactive_constants, node->name);
    }
    if (!explicit && scope->parent)
    {
        binding = find(scope->parent, node->name, false);
        if (binding)
        {
            return binding;
        }
    }
    if (scope->local_count >= 254)
    {
        compile_error(compiler, node->loc, "too many local bindings");
        return NULL;
    }
    binding = mem_alloc(sizeof(*binding));
    if (!binding)
    {
        compiler->status = ATOM_NO_MEMORY;
        return NULL;
    }
    *binding = (Binding){ scope, node->name, scope->local_count, UINT8_MAX, constant };
    scope->locals[scope->local_count++] = binding;
    return binding;
}

static unsigned capture(Compiler *compiler, Scope *scope, Binding *binding, Location loc)
{
    for (unsigned i = 0; i < scope->capture_count; ++i)
    {
        if (scope->captured[i] == binding)
        {
            return i;
        }
    }
    if (scope->capture_count == UINT8_MAX)
    {
        compile_error(compiler, loc, "too many captured bindings");
        return 0;
    }
    bool direct = scope->parent == binding->owner;
    unsigned slot;
    if (direct)
    {
        if (binding->cell == UINT8_MAX)
        {
            binding->cell = scope->parent->cell_count++;
        }
        slot = binding->cell;
    }
    else
    {
        slot = capture(compiler, scope->parent, binding, loc);
    }
    unsigned index = scope->capture_count++;
    scope->captured[index] = binding;
    scope->captures[index] = (Capture){ (uint8_t)slot, direct };
    return index;
}

static void access(Compiler *compiler, Scope *scope, Node *node, bool write)
{
    if (!node || compiler->status != ATOM_OK)
    {
        return;
    }
    if (!node->binding)
    {
        node->binding = find(scope, node->name, true);
    }
    Binding *binding = node->binding;
    if (!binding && write && !scope->parent && compiler->program->interactive &&
        session_binding(compiler, compiler->vm->interactive, node->name))
    {
        binding = node->binding = declare(compiler, scope, node, false, false);
    }
    if (!binding)
    {
        if (write)
        {
            compile_error(compiler, node->loc, "unknown assignment target");
        }
        return;
    }
    if (write && (binding->constant || (binding->owner != scope && !binding->owner->parent)))
    {
        compile_error(compiler, node->loc, "cannot assign to this binding");
        return;
    }
    if (binding->owner != scope && (!compiler->program->interactive || binding->owner->parent))
    {
        node->capture = (uint8_t)capture(compiler, scope, binding, node->loc);
    }
}

static void walk_declarations(Compiler *compiler, Scope *scope, Node *nodes, bool explicit);
static void collect_target(Compiler *compiler, Scope *scope, Node *target)
{
    if (!target || compiler->status != ATOM_OK)
    {
        return;
    }
    switch (target->kind)
    {
    case N_NAME:
        target->binding = declare(compiler, scope, target, false, false);
        break;
    case N_ARRAY:
    case N_DICT:
        for (Node *part = target->body; part; part = part->next)
        {
            Node *item = part->kind == N_SPREAD ? part->left : part;
            if (item->kind != N_NAME)
            {
                compile_error(compiler, item->loc, "destructuring requires binding names");
                break;
            }
            collect_target(compiler, scope, item);
        }
        break;
    case N_MEMBER:
    case N_INDEX:
        break;
    default:
        compile_error(compiler, target->loc, "invalid assignment target");
        break;
    }
}

static void walk_declarations(Compiler *compiler, Scope *scope, Node *nodes, bool explicit)
{
    for (Node *n = nodes; n && compiler->status == ATOM_OK; n = n->next)
    {
        switch (n->kind)
        {
        case N_CONST:
        case N_BIND_FUNCTION:
            if (explicit)
            {
                n->left->binding = declare(compiler, scope, n->left, true, true);
            }
            break;
        case N_USE:
            if (explicit)
            {
                n->binding = declare(compiler, scope, n, true, true);
            }
            break;
        case N_FOR:
            if (!explicit)
            {
                collect_target(compiler, scope, n->left);
                collect_target(compiler, scope, n->extra);
            }
            walk_declarations(compiler, scope, n->body, explicit);
            break;
        case N_ASSIGN:
            if (!explicit && n->op == T_ASSIGN)
            {
                collect_target(compiler, scope, n->left);
            }
            break;
        case N_IF:
        case N_WHILE:
            walk_declarations(compiler, scope, n->body, explicit);
            walk_declarations(compiler, scope, n->extra, explicit);
            break;
        case N_TRY:
            if (!explicit)
            {
                collect_target(compiler, scope, n->left);
            }
            walk_declarations(compiler, scope, n->body, explicit);
            walk_declarations(compiler, scope, n->right, explicit);
            walk_declarations(compiler, scope, n->extra, explicit);
            break;
        case N_EXPORT:
            walk_declarations(compiler, scope, n->left, explicit);
            break;
        default:
            break;
        }
    }
}

static void resolve_node(Compiler *compiler, Scope *scope, Node *node, unsigned depth);

static void resolve_list(Compiler *compiler, Scope *scope, Node *nodes, unsigned depth)
{
    for (Node *n = nodes; n && compiler->status == ATOM_OK; n = n->next)
    {
        resolve_node(compiler, scope, n, depth);
    }
}

static void resolve_target(Compiler *compiler, Scope *scope, Node *node, unsigned depth)
{
    if (!node || compiler->status != ATOM_OK)
    {
        return;
    }
    switch (node->kind)
    {
    case N_NAME:
        access(compiler, scope, node, true);
        break;
    case N_ARRAY:
    case N_DICT:
        for (Node *item = node->body; item; item = item->next)
        {
            Node *target = item->kind == N_SPREAD ? item->left : item;
            if (target->kind != N_NAME || (node->kind == N_DICT && item->kind == N_SPREAD))
            {
                compile_error(compiler, target->loc, "invalid destructuring target");
                break;
            }
            access(compiler, scope, target, true);
        }
        break;
    case N_INDEX:
    case N_MEMBER:
        resolve_node(compiler, scope, node->left, depth + 1);
        resolve_node(compiler, scope, node->right, depth + 1);
        break;
    default:
        compile_error(compiler, node->loc, "invalid assignment target");
        break;
    }
}

static void resolve_node(Compiler *compiler, Scope *scope, Node *n, unsigned depth)
{
    if (!n || compiler->status != ATOM_OK)
    {
        return;
    }
    if (depth > 256)
    {
        compile_error(compiler, n->loc, "expression nesting is too deep");
        return;
    }
    switch (n->kind)
    {
    case N_VALUE:
        if (n->flag)
        {
            compile_error(compiler, n->loc, "integer literal exceeds i64");
        }
        return;
    case N_NAME:
        access(compiler, scope, n, false);
        return;
    case N_FUNCTION:
        n->scope = resolve(compiler, scope, n->left, n->body);
        return;
    case N_ASSIGN:
        resolve_target(compiler, scope, n->left, depth);
        if (n->op != T_ASSIGN && n->left->kind != N_NAME && n->left->kind != N_INDEX &&
            n->left->kind != N_MEMBER)
        {
            compile_error(compiler, n->loc, "compound assignment requires a single target");
        }
        resolve_node(compiler, scope, n->right, depth + 1);
        return;
    case N_CONST:
    case N_BIND_FUNCTION:
        resolve_node(compiler, scope, n->right, depth + 1);
        return;
    case N_FOR:
        resolve_target(compiler, scope, n->left, depth);
        resolve_target(compiler, scope, n->extra, depth);
        resolve_node(compiler, scope, n->right, depth + 1);
        resolve_list(compiler, scope, n->body, depth + 1);
        return;
    case N_TRY:
        resolve_target(compiler, scope, n->left, depth);
        resolve_list(compiler, scope, n->body, depth + 1);
        resolve_list(compiler, scope, n->right, depth + 1);
        resolve_list(compiler, scope, n->extra, depth + 1);
        return;
    case N_EXPORT:
    {
        Node *binding = n->left;
        if (scope->parent ||
            (binding->kind != N_CONST && binding->kind != N_BIND_FUNCTION &&
             (binding->kind != N_ASSIGN || binding->left->kind != N_NAME || binding->op != T_ASSIGN)))
        {
            compile_error(compiler, n->loc, "export requires a module-level binding");
            return;
        }
        resolve_node(compiler, scope, binding, depth + 1);
        return;
    }
    default:
        resolve_node(compiler, scope, n->left, depth + 1);
        resolve_node(compiler, scope, n->right, depth + 1);
        resolve_list(compiler, scope, n->body, depth + 1);
        resolve_list(compiler, scope, n->extra, depth + 1);
        return;
    }
}

Scope *resolve(Compiler *compiler, Scope *parent, Node *parameters, Node *body)
{
    Scope *scope = mem_alloc(sizeof(*scope));
    if (!scope)
    {
        compiler->status = ATOM_NO_MEMORY;
        return NULL;
    }
    scope->parent = parent;
    for (Node *param = parameters; param && compiler->status == ATOM_OK; param = param->next)
    {
        param->binding = declare(compiler, scope, param, false, true);
    }
    walk_declarations(compiler, scope, body, true);
    walk_declarations(compiler, scope, body, false);
    for (Node *param = parameters; param && compiler->status == ATOM_OK; param = param->next)
    {
        resolve_node(compiler, scope, param->right, 0);
    }
    resolve_list(compiler, scope, body, 0);
    return scope;
}
