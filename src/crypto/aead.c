#include "crypto.h"
#include <openssl/crypto.h>
#include <openssl/err.h>
#include <openssl/evp.h>
#include <openssl/rand.h>

enum
{
    KEY_LENGTH = 32,
    NONCE_LENGTH = 12,
    TAG_LENGTH = 16
};

static bool update(EVP_CIPHER_CTX *cipher, const ByteSpan *input, unsigned char *out)
{
    size_t at = 0;
    while (at < input->length)
    {
        size_t pending = input->length - at;
        int count = pending > INT_MAX ? INT_MAX : (int)pending;
        int written;
        if (EVP_CipherUpdate(cipher, out ? out + at : NULL, &written, input->data + at, count) != 1 ||
            (out && written != count))
        {
            return false;
        }
        at += (size_t)count;
    }
    return true;
}

static AtomStatus run_cipher(AtomVM *vm,
                             bool encrypt,
                             const ByteSpan *key,
                             const ByteSpan *input,
                             const ByteSpan *aad,
                             unsigned char *nonce,
                             unsigned char *tag,
                             AtomValue *out)
{
    if (key->length != KEY_LENGTH)
    {
        return atom_error(vm, "AES-256-GCM requires a 32-byte key");
    }
    unsigned char *output = NULL;
    AtomStatus status = bytes_allocate(vm, input->length, out, &output);
    if (status != ATOM_OK)
    {
        return status;
    }
    ERR_clear_error();
    EVP_CIPHER_CTX *cipher = EVP_CIPHER_CTX_new();
    if (!cipher)
    {
        return openssl_failure(vm, "allocate cipher");
    }
    int written = 0;
    unsigned char tail[EVP_MAX_BLOCK_LENGTH] = { 0 };
    bool ok = EVP_CipherInit_ex2(cipher, EVP_aes_256_gcm(), key->data, nonce, encrypt, NULL) == 1 &&
              update(cipher, aad, NULL) && update(cipher, input, output);
    if (ok && !encrypt)
    {
        ok = EVP_CIPHER_CTX_ctrl(cipher, EVP_CTRL_AEAD_SET_TAG, TAG_LENGTH, tag) == 1;
    }
    if (ok)
    {
        ok = EVP_CipherFinal_ex(cipher, tail, &written) == 1 && written == 0;
    }
    if (ok && encrypt)
    {
        ok = EVP_CIPHER_CTX_ctrl(cipher, EVP_CTRL_AEAD_GET_TAG, TAG_LENGTH, tag) == 1;
    }
    EVP_CIPHER_CTX_free(cipher);
    OPENSSL_cleanse(tail, sizeof(tail));
    if (ok)
    {
        return ATOM_OK;
    }
    OPENSSL_cleanse(output, input->length);
    *out = atom_null();
    if (encrypt)
    {
        return openssl_failure(vm, "encrypt");
    }
    ERR_clear_error();
    return atom_error(vm, "ciphertext authentication failed");
}

AtomStatus crypto_encrypt(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    (void)ctx;
    if (argc < 2 || argc > 3)
    {
        return atom_error(vm, "crypto.encrypt expects a key, plaintext, and optional associated data");
    }
    ByteSpan key, input, aad = { 0 };
    AtomStatus status = bytes_read(vm, argv[0], &key);
    if (status == ATOM_OK)
    {
        status = bytes_read(vm, argv[1], &input);
    }
    if (status == ATOM_OK && argc == 3)
    {
        status = bytes_read(vm, argv[2], &aad);
    }
    if (status != ATOM_OK)
    {
        return status;
    }
    unsigned char nonce[NONCE_LENGTH], tag[TAG_LENGTH];
    ERR_clear_error();
    if (RAND_bytes_ex(NULL, nonce, sizeof(nonce), 256) != 1)
    {
        return openssl_failure(vm, "random nonce");
    }
    AtomValue data, iv, mac;
    status = run_cipher(vm, true, &key, &input, &aad, nonce, tag, &data);
    if (status == ATOM_OK)
    {
        status = bytes_copy(vm, nonce, sizeof(nonce), &iv);
    }
    if (status == ATOM_OK)
    {
        status = bytes_copy(vm, tag, sizeof(tag), &mac);
    }
    if (status == ATOM_OK)
    {
        status = table_new(ATOM_DICT, out);
    }
    if (status == ATOM_OK)
    {
        status = module_value(vm, *out, "nonce", iv);
    }
    if (status == ATOM_OK)
    {
        status = module_value(vm, *out, "data", data);
    }
    if (status == ATOM_OK)
    {
        status = module_value(vm, *out, "tag", mac);
    }
    return status;
}

AtomStatus crypto_decrypt(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    (void)ctx;
    AtomValue iv, data, mac;
    if (argc < 2 || argc > 3 || !option(argv[1], "nonce", &iv) || !option(argv[1], "data", &data) ||
        !option(argv[1], "tag", &mac))
    {
        return atom_error(vm, "crypto.decrypt expects a key, sealed data, and optional associated data");
    }
    ByteSpan key, input, aad = { 0 }, nonce_bytes, tag_bytes;
    AtomStatus status = bytes_read(vm, argv[0], &key);
    if (status == ATOM_OK)
    {
        status = bytes_read(vm, data, &input);
    }
    if (status == ATOM_OK)
    {
        status = bytes_read(vm, iv, &nonce_bytes);
    }
    if (status == ATOM_OK)
    {
        status = bytes_read(vm, mac, &tag_bytes);
    }
    if (status == ATOM_OK && argc == 3)
    {
        status = bytes_read(vm, argv[2], &aad);
    }
    if (status != ATOM_OK)
    {
        return status;
    }
    if (nonce_bytes.length != NONCE_LENGTH || tag_bytes.length != TAG_LENGTH)
    {
        return atom_error(vm, "invalid AES-GCM nonce or tag length");
    }
    unsigned char nonce[NONCE_LENGTH], tag[TAG_LENGTH];
    memcpy(nonce, nonce_bytes.data, sizeof(nonce));
    memcpy(tag, tag_bytes.data, sizeof(tag));
    return run_cipher(vm, false, &key, &input, &aad, nonce, tag, out);
}
