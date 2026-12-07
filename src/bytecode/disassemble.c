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
        if (!buf_format(&line,
                        "\n%zu %s (%u registers, %u captures%s)\n",
                        i,
                        f->name,
                        f->registers,
                        f->capture_count,
                        f->wide_code ? ", wide bytecode" : ""))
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
            Instruction instruction = instruction_at(f, j);
            Op op = instruction.op;
            line.length = 0;
            if (!buf_format(
                    &line, "%5zu  %4u:%-3u  %-14s %3u ", j, loc.line, loc.column, names[op], instruction.a) ||
                !(uses_abx(op) ? buf_format(&line, "%5u\n", instruction.b)
                               : buf_format(&line, "%3u %3u\n", instruction.b, instruction.c)))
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
