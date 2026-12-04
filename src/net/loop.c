#include "net.h"
#include "task/worker.h"
#include <stdio.h>

AtomStatus net_error(AtomVM *vm, const char *operation, int code)
{
    return vm_fail(vm, ATOM_RUNTIME_ERROR, NULL, (Location){ 0 }, "%s: %s", operation, uv_strerror(code));
}

static NetLoop *initialize(AtomVM *vm)
{
    NetLoop *state = mem_alloc(sizeof(*state));
    if (!state)
    {
        return NULL;
    }
    int error = uv_loop_init(&state->loop);
    if (error == 0)
    {
        error = uv_timer_init(&state->loop, &state->timer);
        if (error < 0)
        {
            uv_loop_close(&state->loop);
        }
    }
    if (error < 0)
    {
        net_error(vm, "network event loop", error);
        return NULL;
    }
    vm->dispose_network = net_dispose;
    vm->read_socket = net_core_read;
    vm->write_socket = net_core_write;
    return state;
}

static void wake(uv_timer_t *timer)
{
    (void)timer;
}

AtomStatus net_wait(AtomVM *vm, NetLoop *loop, const bool *done, uint64_t start, uint64_t timeout)
{
    loop->wait_code = 0;
    if (*done)
    {
        return ATOM_OK;
    }
    if (!timeout)
    {
        uv_run(&loop->loop, UV_RUN_NOWAIT);
        if (*done)
        {
            return ATOM_OK;
        }
        loop->wait_code = UV_EAGAIN;
        return net_error(vm, "socket operation", UV_EAGAIN);
    }
    int error = uv_timer_start(&loop->timer, wake, 1, 10);
    if (error < 0)
    {
        return net_error(vm, "network timer", error);
    }
    AtomStatus status = ATOM_OK;
    while (!*done)
    {
        if (atomic_load_explicit(&vm->interrupted, memory_order_relaxed))
        {
            status = ATOM_INTERRUPTED;
            break;
        }
        if (timeout != UINT64_MAX && uv_hrtime() - start >= timeout)
        {
            loop->wait_code = UV_ETIMEDOUT;
            status = net_error(vm, "socket operation", UV_ETIMEDOUT);
            break;
        }
        uv_run(&loop->loop, UV_RUN_ONCE);
    }
    uv_timer_stop(&loop->timer);
    return status;
}

NetSocket *net_socket(AtomVM *vm, AtomValue value)
{
    if (vm->config.allow_network && value.type == ATOM_SOCKET)
    {
        NetSocket *socket = (NetSocket *)value.as.object;
        if (socket->loop == vm->network && !socket->closing)
        {
            return socket;
        }
    }
    atom_error(vm, "expected an open socket owned by the VM");
    return NULL;
}

NetSocket *net_socket_new(AtomVM *vm, NetLoop *loop, bool udp)
{
    NetSocket *socket = mem_alloc(sizeof(*socket));
    if (!socket)
    {
        return NULL;
    }
    int result =
        udp ? uv_udp_init(&loop->loop, &socket->handle.udp) : uv_tcp_init(&loop->loop, &socket->handle.tcp);
    if (result < 0)
    {
        net_error(vm, "socket initialization", result);
        return NULL;
    }
    socket->udp = udp;
    socket->timeout = UINT64_MAX;
    socket->loop = loop;
    socket->next = loop->sockets;
    loop->sockets = socket;
    if (udp)
    {
        socket->handle.udp.data = socket;
    }
    else
    {
        socket->handle.tcp.data = socket;
    }
    return socket;
}

static void closed(uv_handle_t *handle)
{
    NetSocket *socket = handle->data;
    NetSocket **link = &socket->loop->sockets;
    while (*link != socket)
    {
        link = &(*link)->next;
    }
    *link = socket->next;
    socket->next = NULL;
    socket->closed = true;
}

void net_close(NetSocket *socket)
{
    if (socket->closing)
    {
        return;
    }
    socket->closing = true;
#ifdef ATOM_WITH_TLS
    tls_close(socket);
#endif
    uv_close((uv_handle_t *)&socket->handle, closed);
}

void net_dispose(AtomVM *vm)
{
    NetLoop *loop = vm->network;
    if (!loop)
    {
        return;
    }
    for (NetSocket *socket = loop->sockets; socket; socket = socket->next)
    {
        net_close(socket);
    }
    uv_close((uv_handle_t *)&loop->timer, NULL);
    uv_run(&loop->loop, UV_RUN_DEFAULT);
    uv_loop_close(&loop->loop);
    vm->network = NULL;
}

typedef struct
{
    uv_getaddrinfo_t request;
    struct addrinfo *addresses;
    bool done;
    int code;
} Lookup;

static void resolved(uv_getaddrinfo_t *request, int status, struct addrinfo *addresses)
{
    Lookup *lookup = request->data;
    lookup->addresses = addresses;
    lookup->code = status;
    lookup->done = true;
}

