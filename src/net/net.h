#ifndef ATOM_NET_H
#define ATOM_NET_H

#include "stdlib/bytes.h"
#include <uv.h>

typedef struct NetLoop NetLoop;
typedef struct NetSocket NetSocket;

struct NetLoop
{
    uv_loop_t loop;
    uv_timer_t timer;
    NetSocket *sockets;
    int wait_code;
};

struct NetSocket
{
    NetLoop *loop;
    NetSocket *next;
    union
    {
        uv_tcp_t tcp;
        uv_udp_t udp;
    } handle;
    void *reading, *tls, *tls_server;
    uint64_t timeout;
    AtomValue cached, cached_peer;
    size_t offset;
    int accept_status;
    bool udp, listening, connected, ready, eof, closing, closed;
};

typedef struct
{
    uint64_t timeout;
    unsigned backlog;
    bool udp, nodelay, nonblocking;
} NetOptions;

AtomStatus net_module(AtomVM *vm);
void net_dispose(AtomVM *vm);
AtomStatus net_error(AtomVM *vm, const char *operation, int code);
AtomStatus net_settings(AtomVM *vm, AtomValue value, NetOptions *out);
AtomStatus net_host(AtomVM *vm, AtomValue host, const char **out);
AtomStatus net_port(AtomVM *vm, AtomValue port, unsigned *out);
AtomStatus net_lookup(AtomVM *vm,
                      const char *host,
                      unsigned port,
                      bool udp,
                      bool passive,
                      uint64_t timeout,
                      struct addrinfo **out);
AtomStatus net_wait(AtomVM *vm, NetLoop *loop, const bool *done, uint64_t start, uint64_t timeout);
NetSocket *net_socket(AtomVM *vm, AtomValue value);
NetSocket *net_socket_new(AtomVM *vm, NetLoop *loop, bool udp);
void net_close(NetSocket *socket);
AtomStatus net_connect(AtomVM *vm, const char *host, unsigned port, AtomValue options, AtomValue *out);
AtomStatus net_listen(AtomVM *vm, const char *host, unsigned port, AtomValue options, AtomValue *out);
AtomStatus net_accept(AtomVM *vm, NetSocket *server, uint64_t timeout, AtomValue *out);
AtomStatus net_read_bytes(AtomVM *vm, NetSocket *socket, size_t count, uint64_t timeout, AtomValue *out);
AtomStatus
net_write_bytes(AtomVM *vm, NetSocket *socket, const unsigned char *data, size_t length, uint64_t timeout);
AtomStatus net_raw_read(AtomVM *vm,
                        NetSocket *socket,
                        unsigned char *data,
                        size_t length,
                        uint64_t timeout,
                        size_t *received,
                        struct sockaddr_storage *peer,
                        bool *datagram);
AtomStatus net_raw_write(AtomVM *vm,
                         NetSocket *socket,
                         const unsigned char *data,
                         size_t length,
                         const struct sockaddr *peer,
                         uint64_t timeout);
AtomStatus net_address(AtomVM *vm, const struct sockaddr *address, AtomValue *out);
AtomStatus net_core_read(AtomVM *vm, size_t argc, const AtomValue *argv, AtomValue *out);
AtomStatus net_core_write(AtomVM *vm, size_t argc, const AtomValue *argv, AtomValue *out);

#ifdef ATOM_WITH_TLS
AtomStatus tls_client(AtomVM *vm, NetSocket *socket, const char *host, AtomValue options);
AtomStatus tls_server(AtomVM *vm, NetSocket *server, AtomValue options);
AtomStatus tls_accept(AtomVM *vm, NetSocket *socket, NetSocket *server);
AtomStatus
tls_read(AtomVM *vm, NetSocket *socket, unsigned char *data, size_t length, uint64_t timeout, size_t *received);
AtomStatus tls_write(AtomVM *vm, NetSocket *socket, const unsigned char *data, size_t length, uint64_t timeout);
AtomStatus tls_shutdown(AtomVM *vm, NetSocket *socket);
void tls_close(NetSocket *socket);
#endif
#endif
