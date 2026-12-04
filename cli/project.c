#include "project.h"
#include <stdlib.h>
#include <string.h>

static bool space(char ch)
{
    return ch == ' ' || ch == '\r' || ch == '\t';
}

static size_t directory_length(const char *path)
{
    const char *slash = strrchr(path, '/');
#ifdef _WIN32
    const char *backslash = strrchr(path, '\\');
    if (backslash && (!slash || backslash > slash))
    {
        slash = backslash;
    }
#endif
    return slash ? (size_t)(slash - path + 1) : 0;
}

static bool append(AtomModulePaths *paths, const char *file, const char *value, size_t length)
{
    bool absolute = value[0] == '/';
#ifdef _WIN32
    absolute |= value[0] == '\\' || (length >= 2 && value[1] == ':');
#endif
    size_t directory = absolute ? 0 : directory_length(file);
    if (length >= SIZE_MAX - directory || paths->count == SIZE_MAX / sizeof(*paths->directories))
    {
        return false;
    }
    char *path = malloc(directory + length + 1);
    if (!path)
    {
        return false;
    }
    memcpy(path, file, directory);
    memcpy(path + directory, value, length);
    path[directory + length] = 0;
    const char **next = realloc((void *)paths->directories, (paths->count + 1) * sizeof(*next));
    if (!next)
    {
        free(path);
        return false;
    }
    next[paths->count++] = path;
    paths->directories = next;
    return true;
}

void project_free(AtomModulePaths *paths, size_t explicit_paths)
{
    for (size_t i = explicit_paths; i < paths->count; ++i)
    {
        free((void *)paths->directories[i]);
    }
    free((void *)paths->directories);
}

bool project_load(const char *filename, AtomModulePaths *paths, size_t *explicit_paths)
{
    char *file = atom_file_canonical(filename), *data = NULL;
    size_t size;
    if (!file || !atom_file_read(file, &data, &size))
    {
        fprintf(stderr, "%s: cannot open project configuration\n", filename);
        free(file);
        return false;
    }
    const char **copy = malloc((paths->count ? paths->count : 1) * sizeof(*copy));
    bool ok = copy != NULL;
    AtomModulePaths loaded = { 0 };
    if (ok)
    {
        memcpy(copy, paths->directories, paths->count * sizeof(*copy));
        loaded = (AtomModulePaths){ paths->count, copy };
    }
    size_t line = 1;
    const char *end = data + size;
    for (const char *p = data; ok && p < end; ++line)
    {
        const char *last = memchr(p, '\n', (size_t)(end - p));
        const char *limit = last ? last : end;
        const char *start = p;
        p = last ? last + 1 : end;
        while (start < limit && space(*start))
        {
            ++start;
        }
        if (start == limit || *start == '#')
        {
            continue;
        }
        const char *equals = memchr(start, '=', (size_t)(limit - start));
        const char *key_end = equals;
        if (!equals)
        {
            ok = false;
            break;
        }
        while (key_end > start && space(key_end[-1]))
        {
            --key_end;
        }
        const char *value = equals + 1;
        while (value < limit && space(*value))
        {
            ++value;
        }
        while (limit > value && space(limit[-1]))
        {
            --limit;
        }
        ok = key_end - start == 11 && !memcmp(start, "module_path", 11) && value < limit &&
             !memchr(value, 0, (size_t)(limit - value)) &&
             append(&loaded, file, value, (size_t)(limit - value));
        if (!ok)
        {
            break;
        }
    }
    free(file);
    free(data);
    if (!ok)
    {
        fprintf(stderr, "%s:%zu: expected module_path = DIRECTORY\n", filename, line);
        project_free(&loaded, paths->count);
        return false;
    }
    *explicit_paths = paths->count;
    *paths = loaded;
    return true;
}
