#include "compiler.h"

unsigned alloc_regs(Emitter *emitter, unsigned count, Location loc)
{
    unsigned base = emitter->next;
    if (count > 255 - base)
    {
        compile_error(emitter->compiler, loc, "expression requires too many registers");
        return 0;
    }
    emitter->next += count;
    if (emitter->next > emitter->proto->registers)
    {
        emitter->proto->registers = (uint8_t)emitter->next;
    }
    return base;
}

size_t emit_word(Emitter *emitter, Word word, Location loc)
{
    Prototype *proto = emitter->proto;
    if (emitter->compiler->status != ATOM_OK)
    {
        return 0;
    }
    if (proto->length >= UINT16_MAX)
    {
        compile_error(emitter->compiler, loc, "function exceeds bytecode size limit");
        return 0;
    }
    size_t next = proto->length;
    if (!mem_grow((void **)&proto->code, &proto->capacity, next + 1, sizeof(*proto->code), true) ||
        !mem_grow(
            (void **)&proto->locations, &proto->location_capacity, next + 1, sizeof(*proto->locations), true))
    {
        emitter->compiler->status = ATOM_NO_MEMORY;
        return 0;
    }
    proto->code[next] = word;
    proto->locations[next] = loc;
    return proto->length++;
}

void patch(Emitter *emitter, size_t instruction, unsigned target)
{
    if (emitter->compiler->status != ATOM_OK)
    {
        return;
    }
    Word old = emitter->proto->code[instruction];
    emitter->proto->code[instruction] = abx(op_of(old), a_of(old), target);
}

unsigned literal(Emitter *emitter, AtomValue value, Location loc)
{
    Prototype *proto = emitter->proto;
    if (proto->constant_count >= UINT16_MAX)
    {
        compile_error(emitter->compiler, loc, "function has too many constants");
        return 0;
    }
    if (!mem_grow((void **)&proto->constants,
                  &proto->constant_capacity,
                  proto->constant_count + 1,
                  sizeof(*proto->constants),
                  false))
    {
        emitter->compiler->status = ATOM_NO_MEMORY;
        return 0;
    }
    proto->constants[proto->constant_count] = value;
    return (unsigned)proto->constant_count++;
}

unsigned named_literal(Emitter *emitter, const char *name, Location loc)
{
    AtomValue value;
    AtomStatus status = atom_string(name, strlen(name), &value);
    if (status != ATOM_OK)
    {
        emitter->compiler->status = status;
        return 0;
    }
    return literal(emitter, value, loc);
}

unsigned local_register(const Emitter *emitter, const Node *node)
{
    if (node->kind != N_NAME)
    {
        return UINT8_MAX;
    }
    Binding *binding = node->binding;
    if (!binding || binding->owner != emitter->scope || binding->cell != UINT8_MAX ||
        (emitter->compiler->program->interactive && !binding->owner->parent))
    {
        return UINT8_MAX;
    }
    return binding->reg;
}

void emit_read(Emitter *emitter, Node *node, unsigned dest)
{
    Binding *binding = node->binding;
    Word word;
    if (!binding || (emitter->compiler->program->interactive && !binding->owner->parent))
    {
        word = abx(OP_BUILTIN, dest, named_literal(emitter, node->name, node->loc));
    }
    else if (binding->owner != emitter->scope)
    {
        word = abc(OP_UP_GET, dest, node->capture, 0);
    }
    else if (binding->cell != UINT8_MAX)
    {
        word = abc(OP_LOCAL_GET, dest, binding->cell, 0);
    }
    else
    {
        word = abc(OP_READ, dest, binding->reg, 0);
    }
    emit_word(emitter, word, node->loc);
}

void emit_write(Emitter *emitter, Node *node, unsigned src)
{
    Binding *binding = node->binding;
    Word word;
    if (emitter->compiler->program->interactive && !emitter->scope->parent)
    {
        word = abx(binding->constant ? OP_SESSION_CONST : OP_SESSION_STORE,
                   src,
                   named_literal(emitter, node->name, node->loc));
    }
    else if (binding->owner != emitter->scope)
    {
        word = abc(OP_UP_SET, node->capture, src, 0);
    }
    else if (binding->cell != UINT8_MAX)
    {
        word = abc(OP_LOCAL_SET, binding->cell, src, 0);
    }
    else
    {
        word = abc(OP_MOVE, binding->reg, src, 0);
    }
    emit_word(emitter, word, node->loc);
}

