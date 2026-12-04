#include "net.h"
#include "packed/packed.h"

typedef struct
{
    unsigned char *bytes;
    size_t capacity, received;
    struct sockaddr_storage *peer;
    bool done, datagram;
    int code;
} Read;

static void allocate(uv_handle_t *handle, size_t suggested, uv_buf_t *out)
{
    (void)suggested;
    NetSocket *socket = handle->data;
    Read *read = socket->reading;
    *out = uv_buf_init((char *)read->bytes, (unsigned)read->capacity);
}

static void stream_read(uv_stream_t *stream, ssize_t count, const uv_buf_t *buffer)
{
    (void)buffer;
    NetSocket *socket = stream->data;
    Read *read = socket->reading;
    if (count == 0)
    {
        return;
    }
    read->done = true;
    if (count == UV_EOF)
    {
        socket->eof = true;
    }
    else if (count < 0)
    {
        read->code = (int)count;
    }
    else
    {
        read->received = (size_t)count;
    }
    uv_read_stop(stream);
}

static void datagram_read(
    uv_udp_t *handle, ssize_t count, const uv_buf_t *buffer, const struct sockaddr *address, unsigned flags)
{
    (void)buffer;
    NetSocket *socket = handle->data;
    Read *read = socket->reading;
    if (!address && count == 0)
    {
        return;
    }
    read->done = true;
    if (count < 0)
    {
        read->code = (int)count;
    }
    else if (flags & UV_UDP_PARTIAL)
    {
        read->code = UV_EMSGSIZE;
    }
    else if (address)
    {
        read->received = (size_t)count;
        read->datagram = true;
        if (read->peer)
        {
            memcpy(read->peer,
                   address,
                   address->sa_family == AF_INET ? sizeof(struct sockaddr_in) : sizeof(struct sockaddr_in6));
        }
    }
    uv_udp_recv_stop(handle);
}

AtomStatus net_raw_read(AtomVM *vm,
                        NetSocket *socket,
                        unsigned char *data,
                        size_t length,
                        uint64_t timeout,
                        size_t *received,
                        struct sockaddr_storage *peer,
                        bool *datagram)
{
    *received = 0;
    if (datagram)
    {
        *datagram = false;
    }
    if (!length || socket->eof)
    {
        return ATOM_OK;
    }
    if (socket->listening)
    {
        return atom_error(vm, "cannot read from a TCP listener");
    }
    Read read = { .bytes = data, .capacity = length > INT_MAX ? INT_MAX : length, .peer = peer };
    socket->reading = &read;
    int code = socket->udp ? uv_udp_recv_start(&socket->handle.udp, allocate, datagram_read)
                           : uv_read_start((uv_stream_t *)&socket->handle.tcp, allocate, stream_read);
    AtomStatus status = code < 0 ? net_error(vm, "start socket read", code)
                                 : net_wait(vm, socket->loop, &read.done, uv_hrtime(), timeout);
    if (socket->udp)
    {
        uv_udp_recv_stop(&socket->handle.udp);
    }
    else
    {
        uv_read_stop((uv_stream_t *)&socket->handle.tcp);
    }
    socket->reading = NULL;
    *received = read.received;
    if (datagram)
    {
        *datagram = read.datagram;
    }
    return status == ATOM_OK && read.code < 0 ? net_error(vm, "socket read", read.code) : status;
}

typedef struct
{
    union
    {
        uv_write_t tcp;
        uv_udp_send_t udp;
    } request;
    bool done;
    int code;
} Write;

static void sent(uv_udp_send_t *request, int status)
{
    Write *write = request->data;
    write->code = status;
    write->done = true;
}

static void written(uv_write_t *request, int status)
{
    Write *write = request->data;
    write->code = status;
    write->done = true;
}

AtomStatus net_raw_write(AtomVM *vm,
                         NetSocket *socket,
                         const unsigned char *data,
                         size_t length,
                         const struct sockaddr *peer,
                         uint64_t timeout)
{
    if (socket->listening)
    {
        return atom_error(vm, "cannot write to a TCP listener");
    }
    if (socket->udp && !socket->connected && !peer)
    {
        return atom_error(vm, "UDP send requires a destination");
    }
    if (socket->udp && length > 65507)
    {
        return atom_error(vm, "UDP datagram is too large");
    }
    uint64_t start = uv_hrtime();
    size_t at = 0;
    do
    {
        size_t pending = length - at;
        unsigned chunk = pending > INT_MAX ? INT_MAX : (unsigned)pending;
        uv_buf_t buffer = uv_buf_init((char *)data + at, chunk);
        if (!timeout)
        {
            int sent = socket->udp ? uv_udp_try_send(&socket->handle.udp, &buffer, 1, peer)
                                   : uv_try_write((uv_stream_t *)&socket->handle.tcp, &buffer, 1);
            if (sent < 0)
            {
                return net_error(vm, "socket write", sent);
            }
            if ((unsigned)sent != chunk)
            {
                return vm_fail(vm,
                               ATOM_RUNTIME_ERROR,
                               NULL,
                               (Location){ 0 },
                               "socket write would block after %zu bytes",
                               at + (unsigned)sent);
            }
        }
        else
        {
            Write write = { 0 };
            write.request.tcp.data = &write;
            int code =
                socket->udp
                    ? uv_udp_send(&write.request.udp, &socket->handle.udp, &buffer, 1, peer, sent)
                    : uv_write(&write.request.tcp, (uv_stream_t *)&socket->handle.tcp, &buffer, 1, written);
            if (code < 0)
            {
                return net_error(vm, "socket write", code);
            }
            AtomStatus status = net_wait(vm, socket->loop, &write.done, start, timeout);
            if (status != ATOM_OK)
            {
                net_close(socket);
                while (!write.done || !socket->closed)
                {
                    uv_run(&socket->loop->loop, UV_RUN_ONCE);
                }
                return status;
            }
            if (write.code < 0)
            {
                return net_error(vm, "socket write", write.code);
            }
        }
        at += chunk;
    } while (at < length);
    return ATOM_OK;
}

