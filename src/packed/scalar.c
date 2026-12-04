#include "packed.h"
#include "vm/vm.h"

AtomStatus packed_scalar_read(Layout *layout, const unsigned char *data, AtomValue *out)
{
    if (layout->primitive == D_F64)
    {
        double value;
        memcpy(&value, data, sizeof(value));
        *out = (AtomValue){ .type = ATOM_FLOAT, .representation = D_F64 + 1, .as.real = value };
        return ATOM_OK;
    }
#define READ(tag, c_type, kind, field) \
    case tag: \
    { \
        c_type value; \
        memcpy(&value, data, sizeof(value)); \
        *out = (AtomValue){ .type = kind, .representation = tag + 1, .as.field = value }; \
        return ATOM_OK; \
    }
    switch (layout->primitive)
    {
        READ(D_I8, int8_t, ATOM_INT, integer)
        READ(D_I16, int16_t, ATOM_INT, integer)
        READ(D_I32, int32_t, ATOM_INT, integer)
        READ(D_I64, int64_t, ATOM_INT, integer)
        READ(D_U8, uint8_t, ATOM_UINT, unsigned_integer)
        READ(D_U16, uint16_t, ATOM_UINT, unsigned_integer)
        READ(D_U32, uint32_t, ATOM_UINT, unsigned_integer)
        READ(D_U64, uint64_t, ATOM_UINT, unsigned_integer)
        READ(D_F32, float, ATOM_FLOAT, real)
        READ(D_BOOL, uint8_t, ATOM_BOOL, boolean)
    case D_CHAR:
    {
        uint32_t scalar;
        memcpy(&scalar, data, sizeof(scalar));
        return atom_char(scalar, out);
    }
    default:
        return ATOM_RUNTIME_ERROR;
    }
#undef READ
}

AtomStatus packed_scalar_write(AtomVM *vm, Layout *layout, unsigned char *data, AtomValue value)
{
    if (layout->primitive == D_F64 && value.type >= ATOM_INT && value.type <= ATOM_FLOAT)
    {
        double raw = value.type == ATOM_FLOAT ? value.as.real
                     : value.type == ATOM_INT ? (double)value.as.integer
                                              : (double)value.as.unsigned_integer;
        memcpy(data, &raw, sizeof(raw));
        return ATOM_OK;
    }
    if (layout->primitive == D_I64 && value.type == ATOM_INT)
    {
        memcpy(data, &value.as.integer, sizeof(value.as.integer));
        return ATOM_OK;
    }
    if (layout->primitive == D_U64 && value.type == ATOM_UINT)
    {
        memcpy(data, &value.as.unsigned_integer, sizeof(value.as.unsigned_integer));
        return ATOM_OK;
    }
    if (value.type == ATOM_INT)
    {
        int64_t number = value.as.integer;
#define STORE_SIGNED(tag, c_type, minimum, maximum) \
        case tag: \
            if (number >= minimum && number <= maximum) \
            { \
                c_type raw = (c_type)number; \
                memcpy(data, &raw, sizeof(raw)); \
                return ATOM_OK; \
            } \
            break;
        switch (layout->primitive)
        {
            STORE_SIGNED(D_I8, int8_t, INT8_MIN, INT8_MAX)
            STORE_SIGNED(D_I16, int16_t, INT16_MIN, INT16_MAX)
            STORE_SIGNED(D_I32, int32_t, INT32_MIN, INT32_MAX)
        default:
            break;
        }
#undef STORE_SIGNED
    }
    AtomValue converted;
    AtomStatus status = value_convert(vm, layout->primitive, value, &converted);
    if (status != ATOM_OK)
    {
        return status;
    }
#define WRITE(tag, c_type, field) \
    case tag: { c_type raw = (c_type)converted.as.field; memcpy(data, &raw, sizeof(raw)); break; }
    switch (layout->primitive)
    {
        WRITE(D_I8, int8_t, integer)
        WRITE(D_I16, int16_t, integer)
        WRITE(D_I32, int32_t, integer)
        WRITE(D_I64, int64_t, integer)
        WRITE(D_U8, uint8_t, unsigned_integer)
        WRITE(D_U16, uint16_t, unsigned_integer)
        WRITE(D_U32, uint32_t, unsigned_integer)
        WRITE(D_U64, uint64_t, unsigned_integer)
        WRITE(D_F32, float, real)
        WRITE(D_F64, double, real)
        WRITE(D_BOOL, uint8_t, boolean)
        WRITE(D_CHAR, uint32_t, character)
    default:
        return atom_error(vm, "invalid packed scalar type");
    }
#undef WRITE
    return ATOM_OK;
}
