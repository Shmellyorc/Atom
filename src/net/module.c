#include "net.h"
#include "task/worker.h"
#include "packed/packed.h"

static AtomStatus endpoint(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    char operation = *(const char *)ctx;
    if (argc < 2 || argc > 3)
    {
        return atom_error(vm, "expected host, port, and optional socket options");
    }
    const char *host = NULL;
    unsigned port = 0;
    AtomStatus status = net_host(vm, argv[0], &host);
    if (status == ATOM_OK)
    {
        status = net_port(vm, argv[1], &port);
    }
    if (status != ATOM_OK)
    {
        return status;
    }
    AtomValue options = argc == 3 ? argv[2] : atom_null();
    if (operation == 'b')
    {
        NetOptions parsed;
        status = net_settings(vm, options, &parsed);
        if (status != ATOM_OK)
        {
            return status;
        }
        AtomValue selected;
        status = table_new(ATOM_DICT, &selected);
        if (status != ATOM_OK)
        {
            return status;
        }
        if (value_table(options))
        {
            size_t index = 0;
            AtomValue key, item;
            while (status == ATOM_OK && table_next(options, &index, &key, &item))
            {
                status = table_store(vm, selected, key, item);
            }
        }
        if (status == ATOM_OK)
        {
            status = module_text(vm, selected, "protocol", "udp");
        }
        if (status != ATOM_OK)
        {
            return status;
        }
        options = selected;
    }
    return operation == 'c' ? net_connect(vm, host, port, options, out)
                            : net_listen(vm, host, port, options, out);
}

static AtomStatus accept_connection(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    (void)ctx;
    if (argc < 1 || argc > 2)
    {
        return atom_error(vm, "net.accept expects a listener and optional timeout");
    }
    NetSocket *socket = net_socket(vm, argv[0]);
    if (!socket)
    {
        return ATOM_RUNTIME_ERROR;
    }
    uint64_t timeout = socket->timeout;
    AtomStatus status = argc == 2 ? task_duration(vm, argv[1], &timeout) : ATOM_OK;
    return status == ATOM_OK ? net_accept(vm, socket, timeout, out) : status;
}

static AtomStatus close_socket(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    (void)ctx;
    if (argc != 1)
    {
        return atom_error(vm, "net.close expects one socket");
    }
    NetSocket *socket = net_socket(vm, argv[0]);
    if (!socket)
    {
        return ATOM_RUNTIME_ERROR;
    }
    net_close(socket);
    while (!socket->closed)
    {
        uv_run(&socket->loop->loop, UV_RUN_ONCE);
    }
    *out = atom_null();
    return ATOM_OK;
}

typedef struct
{
    uv_shutdown_t request;
    bool done;
    int code;
} Shutdown;

static void shutdown_complete(uv_shutdown_t *request, int status)
{
    Shutdown *state = request->data;
    state->done = true;
    state->code = status;
}

static AtomStatus shutdown_socket(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    (void)ctx;
    if (argc != 1)
    {
        return atom_error(vm, "net.shutdown expects one connected TCP socket");
    }
    NetSocket *socket = net_socket(vm, argv[0]);
    if (!socket || !socket->connected || socket->udp)
    {
        return atom_error(vm, "net.shutdown expects one connected TCP socket");
    }
#ifdef ATOM_WITH_TLS
    if (socket->tls)
    {
        AtomStatus status = tls_shutdown(vm, socket);
        if (status != ATOM_OK)
        {
            return status;
        }
    }
#endif
    Shutdown state = { 0 };
    state.request.data = &state;
    int code = uv_shutdown(&state.request, (uv_stream_t *)&socket->handle.tcp, shutdown_complete);
    if (code < 0)
    {
        return net_error(vm, "shutdown", code);
    }
    AtomStatus status = net_wait(vm, socket->loop, &state.done, uv_hrtime(), socket->timeout);
    if (status != ATOM_OK)
    {
        net_close(socket);
        while (!state.done || !socket->closed)
        {
            uv_run(&socket->loop->loop, UV_RUN_ONCE);
        }
        return status;
    }
    *out = atom_null();
    return state.code < 0 ? net_error(vm, "shutdown", state.code) : ATOM_OK;
}

static AtomStatus resolve(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    (void)ctx;
    if (argc < 1 || argc > 2)
    {
        return atom_error(vm, "net.resolve expects a name and optional port");
    }
    const char *host = NULL;
    unsigned port = 0;
    AtomStatus status = net_host(vm, argv[0], &host);
    if (status == ATOM_OK && argc == 2)
    {
        status = net_port(vm, argv[1], &port);
    }
    if (status != ATOM_OK)
    {
        return status;
    }
    struct addrinfo *addresses = NULL;
    status = net_lookup(vm, host, port, false, false, UINT64_MAX, &addresses);
    if (status != ATOM_OK)
    {
        return status;
    }
    status = table_new(ATOM_ARRAY, out);
    for (struct addrinfo *it = addresses; status == ATOM_OK && it; it = it->ai_next)
    {
        AtomValue address;
        status = net_address(vm, it->ai_addr, &address);
        if (status == ATOM_OK)
        {
            status = table_append(vm, *out, address);
        }
    }
    uv_freeaddrinfo(addresses);
    return status;
}

