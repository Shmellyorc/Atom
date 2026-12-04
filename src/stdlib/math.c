#include "modules.h"
#include <math.h>

typedef struct
{
    const char *name;
    double (*function)(double);
} Unary;
typedef struct
{
    const char *name;
    double (*function)(double, double);
} Binary;

static bool number(AtomValue value, double *out)
{
    switch (value.type)
    {
    case ATOM_FLOAT:
        *out = value.as.real;
        return true;
    case ATOM_INT:
        *out = (double)value.as.integer;
        return true;
    case ATOM_UINT:
        *out = (double)value.as.unsigned_integer;
        return true;
    default:
        return false;
    }
}

static AtomStatus unary(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    const Unary *op = ctx;
    double value;
    if (argc != 1 || !number(argv[0], &value))
    {
        return vm_fail(vm, ATOM_RUNTIME_ERROR, NULL, (Location){ 0 }, "math.%s expects one number", op->name);
    }
    *out = atom_float(op->function(value));
    return ATOM_OK;
}

static AtomStatus binary(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    const Binary *op = ctx;
    double a, b;
    if (argc != 2 || !number(argv[0], &a) || !number(argv[1], &b))
    {
        return vm_fail(vm, ATOM_RUNTIME_ERROR, NULL, (Location){ 0 }, "math.%s expects two numbers", op->name);
    }
    *out = atom_float(op->function(a, b));
    return ATOM_OK;
}

static AtomStatus extremum(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    if (!argc)
    {
        return atom_error(vm, "min and max require at least one number");
    }
    bool maximum = ctx != NULL;
    double ignored;
    if (!number(argv[0], &ignored))
    {
        return atom_error(vm, "min and max require numbers");
    }
    *out = argv[0];
    for (size_t i = 1; i < argc; ++i)
    {
        int order;
        if (!number(argv[i], &ignored) || !value_compare(*out, argv[i], &order))
        {
            return atom_error(vm, "min and max require ordered numbers");
        }
        if (maximum ? order < 0 : order > 0)
        {
            *out = argv[i];
        }
    }
    return ATOM_OK;
}

static AtomStatus clamp(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    (void)ctx;
    int bounds, low, high;
    double ignored;
    if (argc != 3 || !number(argv[0], &ignored) || !number(argv[1], &ignored) || !number(argv[2], &ignored) ||
        !value_compare(argv[1], argv[2], &bounds) || bounds > 0 || !value_compare(argv[0], argv[1], &low) ||
        !value_compare(argv[0], argv[2], &high))
    {
        return atom_error(vm, "clamp expects a number and ordered bounds");
    }
    *out = low < 0 ? argv[1] : high > 0 ? argv[2] : argv[0];
    return ATOM_OK;
}

static AtomStatus lerp(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    (void)ctx;
    double a, b, t;
    if (argc != 3 || !number(argv[0], &a) || !number(argv[1], &b) || !number(argv[2], &t))
    {
        return atom_error(vm, "lerp expects three numbers");
    }
    *out = atom_float(a * (1 - t) + b * t);
    return ATOM_OK;
}

static AtomStatus predicate(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    double x;
    if (argc != 1 || !number(argv[0], &x))
    {
        return atom_error(vm, "expected one number");
    }
    char selector = *(const char *)ctx;
    *out = atom_bool(selector == 'n' ? isnan(x) : selector == 'i' ? isinf(x) : isfinite(x));
    return ATOM_OK;
}

static AtomStatus sign_value(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    (void)ctx;
    double x;
    if (argc != 1 || !number(argv[0], &x) || isnan(x))
    {
        return atom_error(vm, "sign expects an ordered number");
    }
    *out = atom_int((x > 0) - (x < 0));
    return ATOM_OK;
}

AtomStatus math_module(AtomVM *vm)
{
    static const Unary unary_ops[] = {
        { "abs", fabs },  { "floor", floor }, { "ceil", ceil }, { "round", round }, { "trunc", trunc },
        { "sqrt", sqrt }, { "cbrt", cbrt },   { "sin", sin },   { "cos", cos },     { "tan", tan },
        { "asin", asin }, { "acos", acos },   { "atan", atan }, { "sinh", sinh },   { "cosh", cosh },
        { "tanh", tanh }, { "log", log },     { "log2", log2 }, { "log10", log10 }, { "exp", exp },
    };
    static const Binary binary_ops[] = { { "atan2", atan2 } };
    static const NativeEntry entries[] = {
        { "min", extremum, NULL },   { "max", extremum, "max" },     { "clamp", clamp, NULL },
        { "lerp", lerp, NULL },      { "sign", sign_value, NULL },   { "isnan", predicate, "n" },
        { "isinf", predicate, "i" }, { "isfinite", predicate, "f" },
    };
    static const struct
    {
        const char *name;
        double value;
    } constants[] = {
        { "pi", 0x1.921fb54442d18p+1 },
        { "tau", 0x1.921fb54442d18p+2 },
        { "e", 0x1.5bf0a8b145769p+1 },
        { "inf", INFINITY },
        { "nan", NAN },
    };
    AtomValue module;
    AtomStatus status = table_new(ATOM_DICT, &module);
    for (size_t i = 0; status == ATOM_OK && i < sizeof(unary_ops) / sizeof(*unary_ops); ++i)
    {
        NativeEntry entry = { unary_ops[i].name, unary, (void *)&unary_ops[i] };
        status = module_functions(vm, module, &entry, 1);
    }
    for (size_t i = 0; status == ATOM_OK && i < sizeof(binary_ops) / sizeof(*binary_ops); ++i)
    {
        NativeEntry entry = { binary_ops[i].name, binary, (void *)&binary_ops[i] };
        status = module_functions(vm, module, &entry, 1);
    }
    if (status == ATOM_OK)
    {
        status = module_functions(vm, module, entries, sizeof(entries) / sizeof(*entries));
    }
    for (size_t i = 0; status == ATOM_OK && i < sizeof(constants) / sizeof(*constants); ++i)
    {
        status = module_value(vm, module, constants[i].name, atom_float(constants[i].value));
    }
    return status == ATOM_OK ? atom_register_module(vm, "math", module) : status;
}
