#include "file.h"
#include <sys/stat.h>

#ifndef S_ISLNK
#define S_ISLNK(mode) (((mode) & S_IFMT) == S_IFLNK)
#endif

static AtomStatus inspect(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    char scratch[5];
    const char *path = argc ? file_text(argv[0], scratch) : NULL;
    if (argc != 1 || !path || !*path || !vm->config.allow_files)
    {
        return atom_error(vm, "expected one filesystem path");
    }
    uv_fs_t request;
    int result = uv_fs_lstat(NULL, &request, path, NULL);
    uv_stat_t info = { 0 };
    if (result >= 0)
    {
        info = request.statbuf;
    }
    uv_fs_req_cleanup(&request);
    if (!ctx && (result >= 0 || result == UV_ENOENT || result == UV_ENOTDIR))
    {
        *out = atom_bool(result >= 0);
        return ATOM_OK;
    }
    if (result < 0)
    {
        return file_error(vm, "file information", result);
    }
    const char *kind = S_ISDIR(info.st_mode)   ? "directory"
                       : S_ISREG(info.st_mode) ? "file"
                       : S_ISLNK(info.st_mode) ? "link"
                                               : "other";
    AtomValue type;
    AtomStatus status = table_new(ATOM_DICT, out);
    if (status == ATOM_OK)
    {
        status = atom_string(kind, strlen(kind), &type);
    }
    if (status == ATOM_OK)
    {
        status = module_value(vm, *out, "kind", type);
    }
    if (status == ATOM_OK)
    {
        status = module_value(vm, *out, "size", atom_uint(info.st_size));
    }
    if (status == ATOM_OK)
    {
        status = module_value(vm, *out, "mode", atom_uint(info.st_mode & 07777));
    }
    if (status == ATOM_OK)
    {
        status = module_value(
            vm, *out, "modified", atom_float((double)info.st_mtim.tv_sec + (double)info.st_mtim.tv_nsec / 1e9));
    }
    return status;
}

static AtomStatus list(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    (void)ctx;
    char scratch[5];
    const char *path = argc ? file_text(argv[0], scratch) : NULL;
    if (argc != 1 || !path || !*path || !vm->config.allow_files)
    {
        return atom_error(vm, "fs.list expects one directory path");
    }
    uv_fs_t request;
    int result = uv_fs_scandir(NULL, &request, path, 0, NULL);
    AtomStatus status = result < 0 ? file_error(vm, "list directory", result) : table_new(ATOM_ARRAY, out);
    uv_dirent_t entry;
    while (status == ATOM_OK && (result = uv_fs_scandir_next(&request, &entry)) == 0)
    {
        AtomValue name;
        status = atom_string(entry.name, strlen(entry.name), &name);
        if (status == ATOM_RUNTIME_ERROR)
        {
            status = atom_error(vm, "directory entry is not valid UTF-8");
        }
        if (status == ATOM_OK)
        {
            status = table_append(vm, *out, name);
        }
    }
    uv_fs_req_cleanup(&request);
    return status == ATOM_OK && result != UV_EOF ? file_error(vm, "list directory", result) : status;
}

static int create_directory(const char *path, bool accept_existing)
{
    uv_fs_t request;
    int result = uv_fs_mkdir(NULL, &request, path, 0777, NULL);
    uv_fs_req_cleanup(&request);
    if (result != UV_EEXIST || !accept_existing)
    {
        return result;
    }
    result = uv_fs_stat(NULL, &request, path, NULL);
    bool directory = result >= 0 && S_ISDIR(request.statbuf.st_mode);
    uv_fs_req_cleanup(&request);
    return directory ? 0 : result < 0 ? result : UV_ENOTDIR;
}

static bool separator(char ch)
{
#ifdef _WIN32
    return ch == '/' || ch == '\\';
#else
    return ch == '/';
#endif
}

