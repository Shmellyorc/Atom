#include "bytecode.h"

AtomStatus atom_disassemble(const AtomProgram *program, AtomWrite write, void *context)
{
    if (!program || !write)
    {
        return ATOM_IO_ERROR;
    }
    static const char *const names[] = {
#define NAME(op) #op,
        OPERATIONS(NAME)
#undef NAME
    };
    Buffer line = { 0 };
    const ProgramData *data = program->data;
    for (size_t i = 0; i < data->count; ++i)
    {
        const Prototype *f = data->functions[i];
        if (!buf_format(
                &line, "\n%zu %s (%u registers, %u captures)\n", i, f->name, f->registers, f->capture_count))
        {
            return ATOM_NO_MEMORY;
        }
        if (!write(context, line.data, line.length))
        {
            return ATOM_IO_ERROR;
        }
        for (size_t j = 0; j < f->length; ++j)
        {
            Location loc = f->locations[j];
            Word w = f->code[j];
            Op op = op_of(w);
            line.length = 0;
            bool wide = op == OP_LOAD || op == OP_CLOSURE || op == OP_BUILTIN || op == OP_ARRAY_RESERVE ||
                        op == OP_DICT || (op >= OP_JUMP && op <= OP_JSET) ||
                        (op >= OP_IMPORT && op <= OP_TRY) || (op >= OP_RECORD_ADD && op <= OP_RECORD_MUL);
            if (!buf_format(&line, "%5zu  %4u:%-3u  %-14s %3u ", j, loc.line, loc.column, names[op], a_of(w)) ||
                !(wide ? buf_format(&line, "%5u\n", x_of(w))
                       : buf_format(&line, "%3u %3u\n", b_of(w), c_of(w))))
            {
                return ATOM_NO_MEMORY;
            }
            if (!write(context, line.data, line.length))
            {
                return ATOM_IO_ERROR;
            }
        }
        line.length = 0;
    }
    return ATOM_OK;
}
