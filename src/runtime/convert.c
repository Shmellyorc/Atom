#include "runtime.h"
#include "vm/vm.h"
#include <errno.h>
#include <float.h>
#include <inttypes.h>
#include <math.h>

static bool parse_number(AtomValue v, bool floating, bool unsigned_only, AtomValue *out)
{
    char scratch[4];
    const char *bytes;
    size_t length;
    if (!value_bytes(v, scratch, &bytes, &length) || !length || memchr(bytes, 0, length))
    {
        return false;
    }
    if (!(bytes[0] == '+' || bytes[0] == '-' || bytes[0] == '.' || (bytes[0] >= '0' && bytes[0] <= '9')))
    {
        return false;
    }
    char *text = mem_text(bytes, length), *end;
    if (!text)
    {
        return false;
    }
    errno = 0;
    if (floating)
    {
        double x = parse_real(text, &end);
        if (end != text + length || !isfinite(x))
        {
            return false;
        }
        *out = atom_float(x);
    }
    else if (unsigned_only)
    {
        if (text[0] == '-')
        {
            return false;
        }
        uintmax_t x = strtoumax(text, &end, 10);
        if (errno || end != text + length || x > UINT64_MAX)
        {
            return false;
        }
        *out = atom_uint((uint64_t)x);
    }
    else
    {
        intmax_t x = strtoimax(text, &end, 10);
        if (errno || end != text + length || x < INT64_MIN || x > INT64_MAX)
        {
            return false;
        }
        *out = atom_int((int64_t)x);
    }
    return true;
}

AtomStatus value_convert(AtomVM *vm, Descriptor target, AtomValue value, AtomValue *out)
{
    if (target == D_STRING)
    {
        if (value.type == ATOM_STRING)
        {
            *out = value;
            return ATOM_OK;
        }
        Buffer text = { 0 };
        AtomStatus status = value_repr(value, &text);
        return status == ATOM_OK ? value_text(text.data, text.length, true, out) : status;
    }
    if (target == D_BOOL)
    {
        *out = atom_bool(value_truth(value));
        return ATOM_OK;
    }
    if (target == D_CHAR)
    {
        if (value.type == ATOM_CHAR)
        {
            *out = value;
            return ATOM_OK;
        }
        if (value.type == ATOM_INT && value.as.integer >= 0 && value.as.integer <= 0x10ffff &&
            atom_char((uint32_t)value.as.integer, out) == ATOM_OK)
        {
            return ATOM_OK;
        }
        if (value.type == ATOM_STRING)
        {
            String *s = (String *)value.as.object;
            if (s->scalars == 1)
            {
                return value_text(s->bytes, s->length, false, out);
            }
        }
        return atom_error(vm, "character conversion requires one Unicode scalar");
    }
    if (target > D_F64)
    {
        if (value_descriptor(value).as.unsigned_integer == (uint64_t)target)
        {
            *out = value;
            return ATOM_OK;
        }
        return atom_error(vm, "unsupported conversion");
    }

    bool floating = target == D_F32 || target == D_F64;
    bool uns = target >= D_U8 && target <= D_U64;
    if (value.type == ATOM_STRING || value.type == ATOM_CHAR)
    {
        if (!parse_number(value, floating, uns, &value))
        {
            return atom_error(vm, "invalid numeric text");
        }
    }
    if (value.type < ATOM_INT || value.type > ATOM_FLOAT)
    {
        return atom_error(vm, "expected a numeric value");
    }
    if (floating)
    {
        double real = value.type == ATOM_FLOAT  ? value.as.real
                      : value.type == ATOM_UINT ? (double)value.as.unsigned_integer
                                                : (double)value.as.integer;
        if (target == D_F32 && isfinite(real) && fabs(real) > FLT_MAX)
        {
            return atom_error(vm, "numeric conversion is out of range");
        }
        *out = value_narrow(atom_float(target == D_F32 ? (double)(float)real : real), target);
        return ATOM_OK;
    }
    unsigned width = 8u << (uns ? target - D_U8 : target - D_I8);
    if (uns)
    {
        uint64_t max = UINT64_MAX >> (64 - width), result;
        if (value.type == ATOM_FLOAT)
        {
            double x = value.as.real;
            if (!isfinite(x) || x < 0 || x >= 0x1p64 || x != trunc(x))
            {
                goto range_error;
            }
            result = (uint64_t)x;
        }
        else if (value.type == ATOM_INT)
        {
            if (value.as.integer < 0)
            {
                goto range_error;
            }
            result = (uint64_t)value.as.integer;
        }
        else
        {
            result = value.as.unsigned_integer;
        }
        if (result > max)
        {
            goto range_error;
        }
        *out = value_narrow(atom_uint(result), target);
    }
    else
    {
        int64_t max = INT64_MAX >> (64 - width), result;
        if (value.type == ATOM_FLOAT)
        {
            double x = value.as.real;
            if (!isfinite(x) || x < -0x1p63 || x >= 0x1p63 || x != trunc(x))
            {
                goto range_error;
            }
            result = (int64_t)x;
        }
        else if (value.type == ATOM_UINT)
        {
            if (value.as.unsigned_integer > INT64_MAX)
            {
                goto range_error;
            }
            result = (int64_t)value.as.unsigned_integer;
        }
        else
        {
            result = value.as.integer;
        }
        if (result > max || result < -max - 1)
        {
            goto range_error;
        }
        *out = value_narrow(atom_int(result), target);
    }
    return ATOM_OK;
range_error:
    return atom_error(vm, "numeric conversion is out of range or would lose a fractional value");
}
