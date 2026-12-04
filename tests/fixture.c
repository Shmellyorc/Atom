#include <pthread.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>

#ifdef _WIN32
#define FIXTURE_EXPORT __declspec(dllexport)
#else
#define FIXTURE_EXPORT
#endif

typedef struct
{
    int32_t api, value;
} Pair;
typedef int64_t (*Callback)(int64_t);

typedef int64_t (*ZeroArgs)(void);
typedef int64_t (*ManyArgs)(int64_t,
                            int64_t,
                            int64_t,
                            int64_t,
                            int64_t,
                            int64_t,
                            int64_t,
                            int64_t,
                            int64_t,
                            int64_t,
                            int64_t,
                            int64_t,
                            int64_t,
                            int64_t,
                            int64_t,
                            int64_t,
                            int64_t);

FIXTURE_EXPORT int64_t zero_args(void)
{
    return 42;
}

FIXTURE_EXPORT int64_t invoke_zero(ZeroArgs callback)
{
    return callback();
}

FIXTURE_EXPORT int64_t invoke_many(ManyArgs callback,
                                   int64_t a,
                                   int64_t b,
                                   int64_t c,
                                   int64_t d,
                                   int64_t e,
                                   int64_t f,
                                   int64_t g,
                                   int64_t h,
                                   int64_t i,
                                   int64_t j,
                                   int64_t k,
                                   int64_t l,
                                   int64_t m,
                                   int64_t n,
                                   int64_t o,
                                   int64_t p,
                                   int64_t q)
{
    return callback(a, b, c, d, e, f, g, h, i, j, k, l, m, n, o, p, q);
}

FIXTURE_EXPORT Pair pair_add(Pair a, Pair b)
{
    return (Pair){ a.api + b.api, a.value + b.value };
}

FIXTURE_EXPORT int32_t pair_value(const Pair *pair)
{
    return pair->value;
}

typedef struct
{
    uint32_t tag;
    Pair pair;
} Envelope;

FIXTURE_EXPORT Envelope make_envelope(Pair pair)
{
    return (Envelope){ 1, pair };
}

typedef struct
{
    uint64_t values[16];
} WideRecord;

FIXTURE_EXPORT WideRecord make_wide_record(uint64_t index)
{
    return (WideRecord){ .values = { [0] = index, [15] = index + 1 } };
}

FIXTURE_EXPORT WideRecord make_wide_with_callback(uint64_t index, uint64_t (*callback)(uint64_t))
{
    WideRecord record = { .values = { [0] = index } };
    record.values[15] = callback(index);
    return record;
}

typedef struct
{
    uint32_t first, second, third, fourth, fifth;
} FiveWords;

FIXTURE_EXPORT FiveWords make_five_words(uint32_t index)
{
    return (FiveWords){ index, index + 1, index + 2, index + 3, index + 4 };
}

typedef struct
{
    float x, y, width, height;
} Rectangle;

typedef struct
{
    uint8_t red, green, blue, alpha;
} Color;

FIXTURE_EXPORT Rectangle move_rectangle(Rectangle value, float offset)
{
    value.x += offset;
    return value;
}

FIXTURE_EXPORT Color set_alpha(Color value, uint8_t alpha)
{
    value.alpha = alpha;
    return value;
}

FIXTURE_EXPORT void set_output(uint32_t *out)
{
    *out = UINT32_C(0xcafebabe);
}

FIXTURE_EXPORT int format_numbers(char *out, uint64_t capacity, const char *format, ...)
{
    va_list args;
    va_start(args, format);
    int written = vsnprintf(out, (size_t)capacity, format, args);
    va_end(args);
    return written;
}

FIXTURE_EXPORT int64_t invoke(Callback call, int64_t value)
{
    return call(value);
}

typedef struct
{
    Callback call;
    int64_t value;
} ForeignCall;

static void *invoke_on_thread(void *context)
{
    ForeignCall *call = context;
    call->value = call->call(call->value);
    return NULL;
}

FIXTURE_EXPORT int64_t foreign_thread(Callback call)
{
    ForeignCall args = { call, 4 };
    pthread_t thread;
    if (pthread_create(&thread, NULL, invoke_on_thread, &args))
    {
        return -1;
    }
    if (pthread_join(thread, NULL))
    {
        return -1;
    }
    return args.value;
}