static AtomStatus address(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    if (argc != 1)
    {
        return atom_error(vm, "expected one socket");
    }
    NetSocket *socket = net_socket(vm, argv[0]);
    if (!socket)
    {
        return ATOM_RUNTIME_ERROR;
    }
    struct sockaddr_storage address;
    int size = sizeof(address);
    struct sockaddr *raw = (struct sockaddr *)&address;
    int code;
    if (socket->udp)
    {
        code = ctx ? uv_udp_getpeername(&socket->handle.udp, raw, &size)
                   : uv_udp_getsockname(&socket->handle.udp, raw, &size);
    }
    else
    {
        code = ctx ? uv_tcp_getpeername(&socket->handle.tcp, raw, &size)
                   : uv_tcp_getsockname(&socket->handle.tcp, raw, &size);
    }
    return code < 0 ? net_error(vm, "socket address", code) : net_address(vm, raw, out);
}

static AtomStatus send_to(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    (void)ctx;
    if (argc != 4)
    {
        return atom_error(vm, "net.send expects UDP socket, address, port, and data");
    }
    NetSocket *socket = net_socket(vm, argv[0]);
    if (!socket || !socket->udp || socket->connected)
    {
        return atom_error(vm, "net.send expects an unconnected UDP socket");
    }
    const char *host = NULL;
    unsigned port = 0;
    ByteSpan bytes;
    AtomStatus status = net_host(vm, argv[1], &host);
    if (status == ATOM_OK)
    {
        status = net_port(vm, argv[2], &port);
    }
    if (status == ATOM_OK)
    {
        status = bytes_read(vm, argv[3], &bytes);
    }
    if (status != ATOM_OK)
    {
        return status;
    }
    struct addrinfo *addresses = NULL;
    status = net_lookup(vm, host, port, true, false, socket->timeout, &addresses);
    if (status != ATOM_OK)
    {
        return status;
    }
    struct sockaddr_storage local;
    int size = sizeof(local);
    int code = uv_udp_getsockname(&socket->handle.udp, (struct sockaddr *)&local, &size);
    struct addrinfo *it = addresses;
    while (code == 0 && it && it->ai_addr->sa_family != ((struct sockaddr *)&local)->sa_family)
    {
        it = it->ai_next;
    }
    if (it)
    {
        status = net_raw_write(vm, socket, bytes.data, bytes.length, it->ai_addr, socket->timeout);
    }
    else
    {
        status = atom_error(vm, "no compatible UDP destination");
    }
    uv_freeaddrinfo(addresses);
    if (status == ATOM_OK)
    {
        *out = atom_uint(bytes.length);
    }
    return status;
}

static AtomStatus poll_socket(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    (void)ctx;
    if (argc < 1 || argc > 2)
    {
        return atom_error(vm, "net.poll expects a socket and optional timeout");
    }
    NetSocket *socket = net_socket(vm, argv[0]);
    if (!socket)
    {
        return ATOM_RUNTIME_ERROR;
    }
    uint64_t timeout = 0;
    AtomStatus status = argc == 2 ? task_duration(vm, argv[1], &timeout) : ATOM_OK;
    if (status != ATOM_OK)
    {
        return status;
    }
    if (socket->cached.type == ATOM_PACKED || socket->eof)
    {
        *out = atom_bool(true);
        return ATOM_OK;
    }
    socket->loop->wait_code = 0;
    if (socket->listening)
    {
        status = net_wait(vm, socket->loop, &socket->ready, uv_hrtime(), timeout);
    }
    else
    {
        AtomValue data;
        status = net_read_bytes(vm, socket, socket->udp ? 65536 : 8192, timeout, &data);
        if (status == ATOM_OK)
        {
            if (socket->udp)
            {
                socket->cached_peer = data;
                option(data, "data", &socket->cached);
            }
            else
            {
                socket->cached = data;
            }
        }
    }
    if (status == ATOM_RUNTIME_ERROR &&
        (socket->loop->wait_code == UV_EAGAIN || socket->loop->wait_code == UV_ETIMEDOUT))
    {
        vm_clear(vm);
        *out = atom_bool(false);
        return ATOM_OK;
    }
    if (status == ATOM_OK)
    {
        *out = atom_bool(true);
    }
    return status;
}

AtomStatus net_module(AtomVM *vm)
{
    static const NativeEntry entries[] = {
        { "connect", endpoint, "c" },    { "listen", endpoint, "l" },
        { "bind", endpoint, "b" },       { "accept", accept_connection, NULL },
        { "close", close_socket, NULL }, { "resolve", resolve, NULL },
        { "poll", poll_socket, NULL },   { "shutdown", shutdown_socket, NULL },
        { "local", address, NULL },      { "peer", address, "peer" },
        { "send", send_to, NULL },
    };
    AtomValue module;
    AtomStatus status = table_new(ATOM_DICT, &module);
    if (status == ATOM_OK)
    {
        status = module_functions(vm, module, entries, sizeof(entries) / sizeof(*entries));
    }
    return status == ATOM_OK ? atom_register_module(vm, "net", module) : status;
}
