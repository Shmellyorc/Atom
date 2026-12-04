#include "modules.h"
#include "packed/packed.h"
#include <pcg_basic.h>

static uint64_t next64(pcg32_random_t *rng)
{
    uint64_t high = pcg32_random_r(rng);
    return (high << 32) | pcg32_random_r(rng);
}

static uint64_t bounded(pcg32_random_t *rng, uint64_t bound)
{
    uint64_t minimum = (UINT64_C(0) - bound) % bound;
    uint64_t value;
    do
    {
        value = next64(rng);
    } while (value < minimum);
    return value % bound;
}

static bool seed_value(AtomValue value, uint64_t *out)
{
    if (value.type == ATOM_INT)
    {
        *out = (uint64_t)value.as.integer;
    }
    else if (value.type == ATOM_UINT)
    {
        *out = value.as.unsigned_integer;
    }
    else
    {
        return false;
    }
    return true;
}

static AtomStatus seed(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    uint64_t state, stream = 54;
    if (argc < 1 || argc > 2 || !seed_value(argv[0], &state) || (argc == 2 && !seed_value(argv[1], &stream)))
    {
        return atom_error(vm, "random.seed expects an integer seed and optional stream");
    }
    pcg32_srandom_r(ctx, state, stream);
    *out = atom_null();
    return ATOM_OK;
}

static AtomStatus integer(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    if (argc != 2 || argv[0].type != ATOM_INT || argv[1].type != ATOM_INT ||
        argv[0].as.integer >= argv[1].as.integer)
    {
        return atom_error(vm, "random.int expects increasing signed bounds");
    }
    uint64_t low = (uint64_t)argv[0].as.integer, high = (uint64_t)argv[1].as.integer;
    uint64_t result = low + bounded(ctx, high - low);
    *out = atom_int(result <= INT64_MAX ? (int64_t)result : -1 - (int64_t)(UINT64_MAX - result));
    return ATOM_OK;
}

static AtomStatus floating(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    (void)argv;
    if (argc)
    {
        return atom_error(vm, "random.float takes no arguments");
    }
    *out = atom_float((double)(next64(ctx) >> 11) * 0x1p-53);
    return ATOM_OK;
}

static AtomStatus sequence_length(AtomVM *vm, AtomValue value, size_t *out)
{
    if (value.type == ATOM_ARRAY || value.type == ATOM_TABLE)
    {
        *out = ((Table *)value.as.object)->length;
        return ATOM_OK;
    }
    if (value.type == ATOM_PACKED && ((Packed *)value.as.object)->sequence)
    {
        return packed_count(vm, value, out);
    }
    return atom_error(vm, "expected a sequential collection");
}

static AtomValue key_for(size_t index)
{
    return index <= INT64_MAX ? atom_int((int64_t)index) : atom_uint(index);
}

static AtomStatus pick(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    size_t length = 0;
    if (argc != 1)
    {
        return atom_error(vm, "random.pick expects a sequence");
    }
    AtomStatus status = sequence_length(vm, argv[0], &length);
    if (status != ATOM_OK)
    {
        return status;
    }
    if (!length)
    {
        return atom_error(vm, "cannot pick from an empty sequence");
    }
    return value_get(vm, argv[0], key_for((size_t)bounded(ctx, length)), false, out);
}

static AtomStatus shuffle(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    size_t length = 0;
    if (argc != 1)
    {
        return atom_error(vm, "random.shuffle expects a sequence");
    }
    AtomStatus status = sequence_length(vm, argv[0], &length);
    if (status != ATOM_OK)
    {
        return status;
    }
    for (size_t i = length; i > 1; --i)
    {
        size_t j = (size_t)bounded(ctx, i);
        if (j == i - 1)
        {
            continue;
        }
        if (argv[0].type == ATOM_PACKED)
        {
            Packed *p = (Packed *)argv[0].as.object;
            unsigned char *data = p->storage->data + p->offset;
            size_t stride = p->layout->size;
            for (size_t b = 0; b < stride; ++b)
            {
                unsigned char saved = data[(i - 1) * stride + b];
                data[(i - 1) * stride + b] = data[j * stride + b];
                data[j * stride + b] = saved;
            }
        }
        else
        {
            Table *table = (Table *)argv[0].as.object;
            AtomValue saved = table->items[i - 1];
            table->items[i - 1] = table->items[j];
            table->items[j] = saved;
        }
    }
    *out = argv[0];
    return ATOM_OK;
}

static AtomStatus create_generator(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out);

static AtomStatus generator_functions(AtomVM *vm, AtomValue module, pcg32_random_t *rng, bool factory)
{
    const NativeEntry entries[] = {
        { "seed", seed, rng }, { "int", integer, rng },     { "float", floating, rng },
        { "pick", pick, rng }, { "shuffle", shuffle, rng }, { "generator", create_generator, NULL },
    };
    return module_functions(vm, module, entries, sizeof(entries) / sizeof(*entries) - !factory);
}

static AtomStatus create_generator(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    (void)ctx;
    pcg32_random_t *rng = mem_atomic(sizeof(*rng));
    if (!rng)
    {
        return ATOM_NO_MEMORY;
    }
    AtomValue ignored;
    AtomStatus status = seed(vm, rng, argc, argv, &ignored);
    if (status == ATOM_OK)
    {
        status = table_new(ATOM_DICT, out);
    }
    if (status == ATOM_OK)
    {
        status = generator_functions(vm, *out, rng, false);
    }
    return status;
}

AtomStatus random_module(AtomVM *vm)
{
    pcg32_random_t *rng = mem_atomic(sizeof(*rng));
    if (!rng)
    {
        return ATOM_NO_MEMORY;
    }
    pcg32_srandom_r(rng, 42, 54);
    AtomValue module;
    AtomStatus status = table_new(ATOM_DICT, &module);
    if (status == ATOM_OK)
    {
        status = generator_functions(vm, module, rng, true);
    }
    return status == ATOM_OK ? atom_register_module(vm, "random", module) : status;
}