AtomStatus net_lookup(AtomVM *vm,
                      const char *host,
                      unsigned port,
                      bool udp,
                      bool passive,
                      uint64_t timeout,
                      struct addrinfo **out)
{
    if (!vm->config.allow_network)
    {
        return atom_error(vm, "network access is disabled by the host");
    }
    if (!vm->network)
    {
        vm->network = initialize(vm);
    }
    if (!vm->network)
    {
        return vm->diagnostic.status ? vm->diagnostic.status : ATOM_NO_MEMORY;
    }
    char service[6];
    snprintf(service, sizeof(service), "%u", port);
    struct addrinfo hints = { .ai_family = AF_UNSPEC,
                              .ai_socktype = udp ? SOCK_DGRAM : SOCK_STREAM,
                              .ai_flags = AI_NUMERICSERV | (passive ? AI_PASSIVE : 0) };
    if (!timeout)
    {
        hints.ai_flags |= AI_NUMERICHOST;
    }
    Lookup lookup = { 0 };
    lookup.request.data = &lookup;
    NetLoop *loop = vm->network;
    if (!timeout)
    {
        int immediate = uv_getaddrinfo(&loop->loop, &lookup.request, NULL, host, service, &hints);
        if (immediate < 0)
        {
            return net_error(vm, "resolve numeric address", immediate);
        }
        *out = lookup.request.addrinfo;
        return ATOM_OK;
    }
    int code = uv_getaddrinfo(&loop->loop, &lookup.request, resolved, host, service, &hints);
    if (code < 0)
    {
        return net_error(vm, "resolve address", code);
    }
    AtomStatus status = net_wait(vm, loop, &lookup.done, uv_hrtime(), timeout);
    if (status != ATOM_OK)
    {
        uv_cancel((uv_req_t *)&lookup.request);
        while (!lookup.done)
        {
            uv_run(&loop->loop, UV_RUN_ONCE);
        }
        if (lookup.addresses)
        {
            uv_freeaddrinfo(lookup.addresses);
        }
        return status;
    }
    if (lookup.code < 0)
    {
        if (lookup.addresses)
        {
            uv_freeaddrinfo(lookup.addresses);
        }
        return net_error(vm, "resolve address", lookup.code);
    }
    *out = lookup.addresses;
    return ATOM_OK;
}

AtomStatus net_settings(AtomVM *vm, AtomValue value, NetOptions *out)
{
    *out = (NetOptions){ .timeout = UINT64_MAX, .backlog = 128, .nodelay = true };
    if (value.type == ATOM_NULL)
    {
        return ATOM_OK;
    }
    if (value.type != ATOM_DICT && value.type != ATOM_TABLE)
    {
        return atom_error(vm, "network options must be a dictionary");
    }
    AtomValue item;
    if (option(value, "timeout", &item))
    {
        AtomStatus status = task_duration(vm, item, &out->timeout);
        if (status != ATOM_OK)
        {
            return status;
        }
    }
    if (option(value, "backlog", &item))
    {
        if (item.type != ATOM_INT || item.as.integer < 1 || item.as.integer > INT_MAX)
        {
            return atom_error(vm, "invalid listener backlog");
        }
        out->backlog = (unsigned)item.as.integer;
    }
    if (option(value, "protocol", &item))
    {
        const char *text;
        size_t size;
        if (!atom_string_bytes(item, &text, &size) || size != 3 ||
            (memcmp(text, "tcp", 3) && memcmp(text, "udp", 3)))
        {
            return atom_error(vm, "network protocol must be tcp or udp");
        }
        out->udp = !memcmp(text, "udp", 3);
    }
    if (option(value, "nonblocking", &item))
    {
        if (item.type != ATOM_BOOL)
        {
            return atom_error(vm, "nonblocking must be boolean");
        }
        out->nonblocking = item.as.boolean;
    }
    if (option(value, "nodelay", &item))
    {
        if (item.type != ATOM_BOOL)
        {
            return atom_error(vm, "nodelay must be boolean");
        }
        out->nodelay = item.as.boolean;
    }
    return ATOM_OK;
}

AtomStatus net_host(AtomVM *vm, AtomValue host, const char **out)
{
    size_t size;
    if (!atom_string_bytes(host, out, &size) || !size || memchr(*out, 0, size))
    {
        return atom_error(vm, "expected an address or hostname");
    }
    return ATOM_OK;
}

AtomStatus net_port(AtomVM *vm, AtomValue port, unsigned *out)
{
    if (port.type != ATOM_INT || port.as.integer < 0 || port.as.integer > 65535)
    {
        return atom_error(vm, "port must be between 0 and 65535");
    }
    *out = (unsigned)port.as.integer;
    return ATOM_OK;
}
