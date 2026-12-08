#include "compiler.h"

unsigned alloc_regs(Emitter *emitter, unsigned count, Location loc)
{
    unsigned base = emitter->next;
    if (count > UINT32_MAX - base)
    {
        compile_error(emitter->compiler, loc, "register count exceeds the bytecode representation");
        return 0;
    }
    emitter->next += count;
    if (emitter->next > emitter->proto->registers)
    {
        emitter->proto->registers = emitter->next;
    }
    return base;
}

static bool promote(Emitter *emitter)
{
    Prototype *proto = emitter->proto;
    size_t capacity = 0;
    if (!mem_grow((void **)&proto->wide_code, &capacity, proto->length + 1, sizeof(*proto->wide_code), true))
    {
        emitter->compiler->status = ATOM_NO_MEMORY;
        return false;
    }
    for (size_t pc = 0; pc < proto->length; ++pc)
    {
        proto->wide_code[pc] = unpack_word(proto->code[pc]);
    }
    mem_free(proto->code);
    proto->code = NULL;
    proto->capacity = capacity;
    return true;
}

size_t emit_word(Emitter *emitter, Instruction instruction, Location loc)
{
    Prototype *proto = emitter->proto;
    if (emitter->compiler->status != ATOM_OK)
    {
        return 0;
    }
    if (proto->length >= UINT32_MAX)
    {
        compile_error(emitter->compiler, loc, "instruction count exceeds the bytecode representation");
        return 0;
    }
    size_t next = proto->length;
    bool bx = uses_abx(instruction.op);
    if (!proto->wide_code &&
        (next == UINT16_MAX || proto->registers > UINT8_MAX || proto->cells > UINT8_MAX ||
         proto->capture_count > UINT8_MAX || proto->iterators > UINT8_MAX || instruction.a > UINT8_MAX ||
         instruction.b > (bx ? UINT16_MAX : UINT8_MAX) || instruction.c > UINT8_MAX) &&
        !promote(emitter))
    {
        return 0;
    }
    bool stored =
        proto->wide_code
            ? mem_grow((void **)&proto->wide_code, &proto->capacity, next + 1, sizeof(*proto->wide_code), true)
            : mem_grow((void **)&proto->code, &proto->capacity, next + 1, sizeof(*proto->code), true);
    if (!stored ||
        !mem_grow(
            (void **)&proto->locations, &proto->location_capacity, next + 1, sizeof(*proto->locations), true))
    {
        emitter->compiler->status = ATOM_NO_MEMORY;
        return 0;
    }
    if (proto->wide_code)
    {
        proto->wide_code[next] = instruction;
    }
    else
    {
        proto->code[next] = bx ? abx(instruction.op, instruction.a, instruction.b)
                               : abc(instruction.op, instruction.a, instruction.b, instruction.c);
    }
    proto->locations[next] = loc;
    return proto->length++;
}

void patch(Emitter *emitter, size_t instruction, unsigned target)
{
    if (emitter->compiler->status != ATOM_OK)
    {
        return;
    }
    Prototype *proto = emitter->proto;
    if (!proto->wide_code && target > UINT16_MAX && !promote(emitter))
    {
        return;
    }
    if (proto->wide_code)
    {
        proto->wide_code[instruction].b = target;
    }
    else
    {
        Word old = proto->code[instruction];
        proto->code[instruction] = abx(op_of(old), a_of(old), target);
    }
}

