#include "bytes.h"
#include <miniz.h>

static AtomStatus quota(AtomVM *vm, size_t argc, const AtomValue *argv, size_t index, size_t *out)
{
    *out = 64u * 1024u * 1024u;
    if (argc <= index)
    {
        return ATOM_OK;
    }
    AtomValue limit = argv[index];
    if (limit.type != ATOM_INT || limit.as.integer < 0 || (uint64_t)limit.as.integer > SIZE_MAX)
    {
        return atom_error(vm, "archive output limit must be a nonnegative byte count");
    }
    *out = (size_t)limit.as.integer;
    return ATOM_OK;
}

static AtomStatus compress_data(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    (void)ctx;
    if (argc < 1 || argc > 2 ||
        (argc == 2 && (argv[1].type != ATOM_INT || argv[1].as.integer < 0 || argv[1].as.integer > 9)))
    {
        return atom_error(vm, "archive.compress expects bytes and an optional level from 0 to 9");
    }
    ByteSpan input;
    AtomStatus status = bytes_read(vm, argv[0], &input);
    if (status != ATOM_OK)
    {
        return status;
    }
    if (input.length > UINT_MAX)
    {
        return atom_error(vm, "compression input is too large");
    }
    mz_ulong capacity = mz_compressBound((mz_ulong)input.length);
    unsigned char *data = mem_atomic((size_t)capacity);
    if (!data)
    {
        return ATOM_NO_MEMORY;
    }
    mz_ulong size = capacity;
    int result = mz_compress2(data,
                              &size,
                              input.data,
                              (mz_ulong)input.length,
                              argc == 2 ? (int)argv[1].as.integer : MZ_DEFAULT_COMPRESSION);
    if (result != MZ_OK)
    {
        return atom_error(vm, mz_error(result));
    }
    return bytes_copy(vm, data, (size_t)size, out);
}

static AtomStatus decompress(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    (void)ctx;
    if (argc < 1 || argc > 2)
    {
        return atom_error(vm, "archive.decompress expects bytes and an optional output limit");
    }
    ByteSpan input;
    size_t limit = 0;
    AtomStatus status = quota(vm, argc, argv, 1, &limit);
    if (status == ATOM_OK)
    {
        status = bytes_read(vm, argv[0], &input);
    }
    if (status != ATOM_OK)
    {
        return status;
    }
    mz_stream stream = { 0 };
    int result = mz_inflateInit(&stream);
    if (result != MZ_OK)
    {
        return atom_error(vm, mz_error(result));
    }
    Buffer output = { 0 };
    unsigned char bytes[16384];
    size_t position = 0;
    do
    {
        if (!stream.avail_in && position < input.length)
        {
            size_t left = input.length - position;
            stream.avail_in = left > UINT_MAX ? UINT_MAX : (unsigned)left;
            stream.next_in = input.data + position;
            position += stream.avail_in;
        }
        stream.next_out = bytes;
        stream.avail_out = sizeof(bytes);
        result = mz_inflate(&stream, MZ_NO_FLUSH);
        size_t count = sizeof(bytes) - stream.avail_out;
        if (count > limit - output.length)
        {
            status = atom_error(vm, "decompressed data exceeds the output limit");
        }
        else if (!buf_write(&output, (const char *)bytes, count))
        {
            status = ATOM_NO_MEMORY;
        }
        if (atomic_load_explicit(&vm->interrupted, memory_order_relaxed))
        {
            status = ATOM_INTERRUPTED;
        }
    } while (status == ATOM_OK && result == MZ_OK);
    size_t remainder = input.length - position + stream.avail_in;
    mz_inflateEnd(&stream);
    if (status != ATOM_OK)
    {
        return status;
    }
    if (result != MZ_STREAM_END || remainder)
    {
        return atom_error(vm, "invalid or trailing compressed data");
    }
    return bytes_copy(vm, output.data, output.length, out);
}

static bool archive_name(const char *name, size_t length)
{
    if (!length || memchr(name, 0, length) || memchr(name, '\\', length) || memchr(name, ':', length))
    {
        return false;
    }
    size_t start = 0;
    for (size_t i = 0; i <= length; ++i)
    {
        if (i < length && name[i] != '/')
        {
            continue;
        }
        size_t size = i - start;
        if (!size || (size == 1 && name[start] == '.') || (size == 2 && !memcmp(name + start, "..", 2)))
        {
            return false;
        }
        start = i + 1;
    }
    return true;
}

static AtomStatus zip_error(AtomVM *vm, mz_zip_archive *archive)
{
    return atom_error(vm, mz_zip_get_error_string(mz_zip_get_last_error(archive)));
}