static AtomStatus directory(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    (void)ctx;
    char scratch[5];
    const char *path = argc ? file_text(argv[0], scratch) : NULL;
    if (argc < 1 || argc > 2 || !path || !*path || !vm->config.allow_files ||
        (argc == 2 && argv[1].type != ATOM_BOOL))
    {
        return atom_error(vm, "fs.mkdir expects a path and optional recursive boolean");
    }
    bool recursive = argc == 2 && argv[1].as.boolean;
    int result = 0;
    if (recursive)
    {
        char *work = mem_text(path, strlen(path));
        if (!work)
        {
            return ATOM_NO_MEMORY;
        }
        size_t start = 0;
#ifdef _WIN32
        if (work[0] && work[1] == ':')
        {
            start = 2;
        }
        else if (separator(work[0]) && separator(work[1]))
        {
            start = 2;
            for (unsigned component = 0; component < 2; ++component)
            {
                while (work[start] && !separator(work[start]))
                {
                    ++start;
                }
                if (work[start])
                {
                    ++start;
                }
            }
        }
#endif
        for (size_t i = start; result >= 0 && work[i]; ++i)
        {
            if (i == start || !separator(work[i]) || separator(work[i - 1]))
            {
                continue;
            }
            char saved = work[i];
            work[i] = 0;
            result = create_directory(work, true);
            work[i] = saved;
        }
    }
    if (result >= 0)
    {
        result = create_directory(path, recursive);
    }
    *out = atom_null();
    return result < 0 ? file_error(vm, "create directory", result) : ATOM_OK;
}

static AtomStatus erase(AtomVM *vm, const char *path, bool recursive, unsigned depth)
{
    if (depth >= 256)
    {
        return atom_error(vm, "directory nesting limit exceeded");
    }
    if (atomic_load_explicit(&vm->interrupted, memory_order_relaxed))
    {
        return ATOM_INTERRUPTED;
    }
    uv_fs_t request;
    int result = uv_fs_lstat(NULL, &request, path, NULL);
    bool directory = result >= 0 && S_ISDIR(request.statbuf.st_mode);
    uv_fs_req_cleanup(&request);
    if (result < 0)
    {
        return file_error(vm, "remove", result);
    }
    if (directory && recursive)
    {
        result = uv_fs_scandir(NULL, &request, path, 0, NULL);
        AtomStatus status = result >= 0 ? ATOM_OK : file_error(vm, "list directory", result);
        uv_dirent_t entry;
        while (status == ATOM_OK && (result = uv_fs_scandir_next(&request, &entry)) == 0)
        {
            Buffer child = { 0 };
            if (!buf_format(&child, "%s/%s", path, entry.name))
            {
                status = ATOM_NO_MEMORY;
            }
            else
            {
                status = erase(vm, child.data, true, depth + 1);
            }
        }
        uv_fs_req_cleanup(&request);
        if (status != ATOM_OK)
        {
            return status;
        }
        if (result != UV_EOF)
        {
            return file_error(vm, "list directory", result);
        }
    }
    result = directory ? uv_fs_rmdir(NULL, &request, path, NULL) : uv_fs_unlink(NULL, &request, path, NULL);
    uv_fs_req_cleanup(&request);
    return result < 0 ? file_error(vm, "remove", result) : ATOM_OK;
}

static AtomStatus remove_path(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    (void)ctx;
    char scratch[5];
    const char *path = argc ? file_text(argv[0], scratch) : NULL;
    if (argc < 1 || argc > 2 || !path || !*path || !vm->config.allow_files ||
        (argc == 2 && argv[1].type != ATOM_BOOL))
    {
        return atom_error(vm, "fs.remove expects a path and optional recursive boolean");
    }
    *out = atom_null();
    return erase(vm, path, argc == 2 && argv[1].as.boolean, 0);
}

static AtomStatus temporary(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    if (argc > 1 || !vm->config.allow_files)
    {
        return atom_error(vm, "expected an optional temporary path template");
    }
    char scratch[5];
    const char *path = argc ? file_text(argv[0], scratch) : NULL;
    if (argc && (!path || !*path))
    {
        return atom_error(vm, "invalid temporary path template");
    }
    Buffer generated = { 0 };
    if (!path)
    {
        size_t length = 4096;
        char *directory = mem_atomic(length);
        if (!directory)
        {
            return ATOM_NO_MEMORY;
        }
        int result = uv_os_tmpdir(directory, &length);
        if (result == UV_ENOBUFS)
        {
            directory = mem_atomic(length);
            if (!directory)
            {
                return ATOM_NO_MEMORY;
            }
            result = uv_os_tmpdir(directory, &length);
        }
        if (result < 0)
        {
            return file_error(vm, "temporary directory", result);
        }
        if (!buf_format(&generated, "%s/atom-XXXXXX", directory))
        {
            return ATOM_NO_MEMORY;
        }
        path = generated.data;
    }
    uv_fs_t request;
    int result = ctx ? uv_fs_mkdtemp(NULL, &request, path, NULL) : uv_fs_mkstemp(NULL, &request, path, NULL);
    AtomStatus status = result < 0 ? file_error(vm, "create temporary path", result)
                                   : atom_string(request.path, strlen(request.path), out);
    uv_fs_req_cleanup(&request);
    if (!ctx && result >= 0)
    {
        int closed = uv_fs_close(NULL, &request, (uv_file)result, NULL);
        uv_fs_req_cleanup(&request);
        if (status == ATOM_OK && closed < 0)
        {
            status = file_error(vm, "close temporary file", closed);
        }
    }
    return status;
}

