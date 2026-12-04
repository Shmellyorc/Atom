#include "emit.h"
#include "atom_native.h"

AtomStatus
aot_emit_registry(const AtomProgram *program, const AtomNativePackage *package, AtomWrite write, void *context);
void aot_flush(Output *output)
{
    if (output->status == ATOM_OK && output->line.length &&
        !output->write(output->context, output->line.data, output->line.length))
    {
        output->status = ATOM_IO_ERROR;
    }
    output->line.length = 0;
}

static bool encoded_byte(void *context, const char *data, size_t size)
{
    static const char hex_digits[] = "0123456789abcdef";
    Output *out = context;
    for (size_t i = 0; i < size && out->status == ATOM_OK; ++i)
    {
        unsigned byte = (unsigned char)data[i];
        char token[] = { '0', 'x', hex_digits[byte >> 4], hex_digits[byte & 0x0f], ',' };
        if (!buf_write(&out->line, token, sizeof(token)))
        {
            out->status = ATOM_NO_MEMORY;
        }
        if (out->line.length >= 80)
        {
            if (!buf_write(&out->line, "\n", 1))
            {
                out->status = ATOM_NO_MEMORY;
            }
            aot_flush(out);
        }
    }
    return out->status == ATOM_OK;
}

static void tick(Output *out, const Prototype *f, size_t pc)
{
    LINE(out,
         "    next = atom_native_account(f, %zu, %s);\n    if (next < 0) return next;\n",
         pc,
         native_poll_at(f->code[pc], pc) ? "true" : "false");
}

static void runtime_step(Output *out, size_t pc, size_t length, const char *helper)
{
    LINE(out, "    next = %s(f, %zu);\n", helper, pc);
    if (pc + 1 < length)
    {
        LINE(out, "    if (next == %zu) goto l%zu;\n", pc + 1, pc + 1);
    }
    LINE(out, "    goto resume;\n");
}

static void fallback(Output *out, size_t pc, size_t length)
{
    runtime_step(out, pc, length, "atom_native_step");
}

