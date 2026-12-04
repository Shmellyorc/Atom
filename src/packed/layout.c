#include "packed.h"
#include "vm/vm.h"
#include <stdalign.h>

#define PRIMITIVES(X) \
    X(I8, int8_t) X(I16, int16_t) X(I32, int32_t) X(I64, int64_t) \
    X(U8, uint8_t) X(U16, uint16_t) X(U32, uint32_t) X(U64, uint64_t) \
    X(F32, float) X(F64, double) X(BOOL, uint8_t) X(CHAR, uint32_t)
#define DECLARE(name, type) static Layout layout_##name = { \
    .size = sizeof(type), .align = alignof(type), .primitive = D_##name };
PRIMITIVES(DECLARE)
#undef DECLARE
static Layout *const primitives[] = {
#define SLOT(name, type) [D_##name] = &layout_##name,
    PRIMITIVES(SLOT)
#undef SLOT
};
#undef PRIMITIVES

static bool aligned(size_t size, size_t alignment, size_t *out)
{
    size_t padding = (alignment - size % alignment) % alignment;
    if (size > SIZE_MAX - padding)
    {
        return false;
    }
    *out = size + padding;
    return true;
}

static AtomStatus resolve_layout(
    AtomVM *vm, AtomValue descriptor, AtomObject **parents, unsigned depth, size_t packing, Layout **out)
{
    if (depth >= 64)
    {
        return atom_error(vm, "packed layout is nested too deeply");
    }
    if (descriptor.type == ATOM_LAYOUT)
    {
        Layout *layout = (Layout *)descriptor.as.object;
        if (layout->depth >= 64 - depth)
        {
            return atom_error(vm, "packed layout is nested too deeply");
        }
        *out = layout;
        return ATOM_OK;
    }
    if (descriptor.type == ATOM_TYPE && descriptor.as.unsigned_integer <= D_CHAR)
    {
        *out = primitives[descriptor.as.unsigned_integer];
        return ATOM_OK;
    }
    if (descriptor.type != ATOM_DICT)
    {
        return atom_error(vm, "expected a packed type or a layout dictionary");
    }
    for (unsigned i = 0; i < depth; ++i)
    {
        if (parents[i] == descriptor.as.object)
        {
            return atom_error(vm, "cyclic packed layout");
        }
    }
    parents[depth] = descriptor.as.object;
    Table *table = (Table *)descriptor.as.object;
    if (!table->used)
    {
        return atom_error(vm, "packed layout must have at least one field");
    }
    if (table->used > (SIZE_MAX - sizeof(Layout)) / sizeof(Field))
    {
        return ATOM_NO_MEMORY;
    }
    Layout *layout = mem_alloc(sizeof(*layout) + table->used * sizeof(*layout->fields));
    if (!layout)
    {
        return ATOM_NO_MEMORY;
    }
    AtomStatus status = table_new(ATOM_DICT, &layout->names);
    if (status != ATOM_OK)
    {
        return status;
    }
    layout->primitive = D_COUNT;
    layout->field_count = table->used;
    layout->align = 1;
    const Entry *entries = table_ordered_entries(table);
    for (size_t i = 0; i < table->used; ++i)
    {
        Entry entry = entries[i];
        if (entry.key.type != ATOM_STRING && entry.key.type != ATOM_CHAR)
        {
            return atom_error(vm, "packed field names must be text");
        }
        Field *field = &layout->fields[i];
        status = resolve_layout(vm, entry.value, parents, depth + 1, 0, &field->layout);
        if (status == ATOM_OK)
        {
            status = table_store(vm, layout->names, entry.key, atom_uint(i));
        }
        if (status != ATOM_OK)
        {
            return status;
        }
        if (layout->depth <= field->layout->depth)
        {
            layout->depth = field->layout->depth + 1;
        }
        size_t alignment = field->layout->align;
        if (packing && alignment > packing)
        {
            alignment = packing;
        }
        if (!aligned(layout->size, alignment, &field->offset) || field->offset > SIZE_MAX - field->layout->size)
        {
            return atom_error(vm, "packed layout is too large");
        }
        layout->size = field->offset + field->layout->size;
        if (layout->align < alignment)
        {
            layout->align = alignment;
        }
    }
    if (!aligned(layout->size, layout->align, &layout->size))
    {
        return atom_error(vm, "packed layout is too large");
    }
    *out = layout;
    return ATOM_OK;
}

AtomStatus layout_resolve(AtomVM *vm, AtomValue descriptor, Layout **out)
{
    AtomObject *parents[64];
    return resolve_layout(vm, descriptor, parents, 0, 0, out);
}

AtomStatus layout_record(AtomVM *vm, AtomValue descriptor, size_t alignment, Layout **out)
{
    if (descriptor.type != ATOM_DICT)
    {
        return atom_error(vm, "packed record layout requires a dictionary");
    }
    if (alignment && (alignment & (alignment - 1)))
    {
        return atom_error(vm, "packing alignment must be a power of two");
    }
    AtomObject *parents[64];
    return resolve_layout(vm, descriptor, parents, 0, alignment, out);
}

AtomStatus layout_fixed(AtomVM *vm, AtomValue descriptor, size_t count, Layout **out)
{
    Layout *element;
    AtomStatus status = layout_resolve(vm, descriptor, &element);
    if (status != ATOM_OK)
    {
        return status;
    }
    if (!count || count > SIZE_MAX / element->size)
    {
        return atom_error(vm, "fixed array size is out of range");
    }
    if (element->depth == 63)
    {
        return atom_error(vm, "packed layout is nested too deeply");
    }
    Layout *layout = mem_alloc(sizeof(*layout));
    if (!layout)
    {
        return ATOM_NO_MEMORY;
    }
    *layout = (Layout){ .size = element->size * count,
                        .align = element->align,
                        .primitive = D_COUNT,
                        .depth = element->depth + 1,
                        .element = element,
                        .elements = count };
    *out = layout;
    return ATOM_OK;
}

bool layout_field(const Layout *layout, AtomValue name, Field *out)
{
    AtomValue index;
    if (!layout->field_count || !table_lookup(layout->names, name, &index))
    {
        return false;
    }
    *out = layout->fields[index.as.unsigned_integer];
    return true;
}

bool layout_equal(const Layout *a, const Layout *b)
{
    if (a == b)
    {
        return true;
    }
    if (a->primitive != b->primitive || a->field_count != b->field_count || a->size != b->size ||
        a->align != b->align || a->elements != b->elements)
    {
        return false;
    }
    if (a->elements)
    {
        return layout_equal(a->element, b->element);
    }
    if (!a->field_count)
    {
        return true;
    }
    const Entry *names = table_ordered_entries((Table *)a->names.as.object);
    for (size_t i = 0; i < a->field_count; ++i)
    {
        Field x = a->fields[i], y;
        if (!layout_field(b, names[i].key, &y) || x.offset != y.offset || !layout_equal(x.layout, y.layout))
        {
            return false;
        }
    }
    return true;
}
