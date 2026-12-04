#include "common.h"
#include <utf8proc.h>

size_t utf8_read(const char *data, size_t length, uint32_t *scalar)
{
    if (!length)
    {
        return 0;
    }
    unsigned char first = (unsigned char)data[0];
    if (first < 0x80)
    {
        *scalar = first;
        return 1;
    }
    utf8proc_int32_t value;
    utf8proc_ssize_t used =
        utf8proc_iterate((const utf8proc_uint8_t *)data, length > 4 ? 4 : (utf8proc_ssize_t)length, &value);
    if (used < 0)
    {
        return 0;
    }
    *scalar = (uint32_t)value;
    return (size_t)used;
}

size_t utf8_write(char data[4], uint32_t scalar)
{
    if (scalar < 0x80)
    {
        data[0] = (char)scalar;
        return 1;
    }
    if (scalar > 0x10ffff || !utf8proc_codepoint_valid((utf8proc_int32_t)scalar))
    {
        return 0;
    }
    return (size_t)utf8proc_encode_char((utf8proc_int32_t)scalar, (utf8proc_uint8_t *)data);
}

bool utf8_count(const char *data, size_t length, size_t *count)
{
    size_t scalars = 0;
    for (size_t i = 0; i < length; ++scalars)
    {
        if ((unsigned char)data[i] < 0x80)
        {
            ++i;
            continue;
        }
        uint32_t scalar;
        size_t used = utf8_read(data + i, length - i, &scalar);
        if (!used)
        {
            return false;
        }
        i += used;
    }
    if (count)
    {
        *count = scalars;
    }
    return true;
}
