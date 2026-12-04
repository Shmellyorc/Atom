#include "files_internal.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include "win_encoding.h"
#endif

bool atom_file_read(const char *path, char **out, size_t *length)
{
#ifdef _WIN32
    wchar_t *wide = win_wide(path);
    FILE *file = wide ? _wfopen(wide, L"rb") : NULL;
    free(wide);
#else
    FILE *file = fopen(path, "rb");
#endif
    if (!file)
    {
        return false;
    }
    size_t used = 0, capacity = 8192;
    char *data = malloc(capacity);
    while (data)
    {
        used += fread(data + used, 1, capacity - used, file);
        if (ferror(file))
        {
            break;
        }
        if (feof(file))
        {
            fclose(file);
            *out = data;
            *length = used;
            return true;
        }
        if (capacity > SIZE_MAX / 2)
        {
            break;
        }
        char *next = realloc(data, capacity * 2);
        if (!next)
        {
            break;
        }
        data = next;
        capacity *= 2;
    }
    free(data);
    fclose(file);
    return false;
}

char *atom_file_canonical(const char *path)
{
#ifdef _WIN32
    wchar_t *wide = win_wide(path);
    wchar_t *full = wide ? _wfullpath(NULL, wide, 0) : NULL;
    char *result = full ? win_utf8(full) : NULL;
    free(wide);
    free(full);
    return result;
#else
    return realpath(path, NULL);
#endif
}

char *atom_module_candidate(const char *importer, const char *name)
{
    const char *slash = strrchr(importer, '/');
#ifdef _WIN32
    const char *backslash = strrchr(importer, '\\');
    if (backslash && (!slash || backslash > slash))
    {
        slash = backslash;
    }
    bool absolute = name[0] == '/' || name[0] == '\\' || (name[0] && name[1] == ':');
#else
    bool absolute = name[0] == '/';
#endif
    size_t directory = !absolute && slash ? (size_t)(slash - importer + 1) : 0;
    size_t length = strlen(name);
    if (length >= SIZE_MAX - directory)
    {
        return NULL;
    }
    char *candidate = malloc(directory + length + 1);
    if (!candidate)
    {
        return NULL;
    }
    memcpy(candidate, importer, directory);
    memcpy(candidate + directory, name, length + 1);
    return candidate;
}

bool atom_file_module_load(void *context, const char *importer, const char *name, AtomSource *source)
{
    (void)context;
    char *candidate = atom_module_candidate(importer, name);
    if (!candidate)
    {
        return false;
    }
    char *path = atom_file_canonical(candidate);
    free(candidate);
    if (!path)
    {
        return false;
    }
    char *text;
    size_t length;
    if (!atom_file_read(path, &text, &length))
    {
        free(path);
        return false;
    }
    *source = (AtomSource){ path, text, length };
    return true;
}

void atom_file_module_release(void *context, const AtomSource *source)
{
    (void)context;
    free((void *)source->filename);
    free((void *)source->source);
}

bool atom_module_search(const AtomModulePaths *paths,
                        const char *importer,
                        const char *name,
                        AtomLoadModule load,
                        void *context,
                        AtomSource *source)
{
    if (load(context, importer, name, source))
    {
        return true;
    }
    if (!paths || !*name || name[0] == '/' || name[0] == '\\' ||
        (name[0] == '.' &&
         (name[1] == '/' || name[1] == '\\' || (name[1] == '.' && (name[2] == '/' || name[2] == '\\')))))
    {
        return false;
    }
#ifdef _WIN32
    if (name[1] == ':')
    {
        return false;
    }
#endif
    size_t length = strlen(name);
    for (size_t i = 0; i < paths->count; ++i)
    {
        const char *directory = paths->directories[i];
        size_t prefix = strlen(directory);
        if (length > SIZE_MAX - prefix - 2)
        {
            return false;
        }
        char *anchor = malloc(prefix + 3);
        if (!anchor)
        {
            return false;
        }
        memcpy(anchor, directory, prefix);
        memcpy(anchor + prefix, "/_", 3);
        bool found = load(context, anchor, name, source);
        free(anchor);
        if (found)
        {
            return true;
        }
    }
    return false;
}

bool atom_path_module_load(void *context, const char *importer, const char *name, AtomSource *source)
{
    return atom_module_search(context, importer, name, atom_file_module_load, NULL, source);
}
