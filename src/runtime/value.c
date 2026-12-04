#include "runtime.h"
#include <inttypes.h>
#include <math.h>
#include <xxhash.h>

AtomValue atom_null(void)
{
    return (AtomValue){ 0 };
}
AtomValue atom_bool(bool v)
{
    return (AtomValue){ .type = ATOM_BOOL, .as.boolean = v };
}
AtomValue atom_int(int64_t v)
{
    return (AtomValue){ .type = ATOM_INT, .as.integer = v };
}
AtomValue atom_uint(uint64_t v)
{
    return (AtomValue){ .type = ATOM_UINT, .as.unsigned_integer = v };
}
AtomValue atom_float(double v)
{
    return (AtomValue){ .type = ATOM_FLOAT, .as.real = v };
}
AtomStatus atom_char(uint32_t scalar, AtomValue *out)
{
    char scratch[4];
    if (!out || !utf8_write(scratch, scalar))
    {
        return ATOM_RUNTIME_ERROR;
    }
    *out = (AtomValue){ .type = ATOM_CHAR, .as.character = scalar };
    return ATOM_OK;
}

static String *string_allocate(size_t length, size_t scalars)
{
    if (length > SIZE_MAX - sizeof(String) - 1)
    {
        return NULL;
    }
    String *string = mem_atomic(sizeof(*string) + length + 1);
    if (!string)
    {
        return NULL;
    }
    string->length = length;
    string->scalars = scalars;
    return string;
}

static void string_finish(String *string, AtomValue *out)
{
    string->bytes[string->length] = '\0';
    string->hash = XXH64(string->bytes, string->length, 0);
    *out = value_object(ATOM_STRING, string);
}

AtomStatus value_string_known(const char *data, size_t length, size_t scalars, AtomValue *out)
{
    String *string = string_allocate(length, scalars);
    if (!string)
    {
        return ATOM_NO_MEMORY;
    }
    if (length)
    {
        memcpy(string->bytes, data, length);
    }
    string_finish(string, out);
    return ATOM_OK;
}

AtomStatus value_concat(AtomVM *vm, AtomValue left, AtomValue right, AtomValue *out)
{
    char a[4], b[4];
    const char *x, *y;
    size_t n, m;
    if (!value_bytes(left, a, &x, &n) || !value_bytes(right, b, &y, &m))
    {
        return atom_error(vm, "concatenation requires two text values");
    }
    if (n > SIZE_MAX - m)
    {
        return ATOM_NO_MEMORY;
    }
    size_t left_count = left.type == ATOM_CHAR ? 1 : ((String *)left.as.object)->scalars;
    size_t right_count = right.type == ATOM_CHAR ? 1 : ((String *)right.as.object)->scalars;
    String *string = string_allocate(n + m, left_count + right_count);
    if (!string)
    {
        return ATOM_NO_MEMORY;
    }
    memcpy(string->bytes, x, n);
    memcpy(string->bytes + n, y, m);
    string_finish(string, out);
    return ATOM_OK;
}

AtomStatus value_text(const char *data, size_t length, bool force_string, AtomValue *out)
{
    size_t count;
    if (!out || (!data && length) || !utf8_count(data, length, &count))
    {
        return ATOM_RUNTIME_ERROR;
    }
    if (count == 1 && !force_string)
    {
        uint32_t scalar;
        utf8_read(data, length, &scalar);
        return atom_char(scalar, out);
    }
    return value_string_known(data, length, count, out);
}

AtomStatus atom_string(const char *bytes, size_t length, AtomValue *out)
{
    mem_init();
    return value_text(bytes, length, true, out);
}

bool atom_string_bytes(AtomValue value, const char **bytes, size_t *length)
{
    if (value.type != ATOM_STRING)
    {
        return false;
    }
    String *string = (String *)value.as.object;
    if (bytes)
    {
        *bytes = string->bytes;
    }
    if (length)
    {
        *length = string->length;
    }
    return true;
}

bool value_bytes(AtomValue value, char scratch[4], const char **bytes, size_t *length)
{
    if (value.type == ATOM_CHAR)
    {
        *length = utf8_write(scratch, value.as.character);
        *bytes = scratch;
        return *length != 0;
    }
    return atom_string_bytes(value, bytes, length);
}