AtomStatus net_read_bytes(AtomVM *vm, NetSocket *socket, size_t count, uint64_t timeout, AtomValue *out)
{
    unsigned char *data = NULL;
    AtomStatus status = bytes_allocate(vm, count, out, &data);
    if (status != ATOM_OK)
    {
        return status;
    }
    size_t size = 0;
    struct sockaddr_storage peer;
    bool datagram = false;
    if (socket->cached.type == ATOM_PACKED)
    {
        ByteSpan cached;
        status = bytes_read(vm, socket->cached, &cached);
        if (status != ATOM_OK)
        {
            return status;
        }
        size = cached.length - socket->offset;
        if (socket->udp && count < size)
        {
            return atom_error(vm, "UDP receive buffer is too small");
        }
        if (size > count)
        {
            size = count;
        }
        memcpy(data, cached.data + socket->offset, size);
        socket->offset += size;
        if (socket->udp)
        {
            *out = socket->cached_peer;
            socket->cached_peer = atom_null();
            socket->cached = atom_null();
            socket->offset = 0;
            return ATOM_OK;
        }
        if (socket->offset == cached.length)
        {
            socket->offset = 0;
            socket->cached = atom_null();
        }
    }
#ifdef ATOM_WITH_TLS
    else if (socket->tls)
    {
        status = tls_read(vm, socket, data, count, timeout, &size);
    }
#endif
    else
    {
        status = net_raw_read(vm, socket, data, count, timeout, &size, &peer, &datagram);
    }
    if (status != ATOM_OK)
    {
        return status;
    }
    ((Packed *)out->as.object)->storage->length = size;
    if (socket->udp && datagram)
    {
        AtomValue payload = *out;
        status = net_address(vm, (const struct sockaddr *)&peer, out);
        if (status == ATOM_OK)
        {
            status = module_value(vm, *out, "data", payload);
        }
    }
    return status;
}

AtomStatus
net_write_bytes(AtomVM *vm, NetSocket *socket, const unsigned char *data, size_t length, uint64_t timeout)
{
#ifdef ATOM_WITH_TLS
    if (socket->tls)
    {
        return tls_write(vm, socket, data, length, timeout);
    }
#endif
    return net_raw_write(vm, socket, data, length, NULL, timeout);
}

AtomStatus net_core_read(AtomVM *vm, size_t argc, const AtomValue *argv, AtomValue *out)
{
    if (argc < 1 || argc > 2 ||
        (argc == 2 &&
         (argv[1].type != ATOM_INT || argv[1].as.integer <= 0 || (uint64_t)argv[1].as.integer > SIZE_MAX)))
    {
        return atom_error(vm, "socket read expects an optional positive byte count");
    }
    NetSocket *socket = net_socket(vm, argv[0]);
    if (!socket)
    {
        return ATOM_RUNTIME_ERROR;
    }
    return net_read_bytes(vm,
                          socket,
                          argc == 2     ? (size_t)argv[1].as.integer
                          : socket->udp ? 65536
                                        : 8192,
                          socket->timeout,
                          out);
}

AtomStatus net_core_write(AtomVM *vm, size_t argc, const AtomValue *argv, AtomValue *out)
{
    if (argc != 2)
    {
        return atom_error(vm, "socket write expects a socket and byte sequence");
    }
    NetSocket *socket = net_socket(vm, argv[0]);
    if (!socket)
    {
        return ATOM_RUNTIME_ERROR;
    }
    ByteSpan input;
    AtomStatus status = bytes_read(vm, argv[1], &input);
    if (status == ATOM_OK)
    {
        status = net_write_bytes(vm, socket, input.data, input.length, socket->timeout);
    }
    if (status == ATOM_OK)
    {
        *out = atom_uint(input.length);
    }
    return status;
}
