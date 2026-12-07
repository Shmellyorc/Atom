#include "bytecode.h"
#include "vm/vm.h"
#include <float.h>

_Static_assert(sizeof(double) == 8 && DBL_MANT_DIG == 53 && DBL_MAX_EXP == 1024,
               "Atom bytecode requires IEEE 754 binary64");

enum
{
    VERSION_COMPACT = 4,
    VERSION_BINDING_SLOTS = 5,
    VERSION_WIDE = 6
};
static const unsigned char signature[8] = { 'A', 'T', 'O', 'M', 'B', VERSION_COMPACT, 0, 0 };

typedef struct
{
    AtomWrite write;
    void *context;
    bool ok;
} Writer;
typedef struct
{
    const unsigned char *bytes;
    size_t left;
    bool ok;
} Reader;

static void send(Writer *w, const void *data, size_t size)
{
    if (w->ok && size)
    {
        w->ok = w->write(w->context, data, size);
    }
}

static void number(Writer *w, uint64_t value, unsigned width)
{
    unsigned char bytes[8];
    for (unsigned i = 0; i < width; ++i)
    {
        bytes[i] = (unsigned char)(value >> (i * 8));
    }
    send(w, bytes, width);
}

static const unsigned char *receive(Reader *r, size_t size)
{
    if (!r->ok || size > r->left)
    {
        r->ok = false;
        return NULL;
    }
    const unsigned char *bytes = r->bytes;
    r->bytes += size;
    r->left -= size;
    return bytes;
}

static uint64_t integer(Reader *r, unsigned width)
{
    const unsigned char *bytes = receive(r, width);
    uint64_t value = 0;
    if (bytes)
    {
        for (unsigned i = 0; i < width; ++i)
        {
            value |= (uint64_t)bytes[i] << (i * 8);
        }
    }
    return value;
}

static void text(Writer *w, const char *data, size_t length)
{
    if (length > UINT32_MAX)
    {
        w->ok = false;
        return;
    }
    number(w, length, 4);
    send(w, data, length);
}

static void encode_constant(Writer *w, AtomValue value)
{
    number(w, (unsigned)value.type, 1);
    switch (value.type)
    {
    case ATOM_NULL:
        break;
    case ATOM_BOOL:
        number(w, value.as.boolean, 1);
        break;
    case ATOM_INT:
        number(w, (uint64_t)value.as.integer, 8);
        break;
    case ATOM_UINT:
        number(w, value.as.unsigned_integer, 8);
        break;
    case ATOM_FLOAT:
    {
        uint64_t bits;
        memcpy(&bits, &value.as.real, 8);
        number(w, bits, 8);
        break;
    }
    case ATOM_CHAR:
        number(w, value.as.character, 4);
        break;
    case ATOM_STRING:
    {
        String *s = (String *)value.as.object;
        text(w, s->bytes, s->length);
        break;
    }
    default:
        w->ok = false;
        break;
    }
}