static int cmp_text(AtomValue a, AtomValue b)
{
    char x[4], y[4];
    const char *pa, *pb;
    size_t na, nb;
    if (!value_bytes(a, x, &pa, &na) || !value_bytes(b, y, &pb, &nb))
    {
        return 0;
    }
    int order = memcmp(pa, pb, na < nb ? na : nb);
    return order ? order : (na > nb) - (na < nb);
}

static bool numeric(AtomValue a)
{
    return a.type >= ATOM_INT && a.type <= ATOM_FLOAT;
}

static int cmp_unsigned_float(uint64_t integer, double real)
{
    if (real < 0)
    {
        return 1;
    }
    if (real >= 0x1p64)
    {
        return -1;
    }
    uint64_t truncated = (uint64_t)real;
    if (integer != truncated)
    {
        return (integer > truncated) - (integer < truncated);
    }
    return real > (double)truncated ? -1 : 0;
}

static int cmp_integer_float(AtomValue integer, double real)
{
    if (integer.type == ATOM_UINT)
    {
        return cmp_unsigned_float(integer.as.unsigned_integer, real);
    }
    int64_t value = integer.as.integer;
    if (value >= 0)
    {
        return cmp_unsigned_float((uint64_t)value, real);
    }
    return -cmp_unsigned_float(UINT64_C(0) - (uint64_t)value, -real);
}

bool value_compare(AtomValue a, AtomValue b, int *order)
{
    if ((a.type == ATOM_CHAR || a.type == ATOM_STRING) && (b.type == ATOM_CHAR || b.type == ATOM_STRING))
    {
        *order = cmp_text(a, b);
        return true;
    }
    if (!numeric(a) || !numeric(b))
    {
        return false;
    }
    if ((a.type == ATOM_FLOAT && isnan(a.as.real)) || (b.type == ATOM_FLOAT && isnan(b.as.real)))
    {
        return false;
    }
    if (a.type == ATOM_FLOAT && b.type == ATOM_FLOAT)
    {
        *order = (a.as.real > b.as.real) - (a.as.real < b.as.real);
    }
    else if (b.type == ATOM_FLOAT)
    {
        *order = cmp_integer_float(a, b.as.real);
    }
    else if (a.type == ATOM_FLOAT)
    {
        *order = -cmp_integer_float(b, a.as.real);
    }
    else if (a.type == ATOM_INT && b.type == ATOM_INT)
    {
        *order = (a.as.integer > b.as.integer) - (a.as.integer < b.as.integer);
    }
    else if (a.type == ATOM_INT && a.as.integer < 0)
    {
        *order = -1;
    }
    else if (b.type == ATOM_INT && b.as.integer < 0)
    {
        *order = 1;
    }
    else
    {
        uint64_t x = a.type == ATOM_INT ? (uint64_t)a.as.integer : a.as.unsigned_integer;
        uint64_t y = b.type == ATOM_INT ? (uint64_t)b.as.integer : b.as.unsigned_integer;
        *order = (x > y) - (x < y);
    }
    return true;
}

bool value_equal(AtomValue a, AtomValue b)
{
    if (a.type == ATOM_STRING && b.type == ATOM_STRING)
    {
        return string_equal((const String *)a.as.object, (const String *)b.as.object);
    }
    int order;
    if (value_compare(a, b, &order))
    {
        return order == 0;
    }
    if (a.type != b.type)
    {
        return false;
    }
    switch (a.type)
    {
    case ATOM_NULL:
        return true;
    case ATOM_BOOL:
        return a.as.boolean == b.as.boolean;
    case ATOM_TYPE:
        return a.as.unsigned_integer == b.as.unsigned_integer;
    case ATOM_FLOAT:
        return false;
    case ATOM_RANGE:
    {
        Range *x = (Range *)a.as.object, *y = (Range *)b.as.object;
        return x->start == y->start && x->end == y->end;
    }
    default:
        return a.as.object == b.as.object;
    }
}

