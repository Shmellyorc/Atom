#include "debug_watch.h"
#include "compiler/compiler.h"

enum
{
    WATCH_SOURCE_LIMIT = 4096,
    WATCH_NODE_LIMIT = 128,
    WATCH_HEAP_LIMIT = 1024 * 1024,
    WATCH_TEXT_LIMIT = 65536,
    PREVIEW_LIMIT = 4096
};

AtomValue debug_binding_value(const Frame *frame, DebugBinding binding)
{
    switch (binding.kind)
    {
    case DEBUG_REGISTER:
        return frame->regs[binding.slot];
    case DEBUG_CELL:
        return frame->cells[binding.slot].value;
    case DEBUG_CAPTURE:
        return frame->function->captures[binding.slot]->value;
    case DEBUG_SLOT:
        return frame->binding_slots ? frame->binding_slots[binding.slot] : value_unset();
    }
    return value_unset();
}

AtomStatus debug_preview(AtomValue value, Buffer *out)
{
    if (value.type == VALUE_UNSET)
    {
        return buf_write(out, "<uninitialized>", 15) ? ATOM_OK : ATOM_NO_MEMORY;
    }
    if (value.type == ATOM_STRING)
    {
        const String *text = (const String *)value.as.object;
        if (text->length > PREVIEW_LIMIT)
        {
            size_t length = PREVIEW_LIMIT;
            while (((unsigned char)text->bytes[length] & 0xc0) == 0x80)
            {
                --length;
            }
            return buf_write(out, text->bytes, length) && buf_write(out, "...", 3) ? ATOM_OK : ATOM_NO_MEMORY;
        }
    }
    return value_repr(value, out);
}

static Node *watch_chain(Node *chain)
{
    Node *left = chain->left;
    if (!chain->flag)
    {
        for (Node *term = chain->body; term;)
        {
            Node *next = term->next;
            term->next = NULL;
            term->left = left;
            left = term;
            term = next;
        }
        return left;
    }
    Node *first = NULL;
    Node **result = &first;
    for (Node *term = chain->body; term;)
    {
        Node *next = term->next;
        term->next = NULL;
        term->left = left;
        left = term->right;
        *result = term;
        result = &term->right;
        term = next;
    }
    return first;
}

static bool watch_expression(Node **root, unsigned *remaining)
{
    Node *node = *root;
    if (!node || !*remaining)
    {
        return false;
    }
    if (node->kind == N_CHAIN)
    {
        *root = node = watch_chain(node);
    }
    --*remaining;
    switch (node->kind)
    {
    case N_VALUE:
        return !node->flag;
    case N_NAME:
        return true;
    case N_UNARY:
        return watch_expression(&node->left, remaining);
    case N_INDEX:
    case N_MEMBER:
    case N_OPTIONAL:
        return watch_expression(&node->left, remaining) && watch_expression(&node->right, remaining);
    case N_BINARY:
        return node->op != T_RANGE && watch_expression(&node->left, remaining) &&
               watch_expression(&node->right, remaining);
    default:
        return false;
    }
}

static AtomStatus lookup_binding(AtomVM *vm, const Frame *frame, const char *name, AtomValue *out)
{
    const Prototype *proto = frame->function->prototype;
    for (size_t i = 0; i < proto->debug_binding_count; ++i)
    {
        DebugBinding binding = proto->debug_bindings[i];
        if (!strcmp(binding.name, name))
        {
            *out = debug_binding_value(frame, binding);
            return out->type == VALUE_UNSET ? atom_error(vm, "binding has no value yet") : ATOM_OK;
        }
    }
    return vm_fail(vm, ATOM_RUNTIME_ERROR, NULL, (Location){ 0 }, "unknown binding '%s'", name);
}

static bool text_too_large(AtomValue value)
{
    return value.type == ATOM_STRING && ((const String *)value.as.object)->length > WATCH_TEXT_LIMIT;
}

static AtomStatus evaluate(AtomVM *vm, const Frame *frame, const Node *node, AtomValue *out)
{
    if (node->kind == N_NAME)
    {
        return lookup_binding(vm, frame, node->name, out);
    }
    if (node->kind == N_VALUE)
    {
        *out = node->value;
        return ATOM_OK;
    }
    AtomValue left, right;
    AtomStatus status = evaluate(vm, frame, node->left, &left);
    if (status != ATOM_OK)
    {
        return status;
    }
    TokenKind op = node->op;
    if (node->kind == N_UNARY)
    {
        return bytecode_unary(vm,
                              op == T_NOT    ? OP_NOT
                              : op == T_BNOT ? OP_BNOT
                              : op == T_PLUS ? OP_POS
                                             : OP_NEG,
                              left,
                              out);
    }
    if ((node->kind == N_OPTIONAL && left.type == ATOM_NULL) ||
        (node->kind == N_BINARY && ((op == T_AND && !value_truth(left)) || (op == T_OR && value_truth(left)) ||
                                    (op == T_COALESCE && left.type != ATOM_NULL))))
    {
        *out = left;
        return ATOM_OK;
    }
    status = evaluate(vm, frame, node->right, &right);
    if (status != ATOM_OK)
    {
        return status;
    }
    if (node->kind == N_BINARY && (op == T_AND || op == T_OR || op == T_COALESCE))
    {
        *out = right;
        return ATOM_OK;
    }
    if (text_too_large(left) || text_too_large(right))
    {
        return atom_error(vm, "watch text operand exceeds 64 KiB");
    }
    if (node->kind == N_BINARY)
    {
        return bytecode_binary(vm, compiler_binary_op(op), left, right, out);
    }
    if (right.type == ATOM_RANGE ||
        (!value_table(left) && left.type != ATOM_STRING && left.type != ATOM_CHAR && left.type != ATOM_PACKED))
    {
        return atom_error(vm, "watch access requires a collection or text and a scalar key");
    }
    return value_get(vm, left, right, node->kind != N_INDEX, out);
}

AtomStatus debug_watch(const Frame *frame, const char *text, Buffer *out, const char **error)
{
    *error = "Watch evaluation exceeded its memory limit.";
    if (!text || strlen(text) > WATCH_SOURCE_LIMIT || strpbrk(text, "\r\n"))
    {
        *error = "Enter a single expression of up to 4096 bytes.";
        return ATOM_COMPILE_ERROR;
    }
    HeapBudget *budget = heap_new(WATCH_HEAP_LIMIT);
    if (!budget)
    {
        return ATOM_NO_MEMORY;
    }
    HeapBudget *saved = heap_enter(budget);
    AtomVM vm = { 0 };
    Node *statement = NULL;
    AtomSource source = { "<watch>", text, strlen(text) };
    AtomStatus status = parse(&vm, &source, &statement);
    unsigned remaining = WATCH_NODE_LIMIT;
    if (status == ATOM_OK && (!statement || statement->next || statement->kind != N_EXPR ||
                              !watch_expression(&statement->left, &remaining)))
    {
        status = atom_error(&vm, "watch requires a read-only expression of up to 128 nodes");
    }
    if (status == ATOM_OK)
    {
        AtomValue result;
        status = evaluate(&vm, frame, statement->left, &result);
        if (status == ATOM_OK)
        {
            status = debug_preview(result, out);
        }
    }
    if (vm.diagnostic.message)
    {
        *error = vm.diagnostic.message;
    }
    heap_enter(saved);
    return status;
}
