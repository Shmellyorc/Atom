#include "file.h"
#include "bytes.h"
#include "packed/packed.h"
#include <fcntl.h>

const char *file_text(AtomValue value, char scratch[5])
{
    const char *bytes;
    size_t length;
    if (!value_bytes(value, scratch, &bytes, &length) || memchr(bytes, 0, length))
    {
        return NULL;
    }
    if (bytes == scratch)
    {
        scratch[length] = 0;
    }
    return bytes;
}

AtomStatus file_error(AtomVM *vm, const char *operation, int error)
{
    return vm_fail(vm, ATOM_RUNTIME_ERROR, NULL, (Location){ 0 }, "%s: %s", operation, uv_strerror(error));
}

static int close_handle(uv_file handle)
{
    uv_fs_t request;
    int result = uv_fs_close(NULL, &request, handle, NULL);
    uv_fs_req_cleanup(&request);
    return result;
}

static void finalize_file(void *object, void *data)
{
    (void)data;
    File *file = object;
    if (file->open)
    {
        close_handle(file->handle);
    }
    file->open = false;
}

static File *file_arg(AtomVM *vm, AtomValue value)
{
    if (vm->config.allow_files && value.type == ATOM_FILE)
    {
        File *file = (File *)value.as.object;
        if (file->owner == vm->identity && file->open)
        {
            return file;
        }
    }
    atom_error(vm, "expected an open file owned by this VM");
    return NULL;
}

AtomStatus file_stat(AtomVM *vm, File *file, uv_stat_t *out)
{
    uv_fs_t request;
    int result = uv_fs_fstat(NULL, &request, file->handle, NULL);
    if (result >= 0)
    {
        *out = request.statbuf;
    }
    uv_fs_req_cleanup(&request);
    return result < 0 ? file_error(vm, "file information", result) : ATOM_OK;
}

static AtomStatus open_file(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    (void)ctx;
    char scratch[5], mode_scratch[5];
    const char *path = argc >= 1 ? file_text(argv[0], scratch) : NULL;
    const char *mode = argc == 2 ? file_text(argv[1], mode_scratch) : "r";
    if (!vm->config.allow_files || argc < 1 || argc > 2 || !path || !*path || !mode || !*mode)
    {
        return atom_error(vm, "fs.open expects a path and optional mode");
    }
    char initial = *mode++;
    bool binary = false, update = false;
    while (*mode)
    {
        if (*mode == 'b' && !binary)
        {
            binary = true;
        }
        else if (*mode == '+' && !update)
        {
            update = true;
        }
        else
        {
            return atom_error(vm, "invalid file mode");
        }
        ++mode;
    }
    int flags = update ? UV_FS_O_RDWR : initial == 'r' ? UV_FS_O_RDONLY : UV_FS_O_WRONLY;
    if (initial == 'w')
    {
        flags |= UV_FS_O_CREAT | UV_FS_O_TRUNC;
    }
    else if (initial == 'a')
    {
        flags |= UV_FS_O_CREAT | UV_FS_O_APPEND;
    }
    else if (initial != 'r')
    {
        return atom_error(vm, "invalid file mode");
    }
    File *file = mem_alloc(sizeof(*file));
    void *owner = vm_identity(vm);
    if (!file || !owner)
    {
        return ATOM_NO_MEMORY;
    }
    uv_fs_t request;
    int result = uv_fs_open(NULL, &request, path, flags, 0666, NULL);
    uv_fs_req_cleanup(&request);
    if (result < 0)
    {
        return file_error(vm, "open", result);
    }
    *file = (File){ .handle = result,
                    .owner = owner,
                    .open = true,
                    .readable = initial == 'r' || update,
                    .writable = initial != 'r' || update,
                    .binary = binary,
                    .append = initial == 'a' };
    if (file->append && !update)
    {
        uv_stat_t info = { 0 };
        AtomStatus status = file_stat(vm, file, &info);
        if (status != ATOM_OK || info.st_size > INT64_MAX)
        {
            close_handle(file->handle);
            return status != ATOM_OK ? status : atom_error(vm, "file is too large");
        }
        file->position = (int64_t)info.st_size;
    }
    mem_finalize(file, finalize_file);
    *out = value_object(ATOM_FILE, file);
    return ATOM_OK;
}

static AtomStatus close_file(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    (void)ctx;
    if (argc != 1)
    {
        return atom_error(vm, "fs.close expects one file");
    }
    File *file = file_arg(vm, argv[0]);
    if (!file)
    {
        return ATOM_RUNTIME_ERROR;
    }
    file->open = false;
    int result = close_handle(file->handle);
    *out = atom_null();
    return result < 0 ? file_error(vm, "close", result) : ATOM_OK;
}

