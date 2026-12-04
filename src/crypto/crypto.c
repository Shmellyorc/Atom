#include "crypto.h"
#include <openssl/crypto.h>
#include <openssl/err.h>
#include <openssl/evp.h>
#include <openssl/rand.h>

AtomStatus openssl_failure(AtomVM *vm, const char *operation)
{
    unsigned long number = ERR_get_error();
    char detail[256] = "OpenSSL operation failed";
    if (number)
    {
        ERR_error_string_n(number, detail, sizeof(detail));
    }
    ERR_clear_error();
    return vm_fail(vm, ATOM_RUNTIME_ERROR, NULL, (Location){ 0 }, "%s: %s", operation, detail);
}

static const char *digest(AtomValue value)
{
    const char *text;
    size_t length;
    if (!atom_string_bytes(value, &text, &length) || length != 6)
    {
        return NULL;
    }
    if (!memcmp(text, "sha256", 6))
    {
        return "SHA256";
    }
    if (!memcmp(text, "sha512", 6))
    {
        return "SHA512";
    }
    return NULL;
}

static AtomStatus hash(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    (void)ctx;
    const char *name = argc == 2 ? digest(argv[0]) : NULL;
    if (!name)
    {
        return atom_error(vm, "crypto.hash expects sha256 or sha512 and data");
    }
    ByteSpan input;
    AtomStatus status = bytes_read(vm, argv[1], &input);
    if (status != ATOM_OK)
    {
        return status;
    }
    unsigned char result[EVP_MAX_MD_SIZE];
    size_t length;
    ERR_clear_error();
    if (!EVP_Q_digest(NULL, name, NULL, input.data, input.length, result, &length))
    {
        return openssl_failure(vm, "hash");
    }
    return bytes_copy(vm, result, length, out);
}

static AtomStatus hmac(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    (void)ctx;
    const char *name = argc == 3 ? digest(argv[0]) : NULL;
    if (!name)
    {
        return atom_error(vm, "crypto.hmac expects sha256 or sha512, a key, and data");
    }
    ByteSpan key, input;
    AtomStatus status = bytes_read(vm, argv[1], &key);
    if (status == ATOM_OK)
    {
        status = bytes_read(vm, argv[2], &input);
    }
    if (status != ATOM_OK)
    {
        return status;
    }
    unsigned char result[EVP_MAX_MD_SIZE];
    size_t length;
    ERR_clear_error();
    if (!EVP_Q_mac(NULL,
                   "HMAC",
                   NULL,
                   name,
                   NULL,
                   key.data,
                   key.length,
                   input.data,
                   input.length,
                   result,
                   sizeof(result),
                   &length))
    {
        return openssl_failure(vm, "HMAC");
    }
    status = bytes_copy(vm, result, length, out);
    OPENSSL_cleanse(result, sizeof(result));
    return status;
}

static AtomStatus random_bytes(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    (void)ctx;
    if (argc != 1 || argv[0].type != ATOM_INT || argv[0].as.integer < 0 ||
        (uint64_t)argv[0].as.integer > SIZE_MAX)
    {
        return atom_error(vm, "crypto.random expects a nonnegative byte count");
    }
    size_t count = (size_t)argv[0].as.integer;
    unsigned char *bytes = NULL;
    AtomStatus status = bytes_allocate(vm, count, out, &bytes);
    if (status != ATOM_OK)
    {
        return status;
    }
    ERR_clear_error();
    return RAND_bytes_ex(NULL, bytes, count, 256) == 1 ? ATOM_OK : openssl_failure(vm, "random bytes");
}

static AtomStatus verify(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    (void)ctx;
    if (argc != 2)
    {
        return atom_error(vm, "crypto.verify expects two byte sequences");
    }
    ByteSpan first, second;
    AtomStatus status = bytes_read(vm, argv[0], &first);
    if (status == ATOM_OK)
    {
        status = bytes_read(vm, argv[1], &second);
    }
    if (status != ATOM_OK)
    {
        return status;
    }
    *out =
        atom_bool(first.length == second.length && CRYPTO_memcmp(first.data, second.data, first.length) == 0);
    return ATOM_OK;
}

static AtomStatus derive(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    (void)ctx;
    if (argc < 2 || argc > 4 ||
        (argc >= 3 &&
         (argv[2].type != ATOM_INT || argv[2].as.integer < 1000 || argv[2].as.integer > INT_MAX)) ||
        (argc == 4 && (argv[3].type != ATOM_INT || argv[3].as.integer < 14 || argv[3].as.integer > INT_MAX)))
    {
        return atom_error(vm,
                          "crypto.derive expects password, salt, optional iterations, and optional key length");
    }
    ByteSpan password, salt;
    AtomStatus status = bytes_read(vm, argv[0], &password);
    if (status == ATOM_OK)
    {
        status = bytes_read(vm, argv[1], &salt);
    }
    if (status != ATOM_OK)
    {
        return status;
    }
    if (password.length > INT_MAX || salt.length < 16 || salt.length > INT_MAX)
    {
        return atom_error(vm, "PBKDF2 requires a salt of at least 16 bytes and bounded inputs");
    }
    int iterations = argc >= 3 ? (int)argv[2].as.integer : 600000;
    int length = argc == 4 ? (int)argv[3].as.integer : 32;
    unsigned char *result = NULL;
    status = bytes_allocate(vm, (size_t)length, out, &result);
    if (status != ATOM_OK)
    {
        return status;
    }
    ERR_clear_error();
    if (PKCS5_PBKDF2_HMAC((const char *)password.data,
                          (int)password.length,
                          salt.data,
                          (int)salt.length,
                          iterations,
                          EVP_sha256(),
                          length,
                          result) == 1)
    {
        return ATOM_OK;
    }
    OPENSSL_cleanse(result, (size_t)length);
    return openssl_failure(vm, "PBKDF2");
}

AtomStatus crypto_module(AtomVM *vm)
{
    static const NativeEntry entries[] = {
        { "hash", hash, NULL },
        { "hmac", hmac, NULL },
        { "random", random_bytes, NULL },
        { "encrypt", crypto_encrypt, NULL },
        { "decrypt", crypto_decrypt, NULL },
        { "verify", verify, NULL },
        { "derive", derive, NULL },
    };
    AtomValue module;
    AtomStatus status = table_new(ATOM_DICT, &module);
    if (status == ATOM_OK)
    {
        status = module_functions(vm, module, entries, sizeof(entries) / sizeof(*entries));
    }
    return status == ATOM_OK ? atom_register_module(vm, "crypto", module) : status;
}
