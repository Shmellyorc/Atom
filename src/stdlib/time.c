#include "modules.h"
#include <math.h>
#include <time.h>
#include <uv.h>

static AtomStatus current_time(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    (void)argv;
    if (argc)
    {
        return atom_error(vm, "clock takes no arguments");
    }
    if (ctx)
    {
        *out = atom_float((double)uv_hrtime() / 1e9);
    }
    else
    {
        uv_timeval64_t time;
        int result = uv_gettimeofday(&time);
        if (result < 0)
        {
            return atom_error(vm, uv_strerror(result));
        }
        *out = atom_float((double)time.tv_sec + (double)time.tv_usec / 1e6);
    }
    return ATOM_OK;
}

static bool seconds(AtomValue value, double *out)
{
    if (value.type == ATOM_FLOAT)
    {
        *out = value.as.real;
    }
    else if (value.type == ATOM_INT)
    {
        *out = (double)value.as.integer;
    }
    else if (value.type == ATOM_UINT)
    {
        *out = (double)value.as.unsigned_integer;
    }
    else
    {
        return false;
    }
    return isfinite(*out);
}

static AtomStatus sleep_time(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    (void)ctx;
    double duration;
    if (argc != 1 || !seconds(argv[0], &duration) || duration < 0)
    {
        return atom_error(vm, "time.sleep expects a nonnegative duration in seconds");
    }
    uint64_t start = uv_hrtime();
    for (;;)
    {
        if (atomic_load_explicit(&vm->interrupted, memory_order_relaxed))
        {
            return ATOM_INTERRUPTED;
        }
        double remaining = duration - (double)(uv_hrtime() - start) / 1e9;
        if (remaining <= 0)
        {
            break;
        }
        uv_sleep(remaining >= 0.05 ? 50 : (unsigned)ceil(remaining * 1000));
    }
    *out = atom_null();
    return ATOM_OK;
}

static bool utc_breakdown(time_t time, struct tm *result)
{
#ifdef _WIN32
    return gmtime_s(result, &time) == 0;
#else
    return gmtime_r(&time, result) != NULL;
#endif
}

static AtomStatus format_time(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    (void)ctx;
    double value;
    if (argc < 1 || argc > 2 || !seconds(argv[0], &value) ||
        (argc == 2 && (argv[1].type != ATOM_INT || argv[1].as.integer < -1439 || argv[1].as.integer > 1439)))
    {
        return atom_error(vm, "time.format expects a timestamp and optional UTC offset in minutes");
    }
    int offset = argc == 2 ? (int)argv[1].as.integer : 0;
    value += offset * 60;
    if (value < -62135596800.0 || value >= 253402300800.0)
    {
        return atom_error(vm, "timestamp must fall within years 0001 through 9999");
    }
    double whole = floor(value);
    unsigned micros = (unsigned)floor((value - whole) * 1e6 + 0.5);
    if (micros == 1000000)
    {
        whole += 1;
        micros = 0;
    }
    time_t stamp = (time_t)whole;
    struct tm broken;
    if ((double)stamp != whole || !utc_breakdown(stamp, &broken) || broken.tm_year > 8099)
    {
        return atom_error(vm, "timestamp is out of range on this platform");
    }
    Buffer buffer = { 0 };
    if (!buf_format(&buffer,
                    "%04d-%02d-%02dT%02d:%02d:%02d",
                    broken.tm_year + 1900,
                    broken.tm_mon + 1,
                    broken.tm_mday,
                    broken.tm_hour,
                    broken.tm_min,
                    broken.tm_sec) ||
        (micros && !buf_format(&buffer, ".%06u", micros)))
    {
        return ATOM_NO_MEMORY;
    }
    int magnitude = abs(offset);
    bool timezone =
        offset ? buf_format(&buffer, "%c%02d:%02d", offset < 0 ? '-' : '+', magnitude / 60, magnitude % 60)
               : buf_write(&buffer, "Z", 1);
    if (!timezone)
    {
        return ATOM_NO_MEMORY;
    }
    return atom_string(buffer.data, buffer.length, out);
}

static int digits(const char *bytes, size_t length)
{
    int value = 0;
    for (size_t i = 0; i < length; ++i)
    {
        if (bytes[i] < '0' || bytes[i] > '9')
        {
            return -1;
        }
        value = value * 10 + bytes[i] - '0';
    }
    return value;
}

static int64_t days_before_year(int year)
{
    int64_t y = year - 1;
    return 365 * y + y / 4 - y / 100 + y / 400;
}

static AtomStatus parse_time(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    (void)ctx;
    const char *s;
    size_t length;
    if (argc != 1 || !atom_string_bytes(argv[0], &s, &length) || length < 20)
    {
        return atom_error(vm, "time.parse expects an ISO 8601 timestamp");
    }
    if (s[4] != '-' || s[7] != '-' || s[10] != 'T' || s[13] != ':' || s[16] != ':')
    {
        goto invalid;
    }
    int year = digits(s, 4), month = digits(s + 5, 2), day = digits(s + 8, 2);
    int hour = digits(s + 11, 2), minute = digits(s + 14, 2), second = digits(s + 17, 2);
    static const int month_days[] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    bool leap = year % 4 == 0 && (year % 100 != 0 || year % 400 == 0);
    if (year < 1 || month < 1 || month > 12 || day < 1 || day > month_days[month - 1] + (month == 2 && leap) ||
        hour < 0 || hour > 23 || minute < 0 || minute > 59 || second < 0 || second > 59)
    {
        goto invalid;
    }
    int64_t days = days_before_year(year) - days_before_year(1970) + day - 1;
    for (int m = 1; m < month; ++m)
    {
        days += month_days[m - 1] + (m == 2 && leap);
    }
    double fractional = 0, place = 0.1;
    size_t pos = 19;
    if (s[pos] == '.')
    {
        size_t first = ++pos;
        while (pos < length && s[pos] >= '0' && s[pos] <= '9')
        {
            fractional += (s[pos++] - '0') * place;
            place *= 0.1;
        }
        if (pos == first)
        {
            goto invalid;
        }
    }
    int offset = 0;
    if (pos + 1 != length || s[pos] != 'Z')
    {
        if (length - pos != 6 || (s[pos] != '+' && s[pos] != '-') || s[pos + 3] != ':')
        {
            goto invalid;
        }
        int hours = digits(s + pos + 1, 2), minutes = digits(s + pos + 4, 2);
        if (hours < 0 || hours > 23 || minutes < 0 || minutes > 59)
        {
            goto invalid;
        }
        offset = (hours * 3600 + minutes * 60) * (s[pos] == '+' ? 1 : -1);
    }
    int64_t whole = days * 86400 + hour * 3600 + minute * 60 + second - offset;
    *out = atom_float((double)whole + fractional);
    return ATOM_OK;
invalid:
    return atom_error(vm, "invalid ISO 8601 timestamp");
}

AtomStatus time_module(AtomVM *vm)
{
    static const NativeEntry entries[] = {
        { "now", current_time, NULL }, { "monotonic", current_time, "monotonic" },
        { "sleep", sleep_time, NULL }, { "format", format_time, NULL },
        { "parse", parse_time, NULL },
    };
    AtomValue module;
    AtomStatus status = table_new(ATOM_DICT, &module);
    if (status == ATOM_OK)
    {
        status = module_functions(vm, module, entries, sizeof(entries) / sizeof(*entries));
    }
    return status == ATOM_OK ? atom_register_module(vm, "time", module) : status;
}