static void instruction(Output *out, const Prototype *f, size_t pc, const AtomValue *hints)
{
    Word w = f->code[pc];
    unsigned a = a_of(w), b = b_of(w), c = c_of(w), x = x_of(w);
    LINE(out, "l%zu: ;\n", pc);
    switch (op_of(w))
    {
    case OP_RETURN:
        LINE(out,
             "    if ((unsigned)r[%u].type != ATOM_NATIVE_UNSET)\n"
             "    {\n"
             "        return atom_native_return(f, %zu, r[%u]);\n"
             "    }\n",
             a,
             pc,
             a);
        fallback(out, pc, f->length);
        break;
    case OP_CALL:
        runtime_step(out, pc, f->length, "atom_native_call");
        break;
    case OP_LOCAL_GET:
    case OP_LOCAL_SET:
    case OP_UP_GET:
    case OP_UP_SET:
        runtime_step(out, pc, f->length, "atom_native_binding");
        break;
    case OP_GET:
    case OP_MEMBER:
    case OP_SET:
        runtime_step(out, pc, f->length, "atom_native_access");
        break;
    case OP_RECORD_ADD:
    case OP_RECORD_SUB:
    case OP_RECORD_MUL:
    {
        if (pc + 1 == f->length)
        {
            fallback(out, pc, f->length);
            break;
        }
        Op op = op_of(w);
        LINE(out, "    if (atom_native_record_pair(f, %u, %u)) {\n", a, x);
        tick(out, f, pc);
        LINE(out,
             "    double a, b;\n    memcpy(&a, f->record.left, sizeof(a));\n"
             "    memcpy(&b, f->record.right, sizeof(b));\n    a = a %c b;\n"
             "    memcpy(f->record.left, &a, sizeof(a));\n    goto l%zu;\n    }\n",
             op == OP_RECORD_ADD   ? '+'
             : op == OP_RECORD_SUB ? '-'
                                   : '*',
             pc + 1);
        fallback(out, pc, f->length);
        break;
    }
    case OP_NEXT:
    case OP_NEXT_VALUE:
        if (pc + 1 == f->length)
        {
            fallback(out, pc, f->length);
            break;
        }
        if (op_of(w) == OP_NEXT_VALUE)
        {
            NativeRangePlan plan;
            if (native_range_plan(f, pc, hints, &plan))
            {
                aot_emit_range(out, f, pc, &plan);
            }
        }
        LINE(out,
             "    {\n        AtomNativeIterator *items = *f->iterators;\n"
             "        if (items && atom_iter_fast(items + %u)) {\n",
             b);
        tick(out, f, pc);
        if (op_of(w) == OP_NEXT)
        {
            LINE(out, "    bool more = atom_iter_advance(items + %u, r + %u, r + %u);\n", b, c, c + 1);
        }
        else
        {
            LINE(out,
                 "    AtomValue item;\n    bool more = atom_iter_advance(items + %u, NULL, &item);\n"
                 "    if (more) r[%u] = item;\n",
                 b,
                 c);
        }
        LINE(out,
             "    r[%u] = (AtomValue){.type=ATOM_BOOL,.as.boolean=more};\n"
             "    goto l%zu;\n        }\n    }\n",
             a,
             pc + 1);
        fallback(out, pc, f->length);
        break;
    case OP_NULL:
    case OP_LOAD:
    case OP_MOVE:
        if (pc + 1 == f->length)
        {
            fallback(out, pc, f->length);
            break;
        }
        tick(out, f, pc);
        if (op_of(w) == OP_NULL)
        {
            LINE(out, "    r[%u] = (AtomValue){0};\n", a);
        }
        else if (op_of(w) == OP_LOAD)
        {
            LINE(out, "    r[%u] = constants[%u];\n", a, x);
        }
        else
        {
            LINE(out, "    r[%u] = r[%u];\n", a, b);
        }
        LINE(out, "    goto l%zu;\n", pc + 1);
        break;
    case OP_READ:
        if (pc + 1 == f->length)
        {
            fallback(out, pc, f->length);
            break;
        }
        LINE(out, "    if ((unsigned)r[%u].type != ATOM_NATIVE_UNSET) {\n", b);
        tick(out, f, pc);
        LINE(out, "    r[%u] = r[%u];\n    goto l%zu;\n    }\n", a, b, pc + 1);
        fallback(out, pc, f->length);
        break;
    case OP_ADD:
    case OP_SUB:
    case OP_MUL:
    case OP_MOD:
    {
        if (pc + 1 == f->length)
        {
            fallback(out, pc, f->length);
            break;
        }
        Op op = op_of(w);
        const char *function = op == OP_ADD   ? "atom_add_i64"
                               : op == OP_SUB ? "atom_sub_i64"
                               : op == OP_MUL ? "atom_mul_i64"
                                              : "atom_mod_i64";
        LINE(out,
             "    if (r[%u].type == ATOM_INT && r[%u].type == ATOM_INT) {\n"
             "        int64_t answer;\n"
             "        if (%s(r[%u].as.integer, r[%u].as.integer, &answer)) {\n",
             b,
             c,
             function,
             b,
             c);
        tick(out, f, pc);
        LINE(out,
             "    r[%u] = (AtomValue){.type=ATOM_INT,.as.integer=answer};\n"
             "    goto l%zu;\n        }\n    }\n",
             a,
             pc + 1);
        if (op != OP_MOD)
        {
            LINE(out,
                 "    if ((r[%u].type == ATOM_FLOAT && (r[%u].type == ATOM_FLOAT || r[%u].type == ATOM_INT)) "
                 "||\n"
                 "        (r[%u].type == ATOM_INT && r[%u].type == ATOM_FLOAT)) {\n",
                 b,
                 c,
                 c,
                 b,
                 c);
            tick(out, f, pc);
            LINE(out,
                 "    double left = r[%u].type == ATOM_INT ? (double)r[%u].as.integer : r[%u].as.real;\n"
                 "    double right = r[%u].type == ATOM_INT ? (double)r[%u].as.integer : r[%u].as.real;\n"
                 "    r[%u] = (AtomValue){.type=ATOM_FLOAT,.as.real=left %c right};\n"
                 "    goto l%zu;\n    }\n",
                 b,
                 b,
                 b,
                 c,
                 c,
                 c,
                 a,
                 op == OP_ADD   ? '+'
                 : op == OP_SUB ? '-'
                                : '*',
                 pc + 1);
        }
        fallback(out, pc, f->length);
        break;
    }
    case OP_EQ:
    case OP_NE:
    case OP_LT:
    case OP_LE:
    case OP_GT:
    case OP_GE:
    {
        if (pc + 1 == f->length)
        {
            fallback(out, pc, f->length);
            break;
        }
        static const char *const operators[] = { "==", "!=", "<", "<=", ">", ">=" };
        LINE(out, "    if (r[%u].type == ATOM_INT && r[%u].type == ATOM_INT) {\n", b, c);
        tick(out, f, pc);
        LINE(out,
             "    r[%u] = (AtomValue){.type=ATOM_BOOL,.as.boolean=r[%u].as.integer %s r[%u].as.integer};\n"
             "    goto l%zu;\n    }\n",
             a,
             b,
             operators[op_of(w) - OP_EQ],
             c,
             pc + 1);
        fallback(out, pc, f->length);
        break;
    }
    case OP_JUMP:
        tick(out, f, pc);
        LINE(out, "    goto l%u;\n", x);
        break;
    case OP_JTRUE:
    case OP_JFALSE:
    case OP_JNULL:
    case OP_JSET:
    {
        if (pc + 1 == f->length)
        {
            fallback(out, pc, f->length);
            break;
        }
        Op op = op_of(w);
        if (op != OP_JSET)
        {
            LINE(out, "    if ((unsigned)r[%u].type != ATOM_NATIVE_UNSET) {\n", a);
        }
        tick(out, f, pc);
        if (op == OP_JSET)
        {
            LINE(out, "    if ((unsigned)r[%u].type != ATOM_NATIVE_UNSET) {\n", a);
        }
        if (op == OP_JNULL)
        {
            LINE(out, "    if (r[%u].type == ATOM_NULL) {\n", a);
        }
        if (op == OP_JTRUE || op == OP_JFALSE)
        {
            LINE(out,
                 "    if (%s(r[%u].type != ATOM_NULL && "
                 "(r[%u].type != ATOM_BOOL || r[%u].as.boolean))) {\n",
                 op == OP_JFALSE ? "!" : "",
                 a,
                 a,
                 a);
        }
        LINE(out,
             "        goto l%u;\n    }\n"
             "    goto l%zu;\n",
             x,
             pc + 1);
        if (op != OP_JSET)
        {
            LINE(out, "    }\n");
            fallback(out, pc, f->length);
        }
        break;
    }
    default:
        fallback(out, pc, f->length);
        break;
    }
}

