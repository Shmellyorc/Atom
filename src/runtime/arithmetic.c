#include "bytecode/bytecode.h"
#include "vm/vm.h"
#include <math.h>

static bool number(AtomValue v)
{
    return v.type >= ATOM_INT && v.type <= ATOM_FLOAT;
}
static double real(AtomValue v)
{
    if (v.type == ATOM_FLOAT)
    {
        return v.as.real;
    }
    if (v.type == ATOM_UINT)
    {
        return (double)v.as.unsigned_integer;
    }
    return (double)v.as.integer;
}

static int64_t signed_bits(uint64_t bits)
{
    return bits <= INT64_MAX ? (int64_t)bits : -1 - (int64_t)(UINT64_MAX - bits);
}

static uint64_t bits(AtomValue v)
{
    return v.type == ATOM_UINT ? v.as.unsigned_integer : (uint64_t)v.as.integer;
}

static AtomStatus bitwise(AtomVM *vm, Op op, AtomValue a, AtomValue b, AtomValue *out)
{
    if ((a.type != ATOM_INT && a.type != ATOM_UINT) || (b.type != ATOM_INT && b.type != ATOM_UINT))
    {
        return atom_error(vm, "bitwise operations require integers");
    }
    uint64_t x = bits(a), y = bits(b), result;
    if (op == OP_BAND)
    {
        result = x & y;
    }
    else if (op == OP_BOR)
    {
        result = x | y;
    }
    else if (op == OP_BXOR)
    {
        result = x ^ y;
    }
    else
    {
        if (y >= 64)
        {
            return atom_error(vm, "shift count must be between 0 and 63");
        }
        result = op == OP_SHL ? x << y : x >> y;
        if (op == OP_SHR && y && a.type == ATOM_INT && a.as.integer < 0)
        {
            result |= UINT64_MAX << (64 - y);
        }
    }
    *out = a.type == ATOM_UINT || (op <= OP_BXOR && b.type == ATOM_UINT) ? atom_uint(result)
                                                                         : atom_int(signed_bits(result));
    return ATOM_OK;
}

static AtomStatus unsigned_arithmetic(AtomVM *vm, Op op, AtomValue a, AtomValue b, AtomValue *out)
{
    if ((a.type == ATOM_INT && a.as.integer < 0) || (b.type == ATOM_INT && b.as.integer < 0))
    {
        return atom_error(vm, "cannot mix a negative integer with unsigned arithmetic");
    }
    uint64_t x = bits(a), y = bits(b), result;
    switch (op)
    {
    case OP_ADD:
        if (x > UINT64_MAX - y)
        {
            goto overflow;
        }
        result = x + y;
        break;
    case OP_SUB:
        if (x < y)
        {
            goto overflow;
        }
        result = x - y;
        break;
    case OP_MUL:
        if (y && x > UINT64_MAX / y)
        {
            goto overflow;
        }
        result = x * y;
        break;
    case OP_MOD:
        result = x % y;
        break;
    default:
        return atom_error(vm, "invalid unsigned operation");
    }
    *out = atom_uint(result);
    return ATOM_OK;
overflow:
    return atom_error(vm, "unsigned integer overflow");
}

AtomStatus bytecode_binary(AtomVM *vm, Op op, AtomValue a, AtomValue b, AtomValue *out)
{
    if (op == OP_EQ || op == OP_NE)
    {
        *out = atom_bool(value_equal(a, b) == (op == OP_EQ));
        return ATOM_OK;
    }
    if (op >= OP_LT && op <= OP_GE)
    {
        int order;
        if (!value_compare(a, b, &order))
        {
            if (number(a) && number(b))
            {
                *out = atom_bool(false);
                return ATOM_OK;
            }
            return atom_error(vm, "ordering requires two numbers or two text values");
        }
        *out = atom_bool(op == OP_LT   ? order < 0
                         : op == OP_LE ? order <= 0
                         : op == OP_GT ? order > 0
                                       : order >= 0);
        return ATOM_OK;
    }
    if (op >= OP_BAND && op <= OP_SHR)
    {
        return bitwise(vm, op, a, b, out);
    }
    if (op == OP_ADD && (a.type == ATOM_CHAR || a.type == ATOM_STRING) &&
        (b.type == ATOM_CHAR || b.type == ATOM_STRING))
    {
        return value_concat(vm, a, b, out);
    }
    if (!number(a) || !number(b))
    {
        return vm_fail(vm,
                       ATOM_RUNTIME_ERROR,
                       NULL,
                       (Location){ 0 },
                       "invalid operands %s and %s",
                       value_name(a),
                       value_name(b));
    }
    if ((op == OP_DIV || op == OP_MOD) && real(b) == 0)
    {
        return atom_error(vm, "division by zero");
    }
    if (op == OP_DIV || op == OP_POW || a.type == ATOM_FLOAT || b.type == ATOM_FLOAT)
    {
        double x = real(a), y = real(b), result;
        switch (op)
        {
        case OP_ADD:
            result = x + y;
            break;
        case OP_SUB:
            result = x - y;
            break;
        case OP_MUL:
            result = x * y;
            break;
        case OP_DIV:
            result = x / y;
            break;
        case OP_MOD:
            result = fmod(x, y);
            break;
        case OP_POW:
            result = pow(x, y);
            break;
        default:
            return atom_error(vm, "invalid floating-point operation");
        }
        *out = atom_float(result);
        return ATOM_OK;
    }
    if (a.type == ATOM_UINT || b.type == ATOM_UINT)
    {
        return unsigned_arithmetic(vm, op, a, b, out);
    }
    int64_t result;
    if (!integer_arithmetic(op, a.as.integer, b.as.integer, &result))
    {
        return atom_error(vm, "signed integer overflow");
    }
    *out = atom_int(result);
    return ATOM_OK;
}

AtomStatus bytecode_unary(AtomVM *vm, Op op, AtomValue value, AtomValue *out)
{
    if (op == OP_POS)
    {
        if (!number(value))
        {
            return atom_error(vm, "unary plus requires a number");
        }
        *out = value;
        return ATOM_OK;
    }
    if (op == OP_NOT)
    {
        *out = atom_bool(!value_truth(value));
        return ATOM_OK;
    }
    if (op == OP_BNOT)
    {
        if (value.type == ATOM_INT)
        {
            *out = atom_int(signed_bits(~bits(value)));
        }
        else if (value.type == ATOM_UINT)
        {
            *out = atom_uint(~bits(value));
        }
        else
        {
            return atom_error(vm, "bitwise complement requires an integer");
        }
        return ATOM_OK;
    }
    if (value.type == ATOM_FLOAT)
    {
        *out = atom_float(-value.as.real);
        return ATOM_OK;
    }
    if (value.type == ATOM_UINT && value.as.unsigned_integer <= (UINT64_C(1) << 63))
    {
        *out = atom_int(signed_bits(0 - value.as.unsigned_integer));
        return ATOM_OK;
    }
    if (value.type == ATOM_INT && value.as.integer != INT64_MIN)
    {
        *out = atom_int(-value.as.integer);
        return ATOM_OK;
    }
    return atom_error(vm, "cannot negate value as a signed number");
}
