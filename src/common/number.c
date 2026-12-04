#include "common.h"
#include <locale.h>
#include <stdio.h>
#ifdef __APPLE__
#include <xlocale.h>
#endif

double parse_real(const char *text, char **end)
{
#ifdef _WIN32
    _locale_t locale = _create_locale(LC_NUMERIC, "C");
    if (!locale)
    {
        *end = (char *)text;
        return 0;
    }
    double result = _strtod_l(text, end, locale);
    _free_locale(locale);
#else
    locale_t locale = newlocale(LC_NUMERIC_MASK, "C", (locale_t)0);
    if (!locale)
    {
        *end = (char *)text;
        return 0;
    }
    double result = strtod_l(text, end, locale);
    freelocale(locale);
#endif
    return result;
}

bool format_real(Buffer *buffer, double value)
{
    char text[64];
#ifdef _WIN32
    _locale_t locale = _create_locale(LC_NUMERIC, "C");
    if (!locale)
    {
        return false;
    }
    int size = _snprintf_l(text, sizeof(text), "%.17g", locale, value);
    _free_locale(locale);
#else
    locale_t locale = newlocale(LC_NUMERIC_MASK, "C", (locale_t)0);
    if (!locale)
    {
        return false;
    }
    locale_t previous = uselocale(locale);
    if (!previous)
    {
        freelocale(locale);
        return false;
    }
    int size = snprintf(text, sizeof(text), "%.17g", value);
    uselocale(previous);
    freelocale(locale);
#endif
    return size >= 0 && (size_t)size < sizeof(text) && buf_write(buffer, text, (size_t)size);
}