static AtomStatus position(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    bool truncate = ctx != NULL;
    if (argc < 2 || argc > (truncate ? 2u : 3u) || argv[1].type != ATOM_INT)
    {
        return atom_error(vm, "expected a file, byte offset, and optional origin for seek");
    }
    File *file = file_arg(vm, argv[0]);
    if (!file)
    {
        return ATOM_RUNTIME_ERROR;
    }
    int64_t offset = argv[1].as.integer, base = 0;
    if (argc == 3)
    {
        char scratch[5];
        const char *origin = file_text(argv[2], scratch);
        if (!origin)
        {
            return atom_error(vm, "invalid seek origin");
        }
        if (!strcmp(origin, "current"))
        {
            base = file->position;
        }
        else if (!strcmp(origin, "end"))
        {
            uv_stat_t info = { 0 };
            AtomStatus status = file_stat(vm, file, &info);
            if (status != ATOM_OK)
            {
                return status;
            }
            if (info.st_size > INT64_MAX)
            {
                return atom_error(vm, "file is too large");
            }
            base = (int64_t)info.st_size;
        }
        else if (strcmp(origin, "start"))
        {
            return atom_error(vm, "invalid seek origin");
        }
    }
    if (offset < -base || offset > INT64_MAX - base)
    {
        return atom_error(vm, "file offset is out of range");
    }
    offset += base;
    if (truncate)
    {
        if (!file->writable)
        {
            return atom_error(vm, "file is read-only");
        }
        uv_fs_t request;
        int result = uv_fs_ftruncate(NULL, &request, file->handle, offset, NULL);
        uv_fs_req_cleanup(&request);
        if (result < 0)
        {
            return file_error(vm, "truncate", result);
        }
    }
    else
    {
        file->position = offset;
    }
    *out = atom_int(offset);
    return ATOM_OK;
}

static AtomStatus flush(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    (void)ctx;
    if (argc != 1)
    {
        return atom_error(vm, "fs.flush expects one file");
    }
    File *file = file_arg(vm, argv[0]);
    if (!file)
    {
        return ATOM_RUNTIME_ERROR;
    }
    uv_fs_t request;
    int result = uv_fs_fsync(NULL, &request, file->handle, NULL);
    uv_fs_req_cleanup(&request);
    *out = atom_null();
    return result < 0 ? file_error(vm, "flush", result) : ATOM_OK;
}

static AtomStatus
path_io(AtomVM *vm, AtomNative operation, const char *mode, size_t argc, const AtomValue *argv, AtomValue *out)
{
    AtomValue open_args[] = { argv[0], atom_null() }, file, ignored;
    AtomStatus status = atom_string(mode, strlen(mode), &open_args[1]);
    if (status == ATOM_OK)
    {
        status = open_file(vm, NULL, 2, open_args, &file);
    }
    if (status != ATOM_OK)
    {
        return status;
    }
    AtomValue args[] = { file, argc == 2 ? argv[1] : atom_null() };
    status = operation(vm, NULL, argc, args, out);
    AtomDiagnostic diagnostic = vm->diagnostic;
    AtomStatus closed = close_file(vm, NULL, 1, &file, &ignored);
    if (status != ATOM_OK)
    {
        vm->diagnostic = diagnostic;
        return status;
    }
    return closed;
}

