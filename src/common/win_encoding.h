#ifndef ATOM_WIN_ENCODING_H
#define ATOM_WIN_ENCODING_H

#include <stdint.h>
#include <stdlib.h>
#include <windows.h>

static inline wchar_t *win_wide(const char *utf8)
{
    int count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8, -1, NULL, 0);
    if (count <= 0 || (size_t)count > SIZE_MAX / sizeof(wchar_t))
    {
        return NULL;
    }
    wchar_t *wide = malloc((size_t)count * sizeof(*wide));
    if (wide && !MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8, -1, wide, count))
    {
        free(wide);
        return NULL;
    }
    return wide;
}

static inline char *win_utf8(const wchar_t *wide)
{
    int count = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide, -1, NULL, 0, NULL, NULL);
    if (count <= 0)
    {
        return NULL;
    }
    char *utf8 = malloc((size_t)count);
    if (utf8 && !WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide, -1, utf8, count, NULL, NULL))
    {
        free(utf8);
        return NULL;
    }
    return utf8;
}

#endif