unsigned emit_function(Compiler *compiler,
                       Scope *scope,
                       const char *name,
                       Node *parameters,
                       Node *body,
                       uint16_t parent,
                       Location loc)
{
    if (compiler->status != ATOM_OK)
    {
        return 0;
    }
    ProgramData *program = compiler->program;
    if (program->count >= UINT16_MAX)
    {
        compile_error(compiler, loc, "module has too many functions");
        return 0;
    }
    Prototype *proto = mem_alloc(sizeof(*proto));
    if (!proto || !mem_grow((void **)&program->functions,
                            &program->capacity,
                            program->count + 1,
                            sizeof(*program->functions),
                            false))
    {
        compiler->status = ATOM_NO_MEMORY;
        return 0;
    }
    uint16_t index = (uint16_t)program->count;
    program->functions[program->count++] = proto;
    proto->name = name ? name : "<function>";
    proto->parent = parent;
    proto->index = index;
    proto->registers = scope->local_count;
    proto->cells = scope->cell_count;
    proto->capture_count = scope->capture_count;
    proto->receiver =
        parameters && !parameters->flag && !parameters->right && !strcmp(parameters->name, "self");
    if (scope->capture_count)
    {
        size_t bytes = scope->capture_count * sizeof(*proto->captures);
        proto->captures = mem_atomic(bytes);
        if (!proto->captures)
        {
            compiler->status = ATOM_NO_MEMORY;
            return 0;
        }
        memcpy(proto->captures, scope->captures, bytes);
    }
    Emitter emitter = {
        .compiler = compiler, .scope = scope, .proto = proto, .index = index, .next = scope->local_count
    };
    if (parameters)
    {
        proto->parameter_cells = mem_atomic(scope->local_count);
        if (!proto->parameter_cells)
        {
            compiler->status = ATOM_NO_MEMORY;
            return 0;
        }
    }
    for (Node *param = parameters; param && compiler->status == ATOM_OK; param = param->next)
    {
        proto->parameter_cells[proto->parameters++] = param->binding->cell;
        if (param->flag)
        {
            proto->variadic = true;
        }
        else if (!param->right)
        {
            ++proto->required;
        }
        else
        {
            size_t present = emit_word(&emitter, abx(OP_JSET, param->binding->reg, 0), param->loc);
            unsigned dst = alloc_regs(&emitter, 1, param->loc);
            emit_expr(&emitter, param->right, dst);
            emit_write(&emitter, param, dst);
            --emitter.next;
            patch(&emitter, present, (unsigned)proto->length);
        }
    }
    if (!index && program->interactive && body)
    {
        Node *last = body;
        while (last->next)
        {
            last = last->next;
        }
        if (last->kind == N_EXPR)
        {
            last->kind = N_RETURN;
        }
    }
    emit_stmts(&emitter, body);
    if (!index && program->interactive)
    {
        unsigned reg = alloc_regs(&emitter, 1, loc);
        emit_word(&emitter, abc(OP_NULL, reg, 0, 0), loc);
        emit_word(&emitter, abc(OP_RETURN, reg, 0, 0), loc);
    }
    else if (!index)
    {
        emit_word(&emitter, abc(OP_RETURN_MODULE, 0, 0, 0), loc);
    }
    else
    {
        unsigned ret = alloc_regs(&emitter, 1, loc);
        emit_word(&emitter, abc(OP_NULL, ret, 0, 0), loc);
        emit_word(&emitter, abc(OP_RETURN, ret, 0, 0), loc);
    }
    return index;
}

AtomStatus compile_source(AtomVM *vm, const AtomSource *source, bool interactive, ProgramData **out)
{
    Node *body;
    AtomStatus status = parse(vm, source, &body);
    if (status != ATOM_OK)
    {
        return status;
    }
    ProgramData *program = mem_alloc(sizeof(*program));
    if (!program)
    {
        return ATOM_NO_MEMORY;
    }
    program->filename = source->filename;
    program->interactive = interactive;
    Compiler compiler = { .vm = vm, .program = program };
    Scope *root = resolve(&compiler, NULL, NULL, body);
    emit_function(&compiler, root, "<module>", NULL, body, UINT16_MAX, (Location){ 1, 1 });
    if (compiler.status != ATOM_OK)
    {
        return compiler.status;
    }
    status = bytecode_validate(vm, program);
    if (status == ATOM_OK)
    {
        *out = program;
    }
    return status;
}