AtomStatus core_read_file(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    (void)ctx;
    if (argc == 2 && (argv[0].type == ATOM_STRING || argv[0].type == ATOM_CHAR) &&
        (argv[1].type == ATOM_STRING || argv[1].type == ATOM_CHAR))
    {
        char buffer[5];
        const char *mode = file_text(argv[1], buffer);
        if (!mode || (strcmp(mode, "r") && strcmp(mode, "rb")))
        {
            return atom_error(vm, "path read mode must be r or rb");
        }
        return path_io(vm, core_read_file, mode, 1, argv, out);
    }
    if (argc < 1 || argc > 2 || (argc == 2 && (argv[1].type != ATOM_INT || argv[1].as.integer < 0)))
    {
        return atom_error(vm, "read expects a file and optional nonnegative byte count");
    }
    if (argv[0].type == ATOM_STRING || argv[0].type == ATOM_CHAR)
    {
        return path_io(vm, core_read_file, "r", argc, argv, out);
    }
    File *file = file_arg(vm, argv[0]);
    if (!file || !file->readable)
    {
        return atom_error(vm, "expected a readable file");
    }
    uint64_t remaining = argc == 2 ? (uint64_t)argv[1].as.integer : UINT64_MAX;
    Buffer buffer = { 0 };
    char chunk[8192];
    while (remaining)
    {
        if (atomic_load_explicit(&vm->interrupted, memory_order_relaxed))
        {
            return ATOM_INTERRUPTED;
        }
        unsigned size = remaining < sizeof(chunk) ? (unsigned)remaining : sizeof(chunk);
        uv_buf_t native = uv_buf_init(chunk, size);
        uv_fs_t request;
        int result = uv_fs_read(NULL, &request, file->handle, &native, 1, file->position, NULL);
        uv_fs_req_cleanup(&request);
        if (result < 0)
        {
            return file_error(vm, "read", result);
        }
        if (!result)
        {
            break;
        }
        if (file->position > INT64_MAX - result)
        {
            return atom_error(vm, "file read exceeds offset range");
        }
        file->position += result;
        remaining -= (unsigned)result;
        if (!buf_write(&buffer, chunk, (size_t)result))
        {
            return ATOM_NO_MEMORY;
        }
    }
    if (file->binary)
    {
        AtomStatus status = packed_create(vm, value_type(D_U8), true, buffer.length, out);
        if (status == ATOM_OK && buffer.length)
        {
            memcpy(((Packed *)out->as.object)->storage->data, buffer.data, buffer.length);
        }
        return status;
    }
    AtomStatus status = atom_string(buffer.data, buffer.length, out);
    return status == ATOM_RUNTIME_ERROR ? atom_error(vm, "file bytes are not valid UTF-8") : status;
}

AtomStatus core_write_file(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    (void)ctx;
    if (argc != 2)
    {
        return atom_error(vm, "write expects a file and value");
    }
    if (argv[0].type == ATOM_STRING || argv[0].type == ATOM_CHAR)
    {
        ByteSpan checked;
        AtomStatus status = bytes_read(vm, argv[1], &checked);
        if (status != ATOM_OK)
        {
            return status;
        }
        return path_io(vm, core_write_file, argv[1].type == ATOM_PACKED ? "wb" : "w", argc, argv, out);
    }
    File *file = file_arg(vm, argv[0]);
    if (!file || !file->writable)
    {
        return atom_error(vm, "expected a writable file");
    }
    char scratch[4];
    const char *data = NULL;
    size_t size = 0;
    if (file->binary && argv[1].type == ATOM_PACKED)
    {
        unsigned char *bytes = NULL;
        AtomStatus status = packed_data(vm, argv[1], &bytes, &size);
        if (status != ATOM_OK)
        {
            return status;
        }
        data = (const char *)bytes;
    }
    else if (!value_bytes(argv[1], scratch, &data, &size))
    {
        return atom_error(vm, "expected text or packed bytes");
    }
    if (size > (uint64_t)(INT64_MAX - file->position))
    {
        return atom_error(vm, "file write exceeds offset range");
    }
    size_t at = 0;
    while (at < size)
    {
        if (atomic_load_explicit(&vm->interrupted, memory_order_relaxed))
        {
            return ATOM_INTERRUPTED;
        }
        unsigned length = size - at > INT_MAX ? INT_MAX : (unsigned)(size - at);
        uv_buf_t native = uv_buf_init((char *)data + at, length);
        uv_fs_t request;
        int result =
            uv_fs_write(NULL, &request, file->handle, &native, 1, file->append ? -1 : file->position, NULL);
        uv_fs_req_cleanup(&request);
        if (result < 0)
        {
            return file_error(vm, "write", result);
        }
        if (!result)
        {
            return atom_error(vm, "write made no progress");
        }
        at += (unsigned)result;
        file->position += result;
    }
    if (file->append)
    {
        uv_stat_t info = { 0 };
        AtomStatus status = file_stat(vm, file, &info);
        if (status != ATOM_OK)
        {
            return status;
        }
        if (info.st_size > INT64_MAX)
        {
            return atom_error(vm, "file is too large");
        }
        file->position = (int64_t)info.st_size;
    }
    *out = atom_int((int64_t)size);
    return ATOM_OK;
}

AtomStatus fs_module(AtomVM *vm)
{
    static const NativeEntry entries[] = {
        { "open", open_file, NULL },          { "close", close_file, NULL }, { "seek", position, NULL },
        { "truncate", position, "truncate" }, { "flush", flush, NULL },
    };
    AtomValue module;
    AtomStatus status = table_new(ATOM_DICT, &module);
    if (status == ATOM_OK)
    {
        status = module_functions(vm, module, entries, sizeof(entries) / sizeof(*entries));
    }
    if (status == ATOM_OK)
    {
        status = fs_paths(vm, module);
    }
    return status == ATOM_OK ? atom_register_module(vm, "fs", module) : status;
}
