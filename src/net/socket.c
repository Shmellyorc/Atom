#include "net.h"

typedef struct
{
    uv_connect_t request;
    bool done;
    int code;
} Connection;

static void connected(uv_connect_t *request, int status)
{
    Connection *connection = request->data;
    connection->code = status;
    connection->done = true;
}

static void listener_ready(uv_stream_t *listener, int status)
{
    NetSocket *socket = listener->data;
    socket->accept_status = status;
    socket->ready = true;
}

AtomStatus net_connect(AtomVM *vm, const char *host, unsigned port, AtomValue options, AtomValue *out)
{
    NetOptions settings;
    AtomStatus status = net_settings(vm, options, &settings);
    if (status != ATOM_OK)
    {
        return status;
    }
    AtomValue secure;
    option(options, "tls", &secure);
    if (secure.type != ATOM_NULL && secure.type != ATOM_BOOL)
    {
        return atom_error(vm, "tls must be boolean");
    }
    bool tls = secure.type == ATOM_BOOL && secure.as.boolean;
#ifdef ATOM_WITH_TLS
    if (tls && settings.udp)
    {
        return atom_error(vm, "TLS requires a TCP connection");
    }
#else
    if (tls)
    {
        return atom_error(vm, "TLS support is disabled");
    }
#endif
    struct addrinfo *addresses = NULL;
    status = net_lookup(vm, host, port, settings.udp, false, settings.timeout, &addresses);
    if (status != ATOM_OK)
    {
        return status;
    }
    NetSocket *socket = NULL;
    int last = UV_EADDRNOTAVAIL;
    for (struct addrinfo *address = addresses; address; address = address->ai_next)
    {
        socket = net_socket_new(vm, vm->network, settings.udp);
        if (!socket)
        {
            status = vm->diagnostic.status ? vm->diagnostic.status : ATOM_NO_MEMORY;
            break;
        }
        if (settings.udp)
        {
            last = uv_udp_connect(&socket->handle.udp, address->ai_addr);
        }
        else
        {
            Connection request = { 0 };
            request.request.data = &request;
            last = uv_tcp_connect(&request.request, &socket->handle.tcp, address->ai_addr, connected);
            if (last == 0)
            {
                status = net_wait(vm, socket->loop, &request.done, uv_hrtime(), settings.timeout);
                if (status != ATOM_OK)
                {
                    net_close(socket);
                    while (!request.done || !socket->closed)
                    {
                        uv_run(&socket->loop->loop, UV_RUN_ONCE);
                    }
                    break;
                }
                last = request.code;
            }
        }
        if (last == 0)
        {
            break;
        }
        net_close(socket);
        while (!socket->closed)
        {
            uv_run(&socket->loop->loop, UV_RUN_ONCE);
        }
    }
    uv_freeaddrinfo(addresses);
    if (status != ATOM_OK)
    {
        return status;
    }
    if (last < 0)
    {
        return net_error(vm, "connect", last);
    }
    socket->timeout = settings.timeout;
    socket->connected = true;
    if (!socket->udp && settings.nodelay)
    {
        uv_tcp_nodelay(&socket->handle.tcp, 1);
    }
#ifdef ATOM_WITH_TLS
    if (tls)
    {
        status = tls_client(vm, socket, host, options);
        if (status != ATOM_OK)
        {
            net_close(socket);
            return status;
        }
    }
#endif
    if (settings.nonblocking)
    {
        socket->timeout = 0;
    }
    *out = value_object(ATOM_SOCKET, socket);
    return ATOM_OK;
}

