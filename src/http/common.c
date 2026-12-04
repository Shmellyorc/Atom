#include "http.h"

static unsigned char lowercase(unsigned char c)
{
    return c >= 'A' && c <= 'Z' ? (unsigned char)(c + 'a' - 'A') : c;
}

bool http_token(const unsigned char *bytes, size_t length)
{
    if (!length)
    {
        return false;
    }
    for (size_t i = 0; i < length; ++i)
    {
        unsigned char c = bytes[i];
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
            (c && strchr("!#$%&'*+-.^_\x60|~", c)))
        {
            continue;
        }
        return false;
    }
    return true;
}

bool http_field(const unsigned char *bytes, size_t length)
{
    for (size_t i = 0; i < length; ++i)
    {
        if ((bytes[i] < 32 && bytes[i] != '\t') || bytes[i] == 127)
        {
            return false;
        }
    }
    return true;
}

bool http_name_is(ByteSpan span, const char *name)
{
    if (span.length != strlen(name))
    {
        return false;
    }
    for (size_t i = 0; i < span.length; ++i)
    {
        if (lowercase(span.data[i]) != (unsigned char)name[i])
        {
            return false;
        }
    }
    return true;
}

AtomStatus http_payload(AtomVM *vm, const char *data, size_t length, bool binary, AtomValue *out)
{
    if (!binary && utf8_count(data, length, NULL))
    {
        return atom_string(data, length, out);
    }
    return bytes_copy(vm, data, length, out);
}

AtomStatus http_header(
    AtomVM *vm, AtomValue headers, const char *name, size_t name_length, const char *value, size_t value_length)
{
    if (!http_token((const unsigned char *)name, name_length))
    {
        return atom_error(vm, "invalid HTTP field name");
    }
    if (!http_field((const unsigned char *)value, value_length))
    {
        return atom_error(vm, "invalid HTTP field value");
    }
    char stack[128];
    char *lower = name_length <= sizeof(stack) ? stack : mem_atomic(name_length);
    if (!lower)
    {
        return ATOM_NO_MEMORY;
    }
    for (size_t i = 0; i < name_length; ++i)
    {
        lower[i] = (char)lowercase((unsigned char)name[i]);
    }
    AtomValue key, item, previous;
    AtomStatus status = atom_string(lower, name_length, &key);
    if (status == ATOM_OK)
    {
        status = http_payload(vm, value, value_length, false, &item);
    }
    if (status != ATOM_OK)
    {
        return status;
    }
    if (!table_lookup(headers, key, &previous))
    {
        return table_store(vm, headers, key, item);
    }
    if (previous.type == ATOM_ARRAY)
    {
        return table_append(vm, previous, item);
    }
    AtomValue list;
    status = table_new(ATOM_ARRAY, &list);
    if (status == ATOM_OK)
    {
        status = table_append(vm, list, previous);
    }
    if (status == ATOM_OK)
    {
        status = table_append(vm, list, item);
    }
    return status == ATOM_OK ? table_store(vm, headers, key, list) : status;
}

static AtomStatus listen_http(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    (void)ctx;
    if (argc < 2 || argc > 3)
    {
        return atom_error(vm, "http.listen expects host, port, and optional socket settings");
    }
    const char *host = NULL;
    unsigned port = 0;
    AtomStatus status = net_host(vm, argv[0], &host);
    if (status == ATOM_OK)
    {
        status = net_port(vm, argv[1], &port);
    }
    NetOptions settings;
    AtomValue options = argc == 3 ? argv[2] : atom_null();
    if (status == ATOM_OK)
    {
        status = net_settings(vm, options, &settings);
    }
    if (status != ATOM_OK)
    {
        return status;
    }
    if (settings.udp)
    {
        return atom_error(vm, "HTTP listener requires TCP");
    }
    return net_listen(vm, host, port, options, out);
}

AtomStatus http_module(AtomVM *vm)
{
    static const NativeEntry entries[] = {
        { "request", http_request, NULL },
        { "listen", listen_http, NULL },
        { "serve", http_serve, NULL },
    };
    AtomValue module;
    AtomStatus status = table_new(ATOM_DICT, &module);
    if (status == ATOM_OK)
    {
        status = module_functions(vm, module, entries, sizeof(entries) / sizeof(*entries));
    }
    return status == ATOM_OK ? atom_register_module(vm, "http", module) : status;
}
