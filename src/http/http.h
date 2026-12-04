#ifndef ATOM_HTTP_H
#define ATOM_HTTP_H

#include "net/net.h"

bool http_token(const unsigned char *bytes, size_t length);
bool http_field(const unsigned char *bytes, size_t length);
bool http_name_is(ByteSpan span, const char *name);
AtomStatus http_header(AtomVM *vm,
                       AtomValue headers,
                       const char *name,
                       size_t name_length,
                       const char *value,
                       size_t value_length);
AtomStatus http_payload(AtomVM *vm, const char *data, size_t length, bool binary, AtomValue *out);
AtomStatus http_request(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out);
AtomStatus http_serve(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out);

#endif