bool atom_visit_file_imports(const AtomProgram *program, AtomImportVisitor visitor, void *context)
{
    if (!program || !visitor)
    {
        return false;
    }
    for (size_t i = 0; i < program->data->count; ++i)
    {
        const Prototype *function = program->data->functions[i];
        for (size_t j = 0; j < function->length; ++j)
        {
            Word word = function->code[j];
            if (op_of(word) != OP_IMPORT_FILE)
            {
                continue;
            }
            const char *name;
            size_t length;
            if (!atom_string_bytes(function->constants[x_of(word)], &name, &length) ||
                memchr(name, 0, length) || !visitor(context, program->data->filename, name))
            {
                return false;
            }
        }
    }
    return true;
}

static bool *resume_entries(const Prototype *prototype)
{
    bool *entries = mem_atomic(prototype->length * sizeof(*entries));
    if (!entries)
    {
        return NULL;
    }

    memset(entries, 0, prototype->length * sizeof(*entries));
    entries[0] = true;

    // A native frame starts at zero, resumes after a suspended call or yield,
    // or transfers to a handler. Ordinary fallback steps go directly to the next label.
    for (size_t pc = 0; pc < prototype->length; ++pc)
    {
        Word instruction = prototype->code[pc];
        Op opcode = op_of(instruction);
        if (opcode == OP_CALL || opcode == OP_CALL_LIST || opcode == OP_YIELD)
        {
            if (pc + 1 < prototype->length)
            {
                entries[pc + 1] = true;
            }
        }
        else if (opcode == OP_TRY || (opcode >= OP_JUMP && opcode <= OP_JSET))
        {
            entries[x_of(instruction)] = true;
        }
    }

    return entries;
}