static AtomStatus zip(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    (void)ctx;
    if (argc != 1 || argv[0].type != ATOM_DICT)
    {
        return atom_error(vm, "archive.zip expects a dictionary of file data");
    }
    mz_zip_archive writer = { 0 };
    if (!mz_zip_writer_init_heap(&writer, 0, 0))
    {
        return zip_error(vm, &writer);
    }
    AtomStatus status = ATOM_OK;
    AtomValue key, item;
    size_t index = 0;
    while (status == ATOM_OK && table_next(argv[0], &index, &key, &item))
    {
        const char *name;
        size_t length;
        if (!atom_string_bytes(key, &name, &length) || !archive_name(name, length))
        {
            status = atom_error(vm, "ZIP entry must be a relative file name with safe path components");
            break;
        }
        ByteSpan content;
        status = bytes_read(vm, item, &content);
        if (status == ATOM_OK &&
            !mz_zip_writer_add_mem(&writer, name, content.data, content.length, MZ_DEFAULT_COMPRESSION))
        {
            status = zip_error(vm, &writer);
        }
    }
    void *data = NULL;
    size_t size = 0;
    if (status == ATOM_OK && !mz_zip_writer_finalize_heap_archive(&writer, &data, &size))
    {
        status = zip_error(vm, &writer);
    }
    if (status == ATOM_OK)
    {
        status = bytes_copy(vm, data, size, out);
    }
    mz_free(data);
    mz_zip_writer_end(&writer);
    return status;
}

static AtomStatus unzip(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    bool listing = ctx != NULL;
    if (argc < 1 || argc > (listing ? 1u : 2u))
    {
        return atom_error(vm, "expected a ZIP archive and optional extraction limit");
    }
    ByteSpan input;
    size_t limit = 0;
    AtomStatus status = quota(vm, argc, argv, 1, &limit);
    if (status == ATOM_OK)
    {
        status = bytes_read(vm, argv[0], &input);
    }
    if (status != ATOM_OK)
    {
        return status;
    }
    mz_zip_archive reader = { 0 };
    if (!mz_zip_reader_init_mem(&reader, input.data, input.length, 0))
    {
        return zip_error(vm, &reader);
    }
    status = table_new(ATOM_DICT, out);
    mz_uint entries = mz_zip_reader_get_num_files(&reader);
    for (mz_uint i = 0; i < entries && status == ATOM_OK; ++i)
    {
        mz_zip_archive_file_stat info;
        if (!mz_zip_reader_file_stat(&reader, i, &info))
        {
            status = zip_error(vm, &reader);
            break;
        }
        if (info.m_is_directory)
        {
            continue;
        }
        mz_uint name_size = mz_zip_reader_get_filename(&reader, i, NULL, 0);
        char *name = name_size ? mem_atomic(name_size) : NULL;
        if (!name)
        {
            status = ATOM_NO_MEMORY;
            break;
        }
        if (mz_zip_reader_get_filename(&reader, i, name, name_size) != name_size ||
            !archive_name(name, name_size - 1))
        {
            status = atom_error(vm, "ZIP entry contains an invalid file name");
            break;
        }
        AtomValue key, data;
        status = atom_string(name, name_size - 1, &key);
        if (status != ATOM_OK)
        {
            break;
        }
        if (table_lookup(*out, key, &data))
        {
            status = atom_error(vm, "duplicate ZIP file name");
            break;
        }
        if (listing)
        {
            data = atom_uint(info.m_uncomp_size);
        }
        else
        {
            if (info.m_uncomp_size > limit)
            {
                status = atom_error(vm, "ZIP contents exceed the output limit");
                break;
            }
            limit -= (size_t)info.m_uncomp_size;
            unsigned char *bytes = NULL;
            status = bytes_allocate(vm, (size_t)info.m_uncomp_size, &data, &bytes);
            if (status == ATOM_OK &&
                !mz_zip_reader_extract_to_mem(&reader, i, bytes, (size_t)info.m_uncomp_size, 0))
            {
                status = zip_error(vm, &reader);
            }
        }
        if (status == ATOM_OK)
        {
            status = table_store(vm, *out, key, data);
        }
        if (atomic_load_explicit(&vm->interrupted, memory_order_relaxed))
        {
            status = ATOM_INTERRUPTED;
        }
    }
    mz_zip_reader_end(&reader);
    return status;
}

AtomStatus archive_module(AtomVM *vm)
{
    static const NativeEntry entries[] = {
        { "compress", compress_data, NULL },
        { "decompress", decompress, NULL },
        { "zip", zip, NULL },
        { "unzip", unzip, NULL },
        { "list", unzip, "list" },
    };
    AtomValue module;
    AtomStatus status = table_new(ATOM_DICT, &module);
    if (status == ATOM_OK)
    {
        status = module_functions(vm, module, entries, sizeof(entries) / sizeof(*entries));
    }
    return status == ATOM_OK ? atom_register_module(vm, "archive", module) : status;
}