unsigned literal(Emitter *emitter, AtomValue value, Location loc)
{
    Prototype *proto = emitter->proto;
    if (proto->constant_count >= UINT32_MAX)
    {
        compile_error(emitter->compiler, loc, "constant count exceeds the bytecode representation");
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

static bool stored_in_slot(const Emitter *emitter, const Binding *binding)
{
    return emitter->proto->binding_slots && binding->reg >= emitter->scope->parameter_count;
}

unsigned local_register(const Emitter *emitter, const Node *node)
{
    if (node->kind != N_NAME)
    {
        return UINT32_MAX;
    }
    Binding *binding = node->binding;
    if (!binding || binding->owner != emitter->scope || binding->cell != UINT32_MAX ||
        stored_in_slot(emitter, binding) ||
        (emitter->compiler->program->interactive && !binding->owner->parent))
    {
        return UINT32_MAX;
    }
    return binding->reg;
}

void emit_read(Emitter *emitter, Node *node, unsigned dest)
{
    Binding *binding = node->binding;
    Instruction word;
    if (!binding || (emitter->compiler->program->interactive && !binding->owner->parent))
    {
        word = ins_abx(OP_BUILTIN, dest, named_literal(emitter, node->name, node->loc));
    }
    else if (binding->owner != emitter->scope)
    {
        word = ins_abc(OP_UP_GET, dest, node->capture, 0);
    }
    else if (binding->cell != UINT32_MAX)
    {
        word = ins_abc(OP_LOCAL_GET, dest, binding->cell, 0);
    }
    else if (stored_in_slot(emitter, binding))
    {
        word = ins_abx(OP_SLOT_GET, dest, binding->reg - emitter->scope->parameter_count);
    }
    else
    {
        word = ins_abc(OP_READ, dest, binding->reg, 0);
    }
    emit_word(emitter, word, node->loc);
}

void emit_write(Emitter *emitter, Node *node, unsigned src)
{
    Binding *binding = node->binding;
    Instruction word;
    if (emitter->compiler->program->interactive && !emitter->scope->parent)
    {
        word = ins_abx(binding->constant ? OP_SESSION_CONST : OP_SESSION_STORE,
                       src,
                       named_literal(emitter, node->name, node->loc));
    }
    else if (binding->owner != emitter->scope)
    {
        word = ins_abc(OP_UP_SET, node->capture, src, 0);
    }
    else if (binding->cell != UINT32_MAX)
    {
        word = ins_abc(OP_LOCAL_SET, binding->cell, src, 0);
    }
    else if (stored_in_slot(emitter, binding))
    {
        word = ins_abx(OP_SLOT_SET, src, binding->reg - emitter->scope->parameter_count);
    }
    else
    {
        word = ins_abc(OP_MOVE, binding->reg, src, 0);
    }
    emit_word(emitter, word, node->loc);
}

unsigned emit_function(Compiler *compiler,
                       Scope *scope,
                       const char *name,
                       Node *parameters,
                       Node *body,
                       uint32_t parent,
                       Location loc)
{
    if (compiler->status != ATOM_OK)
    {
        return 0;
    }
    ProgramData *program = compiler->program;
    if (program->count >= UINT32_MAX)
    {
        compile_error(compiler, loc, "prototype count exceeds the bytecode representation");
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
    uint32_t index = (uint32_t)program->count;
    program->functions[program->count++] = proto;
    proto->name = name ? name : "<function>";
    proto->parent = parent;
    proto->index = index;
    if (index || !program->interactive)
    {
        if (scope->local_count > COMPACT_LOCALS)
        {
            proto->binding_slots = (uint32_t)(scope->local_count - scope->parameter_count);
            proto->registers = scope->parameter_count;
        }
        else
        {
            proto->registers = (uint32_t)scope->local_count;
        }
    }
    proto->cells = scope->cell_count;
    proto->capture_count = scope->capture_count;
    proto->receiver =
        parameters && !parameters->flag && !parameters->right && !strcmp(parameters->name, "self");
    if (compiler->vm->debug_step)
    {
        if (scope->capture_count > SIZE_MAX - scope->local_count)
        {
            compiler->status = ATOM_NO_MEMORY;
            return 0;
        }
        size_t count = scope->local_count + scope->capture_count;
        if (count)
        {
            proto->debug_bindings = mem_array(count, sizeof(*proto->debug_bindings), false);
            if (!proto->debug_bindings)
            {
                compiler->status = ATOM_NO_MEMORY;
                return 0;
            }
            for (unsigned i = 0; i < scope->local_count; ++i)
            {
                Binding *binding = scope->locals[i];
                bool slot = proto->binding_slots && binding->reg >= scope->parameter_count;
                proto->debug_bindings[i] =
                    (DebugBinding){ .name = binding->name,
                                    .slot = binding->cell != UINT32_MAX ? binding->cell
                                            : slot                      ? binding->reg - scope->parameter_count
                                                                        : binding->reg,
                                    .kind = binding->cell != UINT32_MAX ? DEBUG_CELL
                                            : slot                      ? DEBUG_SLOT
                                                                        : DEBUG_REGISTER };
            }
            for (unsigned i = 0; i < scope->capture_count; ++i)
            {
                proto->debug_bindings[scope->local_count + i] = (DebugBinding){
                    .name = scope->captures[i].binding->name, .slot = i, .kind = DEBUG_CAPTURE
                };
            }
            proto->debug_binding_count = count;
        }
    }
    if (scope->capture_count)
    {
        proto->captures = mem_array(scope->capture_count, sizeof(*proto->captures), true);
        if (!proto->captures)
        {
            compiler->status = ATOM_NO_MEMORY;
            return 0;
        }
        for (size_t i = 0; i < scope->capture_count; ++i)
        {
            proto->captures[i] = scope->captures[i].operand;
        }
    }
    Emitter emitter = {
        .compiler = compiler, .scope = scope, .proto = proto, .index = index, .next = proto->registers
    };
    if (parameters)
    {
        proto->parameter_cells = mem_array(scope->parameter_count, sizeof(*proto->parameter_cells), true);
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
            size_t present = emit_word(&emitter, ins_abx(OP_JSET, param->binding->reg, 0), param->loc);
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
        emit_word(&emitter, ins_abc(OP_NULL, reg, 0, 0), loc);
        emit_word(&emitter, ins_abc(OP_RETURN, reg, 0, 0), loc);
    }
    else if (!index)
    {
        emit_word(&emitter, ins_abc(OP_RETURN_MODULE, 0, 0, 0), loc);
    }
    else
    {
        unsigned ret = alloc_regs(&emitter, 1, loc);
        emit_word(&emitter, ins_abc(OP_NULL, ret, 0, 0), loc);
        emit_word(&emitter, ins_abc(OP_RETURN, ret, 0, 0), loc);
    }
    return index;
}

static void capture_debug_columns(ProgramData *program, const AtomSource *source)
{
    // Only supplementary characters change the column's width in UTF-16.
    const size_t limit = (1024 * 1024 - sizeof(DebugColumns)) / sizeof(Location);
    const unsigned char *bytes = (const unsigned char *)source->source;
    size_t count = 0;
    for (size_t i = 0; i < source->length && count <= limit; ++i)
    {
        count += bytes[i] >= 0xf0 && bytes[i] <= 0xf4;
    }
    if (!count)
    {
        return;
    }
    bool truncated = count > limit;
    count -= truncated;
    DebugColumns *columns = mem_atomic(sizeof(*columns) + count * sizeof(Location));
    if (!columns)
    {
        program->debug_columns_unavailable = true;
        return;
    }
    columns->count = count;
    columns->truncated = (Location){ 0 };
    Location loc = { 1, 1 };
    size_t saved = 0;
    for (size_t i = 0; i < source->length; ++i)
    {
        unsigned char byte = bytes[i];
        if (byte >= 0xf0 && byte <= 0xf4)
        {
            if (saved < count)
            {
                columns->supplementary[saved++] = loc;
                if (saved == count && !truncated)
                {
                    break;
                }
            }
            else
            {
                columns->truncated = loc;
                break;
            }
        }
        if (byte == '\n')
        {
            ++loc.line;
            loc.column = 1;
        }
        else if ((byte & 0xc0) != 0x80)
        {
            ++loc.column;
        }
    }
    program->debug_columns = columns;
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
    emit_function(&compiler, root, "<module>", NULL, body, UINT32_MAX, (Location){ 1, 1 });
    if (compiler.status != ATOM_OK)
    {
        return compiler.status;
    }
    status = bytecode_validate(vm, program);
    if (status == ATOM_OK)
    {
        if (vm->debug_step)
        {
            capture_debug_columns(program, source);
        }
        *out = program;
    }
    return status;
}