static AtomStatus emit_program(Output *out, const AtomProgram *program, size_t index)
{
    LINE(out, "static const unsigned char bytecode_%zu[] = {\n", index);
    AtomStatus status = atom_encode(program, encoded_byte, out);
    if (out->status != ATOM_OK)
    {
        return out->status;
    }
    if (status != ATOM_OK)
    {
        return status;
    }
    LINE(out, "\n};\n");
    for (size_t i = 0; i < program->data->count && out->status == ATOM_OK; ++i)
    {
        const Prototype *f = program->data->functions[i];
        bool *entries = resume_entries(f);
        if (!entries)
        {
            return ATOM_NO_MEMORY;
        }
        LINE(out,
             "\nstatic int function_%zu_%zu(AtomNativeFrame *f)\n{\n"
             "    AtomValue *r = atom_native_registers(f);\n"
             "    const AtomValue *constants = atom_native_constants(f);\n"
             "    (void)r;\n    (void)constants;\n    int next = atom_native_pc(f);\n    goto resume;\n",
             index,
             i);
        // Earlier literals provide speculative types. The generated loop checks the actual values.
        AtomValue hints[256] = { 0 };
        for (size_t pc = 0; pc < f->length; ++pc)
        {
            Word word = f->code[pc];
            instruction(out, f, pc, hints);
            if (op_of(word) == OP_LOAD)
            {
                hints[a_of(word)].type = f->constants[x_of(word)].type;
            }
            if (op_of(word) == OP_MOVE || op_of(word) == OP_READ)
            {
                hints[a_of(word)].type = hints[b_of(word)].type;
            }
        }
        LINE(out, "resume:\n    switch (next) {\n");
        for (size_t pc = 0; pc < f->length; ++pc)
        {
            if (entries[pc])
            {
                LINE(out, "    case %zu: goto l%zu;\n", pc, pc);
            }
        }
        LINE(out, "    default: return next;\n    }\n}\n");
    }
    LINE(out, "\nstatic const AtomNativeEntry functions_%zu[] = {\n", index);
    for (size_t i = 0; i < program->data->count; ++i)
    {
        LINE(out, "    function_%zu_%zu,\n", index, i);
    }
    LINE(out, "};\n");
    return out->status;
}