AtomStatus atom_encode(const AtomProgram *program, AtomWrite write, void *context)
{
    if (!program || !write || program->data->interactive)
    {
        return ATOM_IO_ERROR;
    }
    const ProgramData *data = program->data;
    Writer w = { write, context, true };
    unsigned version = data->count > UINT16_MAX ? VERSION_WIDE : VERSION_COMPACT;
    for (size_t i = 0; i < data->count && version != VERSION_WIDE; ++i)
    {
        const Prototype *f = data->functions[i];
        if (f->wide_code || f->constant_count > UINT16_MAX || f->binding_slots > (uint32_t)UINT16_MAX + 1)
        {
            version = VERSION_WIDE;
        }
        else if (f->binding_slots)
        {
            version = VERSION_BINDING_SLOTS;
        }
    }
    bool extended = version == VERSION_WIDE;
    unsigned count_width = extended ? 4 : 2, slot_width = extended ? 4 : 1;
    unsigned char header[sizeof(signature)];
    memcpy(header, signature, sizeof(header));
    header[5] = (unsigned char)version;
    send(&w, header, sizeof(header));
    text(&w, data->filename, strlen(data->filename));
    number(&w, data->count, count_width);
    for (size_t i = 0; i < data->count && w.ok; ++i)
    {
        const Prototype *f = data->functions[i];
        text(&w, f->name, strlen(f->name));
        number(&w, i || extended ? f->parent : UINT16_MAX, count_width);
        number(&w, f->registers, slot_width);
        number(&w, f->parameters, slot_width);
        number(&w, f->required, slot_width);
        number(&w, f->cells, slot_width);
        number(&w, f->capture_count, slot_width);
        number(&w, f->iterators, slot_width);
        number(&w, f->variadic | (f->receiver << 1) | ((f->wide_code != NULL) << 2), 1);
        number(&w, f->constant_count, count_width);
        number(&w, f->length, count_width);
        if (version >= VERSION_BINDING_SLOTS)
        {
            number(&w, f->binding_slots, 4);
        }
        for (size_t j = 0; j < f->parameters; ++j)
        {
            uint32_t cell = f->parameter_cells[j];
            number(&w, !extended && cell == UINT32_MAX ? UINT8_MAX : cell, slot_width);
        }
        for (size_t j = 0; j < f->capture_count; ++j)
        {
            number(&w, f->captures[j].slot, slot_width);
            number(&w, f->captures[j].parent_cell, 1);
        }
        for (size_t j = 0; j < f->constant_count; ++j)
        {
            encode_constant(&w, f->constants[j]);
        }
        for (size_t j = 0; j < f->length; ++j)
        {
            if (f->wide_code)
            {
                Instruction ins = f->wide_code[j];
                number(&w, ins.op, 4);
                number(&w, ins.a, 4);
                number(&w, ins.b, 4);
                number(&w, ins.c, 4);
            }
            else
            {
                number(&w, f->code[j], 4);
            }
            number(&w, f->locations[j].line, 4);
            number(&w, f->locations[j].column, 4);
        }
    }
    return w.ok ? ATOM_OK : ATOM_IO_ERROR;
}

static AtomStatus decode_constant(Reader *r, AtomValue *value)
{
    uint64_t bits, kind = integer(r, 1);
    switch (kind)
    {
    case ATOM_NULL:
        *value = atom_null();
        break;
    case ATOM_BOOL:
        bits = integer(r, 1);
        if (bits > 1)
        {
            return ATOM_BYTECODE_ERROR;
        }
        *value = atom_bool(bits != 0);
        break;
    case ATOM_INT:
        bits = integer(r, 8);
        *value = atom_int(bits <= INT64_MAX ? (int64_t)bits : -1 - (int64_t)(UINT64_MAX - bits));
        break;
    case ATOM_UINT:
        *value = atom_uint(integer(r, 8));
        break;
    case ATOM_FLOAT:
    {
        bits = integer(r, 8);
        double real;
        memcpy(&real, &bits, 8);
        *value = atom_float(real);
        break;
    }
    case ATOM_CHAR:
        if (atom_char((uint32_t)integer(r, 4), value) != ATOM_OK)
        {
            return ATOM_BYTECODE_ERROR;
        }
        break;
    case ATOM_STRING:
    {
        size_t size = (size_t)integer(r, 4);
        const unsigned char *bytes = receive(r, size);
        if (!bytes)
        {
            return ATOM_BYTECODE_ERROR;
        }
        AtomStatus status = atom_string((const char *)bytes, size, value);
        if (status == ATOM_NO_MEMORY)
        {
            return status;
        }
        if (status != ATOM_OK)
        {
            return ATOM_BYTECODE_ERROR;
        }
        break;
    }
    default:
        return ATOM_BYTECODE_ERROR;
    }
    return r->ok ? ATOM_OK : ATOM_BYTECODE_ERROR;
}

