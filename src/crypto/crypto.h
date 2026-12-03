#ifndef ATOM_CRYPTO_H
#define ATOM_CRYPTO_H

#include "stdlib/bytes.h"

AtomStatus crypto_encrypt(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out);
AtomStatus crypto_decrypt(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out);
AtomStatus openssl_failure(AtomVM *vm, const char *operation);

#endif