AtomStatus atom_emit_packaged_c(const AtomProgram *program,
                                const AtomNativePackage *package,
                                AtomWrite write,
                                void *context)
{
    if (!program || !write ||
        (package && ((package->size && !package->data) || (package->module_count && !package->modules))))
    {
        return ATOM_IO_ERROR;
    }
    Output out = { .write = write, .context = context };
    LINE(&out,
         "#include <atom_native_iter.h>\n#include <stdio.h>\n\n"
         "#if ATOM_NATIVE_ABI != %u\n#error Incompatible Atom native ABI\n#endif\n",
         ATOM_NATIVE_ABI);
    AtomStatus status = emit_program(&out, program, 0);
    if (status != ATOM_OK)
    {
        return status;
    }
    if (package && package->size)
    {
        LINE(&out, "static const unsigned char package_data[] = {\n");
        encoded_byte(&out, package->data, package->size);
        LINE(&out, "\n};\n");
    }
    if (package && package->module_count)
    {
        for (size_t i = 0; i < package->module_count; ++i)
        {
            const AtomProgram *module = package->modules[i];
            if (!module)
            {
                return ATOM_IO_ERROR;
            }
            status = emit_program(&out, module, i + 1);
            if (status != ATOM_OK)
            {
                return status;
            }
            LINE(&out, "static const char module_name_%zu[] = {\n", i + 1);
            encoded_byte(&out, module->data->filename, strlen(module->data->filename) + 1);
            LINE(&out, "\n};\n");
        }
        LINE(&out, "static const AtomNativeModule native_modules[] = {\n");
        for (size_t i = 1; i <= package->module_count; ++i)
        {
            LINE(&out,
                 "    {module_name_%zu, bytecode_%zu, sizeof(bytecode_%zu), functions_%zu, %zu},\n",
                 i,
                 i,
                 i,
                 i,
                 package->modules[i - 1]->data->count);
        }
        LINE(&out, "};\n");
    }
    if (out.status == ATOM_OK && package && package->size && package->prune_modules)
    {
        status = aot_emit_registry(program, package, write, context);
        if (status != ATOM_OK)
        {
            return status;
        }
    }
    LINE(&out,
         "static bool console(void *context, const char *bytes, size_t length)\n"
         "{\n    (void)context;\n    return fwrite(bytes,1,length,stdout)==length;\n}\n"
         "static int atom_main(int argc, char **argv)\n{\n"
         "    AtomConfig config = {.write=console,.allow_files=true,.allow_ffi=true,"
         ".allow_process=true,.allow_network=true,.argc=(size_t)(argc-1),.argv=(const char *const *)(argv+1),"
         ".share_loaders_with_workers=true,"
         ".load_module=atom_file_module_load,.release_module=atom_file_module_release};\n");
    if (package && package->size)
    {
        LINE(&out,
             "    AtomPackage package;\n"
             "    if (!atom_package_open(&package,package_data,sizeof(package_data))) return 1;\n"
             "    atom_package_config(&package,&config);\n");
    }
    LINE(&out, "    AtomVM *vm = atom_vm_new(&config);\n    if (!vm) return 1;\n");
    if (package && package->module_count)
    {
        LINE(&out,
             "    if (!atom_set_native_modules(vm,ATOM_NATIVE_ABI,native_modules,"
             "sizeof(native_modules)/sizeof(native_modules[0]))) { atom_vm_free(vm); return 1; }\n");
    }
    LINE(&out,
         "    AtomProgram *program = NULL;\n"
         "    AtomStatus status = atom_decode(vm,bytecode_0,sizeof(bytecode_0),&program);\n"
         "    if (status == ATOM_OK) status = atom_run_native(vm,program,ATOM_NATIVE_ABI,"
         "sizeof(functions_0)/sizeof(functions_0[0]),functions_0,NULL);\n"
         "    if (status != ATOM_OK) {\n"
         "        const AtomDiagnostic *d = atom_diagnostic(vm);\n"
         "        fprintf(stderr,\"%%s:%%u:%%u: error: %%s\\n\","
         "d->filename?d->filename:\"Atom\",d->line,d->column,d->message?d->message:\"execution failed\");\n"
         "        if (d->trace) fputs(d->trace,stderr);\n"
         "    }\n    atom_program_free(program);\n    atom_vm_free(vm);\n"
         "    return status == ATOM_OK ? 0 : 1;\n}\n"
         "int main(int argc, char **argv)\n{\n"
         "#ifdef _WIN32\n    (void)argc;\n    (void)argv;\n    return atom_windows_main(atom_main);\n"
         "#else\n    return atom_main(argc, argv);\n#endif\n}\n");
    return out.status;
}

AtomStatus atom_emit_c(const AtomProgram *program, AtomWrite write, void *context)
{
    return atom_emit_packaged_c(program, NULL, write, context);
}