static AtomStatus name(Reader *r, const char **out)
{
    size_t size = (size_t)integer(r, 4);
    const char *bytes = (const char *)receive(r, size);
    if (!bytes || !size || memchr(bytes, 0, size))
    {
        return ATOM_BYTECODE_ERROR;
    }
    *out = mem_text(bytes, size);
    return *out ? ATOM_OK : ATOM_NO_MEMORY;
}

static bool section_fits(size_t *left, size_t count, size_t width)
{
    if (count > *left / width)
    {
        return false;
    }
    *left -= count * width;
    return true;
}

static AtomStatus decode_function(Reader *r, unsigned version, Prototype **out)
{
    Prototype *f = mem_alloc(sizeof(*f));
    if (!f)
    {
        return ATOM_NO_MEMORY;
    }
    AtomStatus status = name(r, &f->name);
    if (status != ATOM_OK)
    {
        return status;
    }
    bool extended = version == VERSION_WIDE;
    unsigned count_width = extended ? 4 : 2, slot_width = extended ? 4 : 1;
    f->parent = (uint32_t)integer(r, count_width);
    if (!extended && f->parent == UINT16_MAX)
    {
        f->parent = UINT32_MAX;
    }
    f->registers = (uint32_t)integer(r, slot_width);
    f->parameters = (uint32_t)integer(r, slot_width);
    f->required = (uint32_t)integer(r, slot_width);
    f->cells = (uint32_t)integer(r, slot_width);
    f->capture_count = (uint32_t)integer(r, slot_width);
    f->iterators = (uint32_t)integer(r, slot_width);
    unsigned flags = (unsigned)integer(r, 1);
    f->variadic = (flags & 1) != 0;
    f->receiver = (flags & 2) != 0;
    bool wide = (flags & 4) != 0;
    f->constant_count = (size_t)integer(r, count_width);
    f->length = (size_t)integer(r, count_width);
    if (version >= VERSION_BINDING_SLOTS)
    {
        f->binding_slots = (uint32_t)integer(r, 4);
    }
    size_t left = r->left, instruction_width = wide ? 24 : 12;
    if (!r->ok || !f->length || flags > (extended ? 7u : 3u) ||
        (!extended && f->binding_slots > (uint32_t)UINT16_MAX + 1) ||
        !section_fits(&left, f->parameters, slot_width) ||
        !section_fits(&left, f->capture_count, slot_width + 1) || !section_fits(&left, f->constant_count, 1) ||
        !section_fits(&left, f->length, instruction_width))
    {
        return ATOM_BYTECODE_ERROR;
    }
    if (f->parameters)
    {
        f->parameter_cells = mem_array(f->parameters, sizeof(*f->parameter_cells), true);
        if (!f->parameter_cells)
        {
            return ATOM_NO_MEMORY;
        }
        for (size_t i = 0; i < f->parameters; ++i)
        {
            uint32_t cell = (uint32_t)integer(r, slot_width);
            f->parameter_cells[i] = !extended && cell == UINT8_MAX ? UINT32_MAX : cell;
        }
    }
    if (f->capture_count)
    {
        f->captures = mem_array(f->capture_count, sizeof(*f->captures), true);
        if (!f->captures)
        {
            return ATOM_NO_MEMORY;
        }
        for (size_t i = 0; i < f->capture_count; ++i)
        {
            uint32_t slot = (uint32_t)integer(r, slot_width);
            unsigned direct = (unsigned)integer(r, 1);
            if (direct > 1)
            {
                return ATOM_BYTECODE_ERROR;
            }
            f->captures[i] = (Capture){ slot, direct != 0 };
        }
    }
    if (f->constant_count)
    {
        f->constants = mem_array(f->constant_count, sizeof(*f->constants), false);
        if (!f->constants)
        {
            return ATOM_NO_MEMORY;
        }
        for (size_t i = 0; i < f->constant_count; ++i)
        {
            status = decode_constant(r, f->constants + i);
            if (status != ATOM_OK)
            {
                return status;
            }
        }
    }
    left = r->left;
    if (!section_fits(&left, f->length, instruction_width))
    {
        return ATOM_BYTECODE_ERROR;
    }
    if (wide)
    {
        f->wide_code = mem_array(f->length, sizeof(*f->wide_code), true);
    }
    else
    {
        f->code = mem_array(f->length, sizeof(*f->code), true);
    }
    f->locations = mem_array(f->length, sizeof(*f->locations), true);
    if (!(wide ? f->wide_code != NULL : f->code != NULL) || !f->locations)
    {
        return ATOM_NO_MEMORY;
    }
    for (size_t i = 0; i < f->length; ++i)
    {
        if (wide)
        {
            Instruction *ins = f->wide_code + i;
            ins->op = (uint32_t)integer(r, 4);
            ins->a = (uint32_t)integer(r, 4);
            ins->b = (uint32_t)integer(r, 4);
            ins->c = (uint32_t)integer(r, 4);
        }
        else
        {
            f->code[i] = (Word)integer(r, 4);
        }
        f->locations[i].line = (uint32_t)integer(r, 4);
        f->locations[i].column = (uint32_t)integer(r, 4);
    }
    *out = f;
    return ATOM_OK;
}