uint64_t value_hash(AtomValue value)
{
    if (value.type == ATOM_STRING)
    {
        return ((String *)value.as.object)->hash;
    }
    if (value.type == ATOM_CHAR)
    {
        char bytes[4];
        size_t length = utf8_write(bytes, value.as.character);
        return XXH64(bytes, length, 0);
    }
    uint64_t bits = 0;
    uint64_t domain = (uint64_t)value.type + 1;
    switch (value.type)
    {
    case ATOM_INT:
        bits = (uint64_t)value.as.integer;
        domain = 0;
        break;
    case ATOM_UINT:
        bits = value.as.unsigned_integer;
        domain = 0;
        break;
    case ATOM_FLOAT:
    {
        double real = value.as.real;
        if (real >= 0 && real < 0x1p64 && real == trunc(real))
        {
            bits = (uint64_t)real;
            domain = 0;
        }
        else if (real >= -0x1p63 && real < 0 && real == trunc(real))
        {
            bits = (uint64_t)(int64_t)real;
            domain = 0;
        }
        else
        {
            memcpy(&bits, &real, sizeof(bits));
        }
        break;
    }
    case ATOM_BOOL:
        bits = value.as.boolean;
        break;
    case ATOM_NULL:
        break;
    case ATOM_TYPE:
        bits = value.as.unsigned_integer;
        break;
    case ATOM_RANGE:
    {
        Range *range = (Range *)value.as.object;
        int64_t endpoints[] = { range->start, range->end };
        return XXH64(endpoints, sizeof(endpoints), domain);
    }
    default:
        bits = (uint64_t)(uintptr_t)value.as.object;
        break;
    }
    return XXH64(&bits, sizeof(bits), domain);
}

const char *const descriptor_names[D_COUNT] = {
    "i8",        "i16",  "i32",     "i64",    "u8",      "u16",      "u32",     "u64",      "f32",
    "f64",       "bool", "char",    "string", "array",   "dict",     "table",   "function", "ptr",
    "cstring",   "void", "null",    "range",  "packed",  "module",   "library", "type",     "file",
    "coroutine", "task", "channel", "socket", "process", "database", "layout"
};

AtomValue value_descriptor(AtomValue value)
{
    static const Descriptor descriptors[] = { D_NULL,    D_BOOL,     D_I64,     D_U64,       D_F64,
                                              D_CHAR,    D_STRING,   D_ARRAY,   D_DICT,      D_TABLE,
                                              D_RANGE,   D_FUNCTION, D_TYPE,    D_PACKED,    D_MODULE,
                                              D_PTR,     D_LIBRARY,  D_FILE,    D_COROUTINE, D_TASK,
                                              D_CHANNEL, D_SOCKET,   D_PROCESS, D_DATABASE,  D_LAYOUT };
    if (value.representation >= 1 && value.representation <= D_F64 + 1 && value.type >= ATOM_INT &&
        value.type <= ATOM_FLOAT)
    {
        return value_type((Descriptor)(value.representation - 1));
    }
    return value_type(
        (unsigned)value.type < sizeof(descriptors) / sizeof(*descriptors) ? descriptors[value.type] : D_TYPE);
}

const char *value_name(AtomValue value)
{
    if (value.type == VALUE_UNSET)
    {
        return "uninitialized value";
    }
    if (value.type == ATOM_TYPE)
    {
        return "type";
    }
    return descriptor_names[value_descriptor(value).as.unsigned_integer];
}

AtomStatus value_repr(AtomValue value, Buffer *buffer)
{
    char scratch[4];
    const char *bytes;
    size_t length;
    if (value_bytes(value, scratch, &bytes, &length))
    {
        return buf_write(buffer, bytes, length) ? ATOM_OK : ATOM_NO_MEMORY;
    }
    bool ok;
    switch (value.type)
    {
    case ATOM_NULL:
        ok = buf_write(buffer, "null", 4);
        break;
    case ATOM_BOOL:
        ok = value.as.boolean ? buf_write(buffer, "true", 4) : buf_write(buffer, "false", 5);
        break;
    case ATOM_INT:
        ok = buf_format(buffer, "%" PRId64, value.as.integer);
        break;
    case ATOM_UINT:
        ok = buf_format(buffer, "%" PRIu64, value.as.unsigned_integer);
        break;
    case ATOM_FLOAT:
        ok = format_real(buffer, value.as.real);
        break;
    case ATOM_TYPE:
        ok = buf_format(buffer,
                        "%s",
                        value.as.unsigned_integer < D_COUNT ? descriptor_names[value.as.unsigned_integer]
                                                            : "type");
        break;
    case ATOM_RANGE:
    {
        Range *range = (Range *)value.as.object;
        ok = buf_format(buffer, "%" PRId64 "..%" PRId64, range->start, range->end);
        break;
    }
    default:
        ok = buf_format(buffer, "<%s>", value_name(value));
        break;
    }
    return ok ? ATOM_OK : ATOM_NO_MEMORY;
}
