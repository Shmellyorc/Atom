#include <stdint.h>

typedef struct
{
    int32_t x, y;
} Pair;

int64_t bench_step(int64_t value)
{
    return (value * 33 + 17) % 1000003;
}

int64_t bench_weighted(int64_t a, int64_t b, int64_t c, int64_t d)
{
    return a + b * 2 + c * 3 + d * 4;
}

Pair bench_shift(Pair value, int32_t delta)
{
    return (Pair){ value.x + delta, value.y + delta * 2 };
}

int64_t bench_fill(int32_t *out, int64_t count, int64_t start)
{
    int64_t total = 0;
    for (int64_t i = 0; i < count; ++i)
    {
        out[i] = (int32_t)(start + i);
        total += out[i];
    }
    return total;
}

int64_t bench_invoke(int64_t (*callback)(int64_t), int64_t value)
{
    return callback(value);
}