static AtomStatus symlink_path(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    (void)ctx;
    char target_buffer[5], link_buffer[5];
    const char *target = argc >= 2 ? file_text(argv[0], target_buffer) : NULL;
    const char *link = argc >= 2 ? file_text(argv[1], link_buffer) : NULL;
    if (argc < 2 || argc > 3 || !target || !*target || !link || !*link || !vm->config.allow_files ||
        (argc == 3 && argv[2].type != ATOM_BOOL))
    {
        return atom_error(vm, "fs.symlink expects target, link path, and optional directory boolean");
    }
    uv_fs_t request;
    int result = uv_fs_symlink(
        NULL, &request, target, link, argc == 3 && argv[2].as.boolean ? UV_FS_SYMLINK_DIR : 0, NULL);
    uv_fs_req_cleanup(&request);
    *out = atom_null();
    return result < 0 ? file_error(vm, "create symbolic link", result) : ATOM_OK;
}

static AtomStatus read_link(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    (void)ctx;
    char scratch[5];
    const char *path = argc == 1 ? file_text(argv[0], scratch) : NULL;
    if (!vm->config.allow_files || !path || !*path)
    {
        return atom_error(vm, "fs.readlink expects a link path");
    }
    uv_fs_t request;
    int result = uv_fs_readlink(NULL, &request, path, NULL);
    AtomStatus status = result < 0 ? file_error(vm, "read symbolic link", result)
                                   : atom_string(request.ptr, strlen(request.ptr), out);
    uv_fs_req_cleanup(&request);
    return status;
}

static AtomStatus permissions(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    (void)ctx;
    char scratch[5];
    const char *path = argc == 2 ? file_text(argv[0], scratch) : NULL;
    if (!vm->config.allow_files || !path || !*path || argv[1].type != ATOM_INT || argv[1].as.integer < 0 ||
        argv[1].as.integer > 07777)
    {
        return atom_error(vm, "fs.chmod expects a path and permission bits");
    }
    uv_fs_t request;
    int result = uv_fs_chmod(NULL, &request, path, (int)argv[1].as.integer, NULL);
    uv_fs_req_cleanup(&request);
    *out = atom_null();
    return result < 0 ? file_error(vm, "set file permissions", result) : ATOM_OK;
}

static AtomStatus transfer(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    bool copy = ctx != NULL;
    char from_scratch[5], to_scratch[5];
    const char *from = argc >= 2 ? file_text(argv[0], from_scratch) : NULL;
    const char *to = argc >= 2 ? file_text(argv[1], to_scratch) : NULL;
    if (argc < 2 || argc > (copy ? 3u : 2u) || !from || !*from || !to || !*to || !vm->config.allow_files ||
        (argc == 3 && argv[2].type != ATOM_BOOL))
    {
        return atom_error(vm,
                          "expected source and destination paths, with an optional overwrite flag for copy");
    }
    uv_fs_t request;
    int result =
        copy ? uv_fs_copyfile(
                   NULL, &request, from, to, argc == 3 && argv[2].as.boolean ? 0 : UV_FS_COPYFILE_EXCL, NULL)
             : uv_fs_rename(NULL, &request, from, to, NULL);
    uv_fs_req_cleanup(&request);
    *out = atom_null();
    return result < 0 ? file_error(vm, copy ? "copy" : "move", result) : ATOM_OK;
}

AtomStatus fs_paths(AtomVM *vm, AtomValue module)
{
    static const NativeEntry entries[] = {
        { "exists", inspect, NULL },
        { "info", inspect, "info" },
        { "list", list, NULL },
        { "mkdir", directory, NULL },
        { "remove", remove_path, NULL },
        { "copy", transfer, "copy" },
        { "move", transfer, NULL },
        { "temporary_file", temporary, NULL },
        { "temporary_directory", temporary, "directory" },
        { "symlink", symlink_path, NULL },
        { "readlink", read_link, NULL },
        { "chmod", permissions, NULL },
    };
    return module_functions(vm, module, entries, sizeof(entries) / sizeof(*entries));
}
