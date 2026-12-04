#include "bytes.h"
#ifdef ATOM_WITH_TLS
#include <openssl/evp.h>
#endif

static unsigned hexadecimal(unsigned char c)
{
    if (c >= '0' && c <= '9')
    {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f')
    {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F')
    {
        return c - 'A' + 10;
    }
    return 16;
}

static AtomStatus hex(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    if (argc != 1)
    {
        return atom_error(vm, "hexadecimal conversion expects one byte sequence");
    }
    ByteSpan input;
    AtomStatus status = bytes_read(vm, argv[0], &input);
    if (status != ATOM_OK)
    {
        return status;
    }
    if (ctx)
    {
        if (input.length % 2)
        {
            return atom_error(vm, "hexadecimal input requires complete byte pairs");
        }
        unsigned char *bytes = NULL;
        status = bytes_allocate(vm, input.length / 2, out, &bytes);
        if (status != ATOM_OK)
        {
            return status;
        }
        for (size_t i = 0; i < input.length; i += 2)
        {
            unsigned high = hexadecimal(input.data[i]), low = hexadecimal(input.data[i + 1]);
            if (high == 16 || low == 16)
            {
                return atom_error(vm, "invalid hexadecimal digit");
            }
            bytes[i / 2] = (unsigned char)((high << 4) | low);
        }
        return ATOM_OK;
    }
    static const char alphabet[] = "0123456789abcdef";
    if (input.length > SIZE_MAX / 2)
    {
        return ATOM_NO_MEMORY;
    }
    size_t length = input.length * 2;
    char *bytes = mem_atomic(length ? length : 1);
    if (!bytes)
    {
        return ATOM_NO_MEMORY;
    }
    for (size_t i = 0; i < input.length; ++i)
    {
        bytes[i * 2] = alphabet[input.data[i] >> 4];
        bytes[i * 2 + 1] = alphabet[input.data[i] & 15];
    }
    return atom_string(bytes, length, out);
}

#ifdef ATOM_WITH_TLS
static unsigned base64_digit(unsigned char c)
{
    if (c >= 'A' && c <= 'Z')
    {
        return c - 'A';
    }
    if (c >= 'a' && c <= 'z')
    {
        return c - 'a' + 26;
    }
    if (c >= '0' && c <= '9')
    {
        return c - '0' + 52;
    }
    return c == '+' ? 62 : c == '/' ? 63 : 64;
}

static AtomStatus base64(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    if (argc != 1)
    {
        return atom_error(vm, "base64 conversion expects one byte sequence");
    }
    ByteSpan input;
    AtomStatus status = bytes_read(vm, argv[0], &input);
    if (status != ATOM_OK)
    {
        return status;
    }
    if (input.length > INT_MAX)
    {
        return atom_error(vm, "base64 input is too large");
    }
    if (!ctx)
    {
        size_t size = (input.length + 2) / 3 * 4;
        if (size > INT_MAX)
        {
            return atom_error(vm, "base64 result is too large");
        }
        unsigned char *text = mem_atomic(size + 1);
        if (!text)
        {
            return ATOM_NO_MEMORY;
        }
        int written = EVP_EncodeBlock(text, input.data, (int)input.length);
        return written >= 0 && (size_t)written == size ? atom_string((const char *)text, size, out)
                                                       : atom_error(vm, "base64 encoding failed");
    }
    if (!input.length)
    {
        return bytes_copy(vm, NULL, 0, out);
    }
    if (input.length % 4)
    {
        return atom_error(vm, "base64 input requires padding");
    }
    size_t padding = input.data[input.length - 1] == '=';
    if (padding && input.data[input.length - 2] == '=')
    {
        ++padding;
    }
    for (size_t i = 0; i < input.length - padding; ++i)
    {
        if (base64_digit(input.data[i]) >= 64)
        {
            return atom_error(vm, "invalid base64 character");
        }
    }
    unsigned mask = padding == 2 ? 15 : padding == 1 ? 3 : 0;
    if (base64_digit(input.data[input.length - padding - 1]) & mask)
    {
        return atom_error(vm, "invalid base64 padding bits");
    }
    size_t capacity = input.length / 4 * 3;
    unsigned char *decoded = mem_atomic(capacity);
    if (!decoded)
    {
        return ATOM_NO_MEMORY;
    }
    int written = EVP_DecodeBlock(decoded, input.data, (int)input.length);
    return written >= 0 && (size_t)written == capacity ? bytes_copy(vm, decoded, capacity - padding, out)
                                                       : atom_error(vm, "base64 decoding failed");
}
#endif

AtomStatus binary_encodings(AtomVM *vm, AtomValue module)
{
    static const NativeEntry entries[] = {
        { "hex", hex, NULL },
        { "unhex", hex, "decode" },
#ifdef ATOM_WITH_TLS
        { "base64", base64, NULL },
        { "unbase64", base64, "decode" },
#endif
    };
    return module_functions(vm, module, entries, sizeof(entries) / sizeof(*entries));
}
