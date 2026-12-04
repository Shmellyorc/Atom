#include "files.h"
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include "common/win_encoding.h"
#else
#include <sys/stat.h>
#include <unistd.h>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif
#endif

bool file_write(void *context, const char *bytes, size_t length)
{
    return fwrite(bytes, 1, length, context) == length;
}

bool file_same_path(const char *left, const char *right)
{
#ifdef _WIN32
    wchar_t *a = win_wide(left), *b = win_wide(right);
    bool same = a && b && CompareStringOrdinal(a, -1, b, -1, TRUE) == CSTR_EQUAL;
    free(a);
    free(b);
    return same;
#else
    return !strcmp(left, right);
#endif
}

char *file_executable_path(void)
{
#ifdef _WIN32
    for (DWORD size = 256; size <= 32768; size *= 2)
    {
        wchar_t *wide = malloc((size_t)size * sizeof(*wide));
        if (!wide)
        {
            return NULL;
        }
        DWORD used = GetModuleFileNameW(NULL, wide, size);
        char *name = used && used < size ? win_utf8(wide) : NULL;
        free(wide);
        if (used < size)
        {
            return name;
        }
    }
    return NULL;
#elif defined(__APPLE__)
    uint32_t size = 0;
    _NSGetExecutablePath(NULL, &size);
    char *path = malloc(size);
    char *canonical = path && !_NSGetExecutablePath(path, &size) ? atom_file_canonical(path) : NULL;
    free(path);
    return canonical;
#else
    return atom_file_canonical("/proc/self/exe");
#endif
}

FILE *file_open_read(const char *path)
{
#ifdef _WIN32
    wchar_t *wide = win_wide(path);
    FILE *file = wide ? _wfopen(wide, L"rb") : NULL;
    free(wide);
    return file;
#else
    return fopen(path, "rb");
#endif
}

FILE *file_temporary(const char *output, char **temporary)
{
    *temporary = NULL;
#ifdef _WIN32
    char *full = atom_file_canonical(output);
    wchar_t *directory = full ? win_wide(full) : NULL;
    free(full);
    if (!directory)
    {
        return NULL;
    }
    wchar_t *slash = wcsrchr(directory, L'\\'), *other = wcsrchr(directory, L'/');
    if (other && (!slash || other > slash))
    {
        slash = other;
    }
    if (!slash)
    {
        free(directory);
        return NULL;
    }
    slash[1] = 0;
    wchar_t name[MAX_PATH];
    bool created = GetTempFileNameW(directory, L"atm", 0, name) != 0;
    free(directory);
    if (!created)
    {
        return NULL;
    }
    char *path = win_utf8(name);
    FILE *file = path ? _wfopen(name, L"wb") : NULL;
    if (!file)
    {
        DeleteFileW(name);
        free(path);
        return NULL;
    }
#else
    static const char suffix[] = ".tmp.XXXXXX";
    size_t length = strlen(output);
    if (length > SIZE_MAX - sizeof(suffix))
    {
        return NULL;
    }
    char *path = malloc(length + sizeof(suffix));
    if (!path)
    {
        return NULL;
    }
    memcpy(path, output, length);
    memcpy(path + length, suffix, sizeof(suffix));
    int fd = mkstemp(path);
    if (fd < 0)
    {
        free(path);
        return NULL;
    }
    FILE *file = fdopen(fd, "wb");
    if (!file)
    {
        close(fd);
        unlink(path);
        free(path);
        return NULL;
    }
#endif
    *temporary = path;
    return file;
}

bool file_replace(const char *temporary, const char *output)
{
#ifdef _WIN32
    wchar_t *from = win_wide(temporary), *to = win_wide(output);
    bool replaced = from && to && MoveFileExW(from, to, MOVEFILE_REPLACE_EXISTING);
    free(from);
    free(to);
    return replaced;
#else
    return rename(temporary, output) == 0;
#endif
}

void file_remove(const char *path)
{
#ifdef _WIN32
    wchar_t *wide = win_wide(path);
    if (wide)
    {
        DeleteFileW(wide);
    }
    free(wide);
#else
    unlink(path);
#endif
}

bool file_finish(FILE *file, char *temporary, const char *output, bool ok)
{
    if (fclose(file))
    {
        ok = false;
    }
    if (ok)
    {
        ok = file_replace(temporary, output);
    }
    if (!ok)
    {
        file_remove(temporary);
    }
    free(temporary);
    return ok;
}

bool bytecode_write(const AtomProgram *program, const char *output)
{
    char *temporary;
    FILE *file = file_temporary(output, &temporary);
    if (!file)
    {
        return false;
    }
#ifndef _WIN32
    struct stat original;
    if (!stat(output, &original) && fchmod(fileno(file), original.st_mode & 0777))
    {
        return file_finish(file, temporary, output, false);
    }
#endif
    bool ok = atom_encode(program, file_write, file) == ATOM_OK;
    return file_finish(file, temporary, output, ok);
}
