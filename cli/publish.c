#include "publish.h"
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#ifndef _WIN32
#include <sys/stat.h>
#include <unistd.h>
typedef off_t FileOffset;
#define file_seek fseeko
#define file_tell ftello
#else
typedef int64_t FileOffset;
#define file_seek _fseeki64
#define file_tell _ftelli64
#endif

static const unsigned char marker[8] = { 'A', 'T', 'O', 'M', 'E', 'X', 'E', 2 };
enum
{
    FOOTER = 16
};

static uint64_t decode_length(const unsigned char bytes[8])
{
    uint64_t size = 0;
    for (unsigned i = 0; i < 8; ++i)
    {
        size |= (uint64_t)bytes[i] << (8 * i);
    }
    return size;
}

static int seek_bundle(FILE *file, FileOffset *first, size_t *length)
{
    if (file_seek(file, 0, SEEK_END))
    {
        return -1;
    }
    FileOffset end = file_tell(file);
    if (end < (FileOffset)FOOTER)
    {
        return end < 0 ? -1 : 0;
    }
    if (file_seek(file, end - FOOTER, SEEK_SET))
    {
        return -1;
    }
    unsigned char trailer[FOOTER];
    if (fread(trailer, 1, sizeof(trailer), file) != sizeof(trailer))
    {
        return -1;
    }
    if (memcmp(trailer, marker, sizeof(marker)))
    {
        return 0;
    }
    uint64_t size = decode_length(trailer + 8);
    if (size > (uint64_t)(end - FOOTER) || size > SIZE_MAX || !size)
    {
        return -1;
    }
    *first = end - FOOTER - (FileOffset)size;
    *length = (size_t)size;
    if (file_seek(file, *first, SEEK_SET))
    {
        return -1;
    }
    return 1;
}

static FILE *open_self(void)
{
    char *path = file_executable_path();
    FILE *self = path ? file_open_read(path) : NULL;
    free(path);
    return self;
}

int bundle_read(char **bytes, size_t *length)
{
    FILE *self = open_self();
    if (!self)
    {
        return 0;
    }
    FileOffset start;
    int found = seek_bundle(self, &start, length);
    if (found <= 0)
    {
        fclose(self);
        return found;
    }
    *bytes = malloc(*length);
    if (!*bytes || fread(*bytes, 1, *length, self) != *length)
    {
        free(*bytes);
        *bytes = NULL;
        found = -1;
    }
    fclose(self);
    return found;
}

bool bundle_publish(const char *data, size_t size, const char *input, const char *output)
{
    char *resolved = atom_file_canonical(output);
    bool same = resolved && file_same_path(input, resolved);
    free(resolved);
    if (same)
    {
        return false;
    }
    FILE *self = open_self();
    if (!self)
    {
        return false;
    }
    FileOffset prefix = 0;
    size_t existing;
    int bundled = seek_bundle(self, &prefix, &existing);
    if (!bundled && !file_seek(self, 0, SEEK_END))
    {
        prefix = file_tell(self);
    }
    if (bundled < 0 || prefix <= 0 || file_seek(self, 0, SEEK_SET))
    {
        fclose(self);
        return false;
    }
    char *temporary;
    FILE *file = file_temporary(output, &temporary);
    if (!file)
    {
        fclose(self);
        return false;
    }
    unsigned char buffer[16384];
    bool ok = true;
    for (FileOffset remaining = prefix; ok && remaining > 0;)
    {
        size_t bytes = remaining < (FileOffset)sizeof(buffer) ? (size_t)remaining : sizeof(buffer);
        ok = fread(buffer, 1, bytes, self) == bytes && fwrite(buffer, 1, bytes, file) == bytes;
        remaining -= (FileOffset)bytes;
    }
#ifndef _WIN32
    struct stat original;
    if (ok)
    {
        ok = fstat(fileno(self), &original) == 0 &&
             fchmod(fileno(file), (original.st_mode & 0777) | S_IXUSR) == 0;
    }
#endif
    fclose(self);
    if (ok)
    {
        ok = file_write(file, data, size);
    }
    FileOffset end = file_tell(file);
    if (ok && end > prefix)
    {
        unsigned char trailer[FOOTER];
        memcpy(trailer, marker, sizeof(marker));
        uint64_t length = (uint64_t)(end - prefix);
        for (unsigned i = 0; i < 8; ++i)
        {
            trailer[8 + i] = (unsigned char)(length >> (8 * i));
        }
        ok = fwrite(trailer, 1, sizeof(trailer), file) == sizeof(trailer);
    }
    else
    {
        ok = false;
    }
    return file_finish(file, temporary, output, ok);
}