AtomStatus net_listen(AtomVM *vm, const char *host, unsigned port, AtomValue options, AtomValue *out)
{
    NetOptions settings;
    AtomStatus status = net_settings(vm, options, &settings);
    if (status != ATOM_OK)
    {
        return status;
    }
    AtomValue certificate;
    bool tls = option(options, "certificate", &certificate);
#ifndef ATOM_WITH_TLS
    if (tls)
    {
        return atom_error(vm, "TLS support is disabled");
    }
#endif
    if (tls && settings.udp)
    {
        return atom_error(vm, "TLS listeners require TCP");
    }
    struct addrinfo *addresses = NULL;
    status = net_lookup(vm, host, port, settings.udp, true, settings.timeout, &addresses);
    if (status != ATOM_OK)
    {
        return status;
    }
    NetSocket *socket = NULL;
    int last = UV_EADDRNOTAVAIL;
    for (struct addrinfo *address = addresses; address; address = address->ai_next)
    {
        socket = net_socket_new(vm, vm->network, settings.udp);
        if (!socket)
        {
            status = vm->diagnostic.status ? vm->diagnostic.status : ATOM_NO_MEMORY;
            break;
        }
        if (settings.udp)
        {
            last = uv_udp_bind(&socket->handle.udp, address->ai_addr, 0);
        }
        else
        {
            last = uv_tcp_bind(&socket->handle.tcp, address->ai_addr, 0);
            if (last == 0)
            {
                last = uv_listen((uv_stream_t *)&socket->handle.tcp, (int)settings.backlog, listener_ready);
            }
        }
        if (last == 0)
        {
            break;
        }
        net_close(socket);
        while (!socket->closed)
        {
            uv_run(&socket->loop->loop, UV_RUN_ONCE);
        }
    }
    uv_freeaddrinfo(addresses);
    if (status != ATOM_OK)
    {
        return status;
    }
    if (last < 0)
    {
        return net_error(vm, "bind or listen", last);
    }
    socket->listening = !settings.udp;
    socket->timeout = settings.timeout;
#ifdef ATOM_WITH_TLS
    if (tls)
    {
        status = tls_server(vm, socket, options);
        if (status != ATOM_OK)
        {
            net_close(socket);
            return status;
        }
    }
#endif
    if (settings.nonblocking)
    {
        socket->timeout = 0;
    }
    *out = value_object(ATOM_SOCKET, socket);
    return ATOM_OK;
}

AtomStatus net_accept(AtomVM *vm, NetSocket *server, uint64_t timeout, AtomValue *out)
{
    if (!server->listening)
    {
        return atom_error(vm, "expected a listening TCP socket");
    }
    AtomStatus status = net_wait(vm, server->loop, &server->ready, uv_hrtime(), timeout);
    if (status != ATOM_OK)
    {
        return status;
    }
    int code = server->accept_status;
    server->ready = false;
    if (code < 0)
    {
        return net_error(vm, "accept", code);
    }
    NetSocket *socket = net_socket_new(vm, server->loop, false);
    if (!socket)
    {
        return vm->diagnostic.status ? vm->diagnostic.status : ATOM_NO_MEMORY;
    }
    code = uv_accept((uv_stream_t *)&server->handle.tcp, (uv_stream_t *)&socket->handle.tcp);
    if (code < 0)
    {
        net_close(socket);
        return net_error(vm, "accept", code);
    }
    socket->connected = true;
    socket->timeout = server->timeout;
#ifdef ATOM_WITH_TLS
    if (server->tls_server)
    {
        status = tls_accept(vm, socket, server);
        if (status != ATOM_OK)
        {
            net_close(socket);
            return status;
        }
    }
#endif
    *out = value_object(ATOM_SOCKET, socket);
    return ATOM_OK;
}

AtomStatus net_address(AtomVM *vm, const struct sockaddr *address, AtomValue *out)
{
    char host[INET6_ADDRSTRLEN];
    int code = uv_ip_name(address, host, sizeof(host));
    if (code < 0)
    {
        return net_error(vm, "format address", code);
    }
    uint16_t port = address->sa_family == AF_INET ? ((const struct sockaddr_in *)address)->sin_port
                                                  : ((const struct sockaddr_in6 *)address)->sin6_port;
    AtomValue host_value;
    AtomStatus status = table_new(ATOM_DICT, out);
    if (status == ATOM_OK)
    {
        status = atom_string(host, strlen(host), &host_value);
    }
    if (status == ATOM_OK)
    {
        status = module_value(vm, *out, "address", host_value);
    }
    if (status == ATOM_OK)
    {
        status = module_value(vm, *out, "port", atom_int(ntohs(port)));
    }
    return status;
}