static AtomStatus decode(AtomVM *vm, const void *bytes, size_t length, AtomProgram **out)
{
    if (!vm || !out)
    {
        return ATOM_BYTECODE_ERROR;
    }
    *out = NULL;
    if (!vm->active)
    {
        vm_clear(vm);
    }
    Reader r = { bytes, length, bytes != NULL };
    const unsigned char *magic = receive(&r, sizeof(signature));
    if (!magic || memcmp(magic, signature, 5) || magic[6] || magic[7] ||
        (magic[5] < VERSION_COMPACT || magic[5] > VERSION_WIDE))
    {
        return vm_fail(vm, ATOM_BYTECODE_ERROR, NULL, (Location){ 0 }, "invalid bytecode header or version");
    }
    ProgramData *data = mem_alloc(sizeof(*data));
    if (!data)
    {
        return ATOM_NO_MEMORY;
    }
    AtomStatus status = name(&r, &data->filename);
    if (status == ATOM_OK)
    {
        unsigned version = magic[5];
        bool extended = version == VERSION_WIDE, have_slots = false;
        data->count = (size_t)integer(&r, extended ? 4 : 2);
        size_t minimum_prototype = extended ? 58 : version == VERSION_BINDING_SLOTS ? 34 : 30;
        if (!data->count || data->count > r.left / minimum_prototype)
        {
            status = ATOM_BYTECODE_ERROR;
        }
        else
        {
            data->functions = mem_array(data->count, sizeof(*data->functions), false);
            if (!data->functions)
            {
                return ATOM_NO_MEMORY;
            }
            for (size_t i = 0; i < data->count && status == ATOM_OK; ++i)
            {
                status = decode_function(&r, version, data->functions + i);
                if (status == ATOM_OK)
                {
                    data->functions[i]->index = (uint32_t)i;
                    have_slots |= data->functions[i]->binding_slots != 0;
                }
            }
        }
        if (status == ATOM_OK && version == VERSION_BINDING_SLOTS && !have_slots)
        {
            status = ATOM_BYTECODE_ERROR;
        }
    }
    if (status != ATOM_OK || r.left || !r.ok)
    {
        return vm_fail(vm,
                       status == ATOM_NO_MEMORY ? status : ATOM_BYTECODE_ERROR,
                       data->filename,
                       (Location){ 0 },
                       "invalid or incomplete bytecode");
    }
    status = bytecode_validate(vm, data);
    return status == ATOM_OK ? program_handle(vm, data, out) : status;
}

AtomStatus atom_decode(AtomVM *vm, const void *bytes, size_t length, AtomProgram **out)
{
    HeapBudget *saved = heap_enter(vm ? vm->heap : NULL);
    AtomStatus status = decode(vm, bytes, length, out);
    heap_enter(saved);
    return status;
}
