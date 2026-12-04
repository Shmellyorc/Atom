#include "net.h"
#include "crypto/crypto.h"
#include <openssl/err.h>
#include <openssl/ssl.h>
#include <openssl/x509v3.h>

static uint64_t remaining(uint64_t start, uint64_t timeout)
{
    if (timeout == UINT64_MAX)
    {
        return timeout;
    }
    uint64_t elapsed = uv_hrtime() - start;
    return elapsed < timeout ? timeout - elapsed : 0;
}

static AtomStatus output(AtomVM *vm, NetSocket *socket, uint64_t start, uint64_t timeout)
{
    SSL *ssl = socket->tls;
    BIO *bio = SSL_get_wbio(ssl);
    unsigned char bytes[16384];
    while (BIO_ctrl_pending(bio))
    {
        size_t length;
        if (BIO_read_ex(bio, bytes, sizeof(bytes), &length) != 1)
        {
            return openssl_failure(vm, "read pending TLS records");
        }
        AtomStatus status = net_raw_write(vm, socket, bytes, length, NULL, remaining(start, timeout));
        if (status != ATOM_OK)
        {
            net_close(socket);
            return status;
        }
    }
    return ATOM_OK;
}

static AtomStatus input(AtomVM *vm, NetSocket *socket, uint64_t start, uint64_t timeout)
{
    unsigned char bytes[16384];
    size_t length;
    AtomStatus status =
        net_raw_read(vm, socket, bytes, sizeof(bytes), remaining(start, timeout), &length, NULL, NULL);
    if (status != ATOM_OK)
    {
        return status;
    }
    if (!length)
    {
        return atom_error(vm, "TLS peer closed without a close notification");
    }
    BIO *bio = SSL_get_rbio(socket->tls);
    size_t written;
    if (BIO_write_ex(bio, bytes, length, &written) != 1 || written != length)
    {
        return openssl_failure(vm, "buffer TLS records");
    }
    return ATOM_OK;
}

static AtomStatus retry(AtomVM *vm, NetSocket *socket, int error, uint64_t start, uint64_t timeout)
{
    if (error != SSL_ERROR_WANT_READ && error != SSL_ERROR_WANT_WRITE)
    {
        return openssl_failure(vm, "TLS");
    }
    AtomStatus status = output(vm, socket, start, timeout);
    if (status == ATOM_OK && error == SSL_ERROR_WANT_READ)
    {
        status = input(vm, socket, start, timeout);
    }
    return status;
}

static AtomStatus handshake(AtomVM *vm, NetSocket *socket)
{
    uint64_t start = uv_hrtime();
    for (;;)
    {
        ERR_clear_error();
        int result = SSL_do_handshake(socket->tls);
        if (result == 1)
        {
            return output(vm, socket, start, socket->timeout);
        }
        int error = SSL_get_error(socket->tls, result);
        AtomStatus status = retry(vm, socket, error, start, socket->timeout);
        if (status != ATOM_OK)
        {
            return status;
        }
    }
}

static AtomStatus create_connection(AtomVM *vm, NetSocket *socket, SSL_CTX *context)
{
    SSL *ssl = SSL_new(context);
    BIO *in = BIO_new(BIO_s_mem()), *out = BIO_new(BIO_s_mem());
    if (!ssl || !in || !out)
    {
        SSL_free(ssl);
        BIO_free(in);
        BIO_free(out);
        return openssl_failure(vm, "create TLS connection");
    }
    SSL_set_bio(ssl, in, out);
    socket->tls = ssl;
    return ATOM_OK;
}

static bool path_option(AtomValue value, const char **path)
{
    size_t length;
    return atom_string_bytes(value, path, &length) && length && !memchr(*path, 0, length);
}

static bool trust_roots(SSL_CTX *context, const char *path)
{
    if (path)
    {
        return SSL_CTX_load_verify_file(context, path) == 1;
    }
#ifdef _WIN32
    return SSL_CTX_load_verify_store(context, "org.openssl.winstore:") == 1;
#else
    return SSL_CTX_set_default_verify_paths(context) == 1;
#endif
}

AtomStatus tls_client(AtomVM *vm, NetSocket *socket, const char *host, AtomValue options)
{
    ERR_clear_error();
    SSL_CTX *context = SSL_CTX_new(TLS_client_method());
    if (!context)
    {
        return openssl_failure(vm, "create TLS context");
    }
    SSL_CTX_set_verify(context, SSL_VERIFY_PEER, NULL);
    AtomValue ca;
    const char *path = NULL;
    bool explicit_ca = option(options, "ca", &ca);
    if (explicit_ca && (!vm->config.allow_files || !path_option(ca, &path)))
    {
        SSL_CTX_free(context);
        return atom_error(vm, "custom CA requires a readable CA file path");
    }
    bool ok = SSL_CTX_set_min_proto_version(context, TLS1_2_VERSION) && trust_roots(context, path);
    AtomStatus status =
        ok ? create_connection(vm, socket, context) : openssl_failure(vm, "configure TLS verification");
    SSL_CTX_free(context);
    if (status != ATOM_OK)
    {
        return status;
    }

    SSL *ssl = socket->tls;
    struct sockaddr_in v4;
    struct sockaddr_in6 v6;
    bool ip = uv_ip4_addr(host, 0, &v4) == 0 || uv_ip6_addr(host, 0, &v6) == 0;
    if (ip)
    {
        ok = X509_VERIFY_PARAM_set1_ip_asc(SSL_get0_param(ssl), host);
    }
    else
    {
        ok = SSL_set_tlsext_host_name(ssl, host) && SSL_set1_dnsname(ssl, host);
    }
    if (!ok)
    {
        return openssl_failure(vm, "configure TLS hostname");
    }
    SSL_set_connect_state(ssl);
    return handshake(vm, socket);
}

AtomStatus tls_server(AtomVM *vm, NetSocket *server, AtomValue options)
{
    AtomValue cert, key;
    const char *cert_path, *key_path;
    if (!vm->config.allow_files || !option(options, "certificate", &cert) || !option(options, "key", &key) ||
        !path_option(cert, &cert_path) || !path_option(key, &key_path))
    {
        return atom_error(vm, "TLS listener requires certificate and key file paths");
    }
    ERR_clear_error();
    SSL_CTX *context = SSL_CTX_new(TLS_server_method());
    bool ok = context && SSL_CTX_set_min_proto_version(context, TLS1_2_VERSION) &&
              SSL_CTX_use_certificate_chain_file(context, cert_path) &&
              SSL_CTX_use_PrivateKey_file(context, key_path, SSL_FILETYPE_PEM) &&
              SSL_CTX_check_private_key(context);
    if (!ok)
    {
        SSL_CTX_free(context);
        return openssl_failure(vm, "configure TLS server");
    }
    server->tls_server = context;
    return ATOM_OK;
}

AtomStatus tls_accept(AtomVM *vm, NetSocket *socket, NetSocket *server)
{
    ERR_clear_error();
    AtomStatus status = create_connection(vm, socket, server->tls_server);
    if (status != ATOM_OK)
    {
        return status;
    }
    SSL_set_accept_state(socket->tls);
    return handshake(vm, socket);
}

AtomStatus
tls_read(AtomVM *vm, NetSocket *socket, unsigned char *bytes, size_t length, uint64_t timeout, size_t *received)
{
    *received = 0;
    if (socket->eof || !length)
    {
        return ATOM_OK;
    }
    uint64_t start = uv_hrtime();
    for (;;)
    {
        ERR_clear_error();
        int result = SSL_read_ex(socket->tls, bytes, length, received);
        if (result == 1)
        {
            return output(vm, socket, start, timeout);
        }
        int error = SSL_get_error(socket->tls, result);
        if (error == SSL_ERROR_ZERO_RETURN)
        {
            socket->eof = true;
            return output(vm, socket, start, timeout);
        }
        AtomStatus status = retry(vm, socket, error, start, timeout);
        if (status != ATOM_OK)
        {
            return status;
        }
    }
}

AtomStatus tls_write(AtomVM *vm, NetSocket *socket, const unsigned char *bytes, size_t length, uint64_t timeout)
{
    uint64_t start = uv_hrtime();
    for (size_t at = 0; at < length;)
    {
        ERR_clear_error();
        size_t sent;
        int result = SSL_write_ex(socket->tls, bytes + at, length - at, &sent);
        AtomStatus status = result == 1 ? output(vm, socket, start, timeout)
                                        : retry(vm, socket, SSL_get_error(socket->tls, result), start, timeout);
        if (status != ATOM_OK)
        {
            net_close(socket);
            return status;
        }
        if (result == 1)
        {
            at += sent;
        }
    }
    return ATOM_OK;
}

AtomStatus tls_shutdown(AtomVM *vm, NetSocket *socket)
{
    uint64_t start = uv_hrtime();
    for (;;)
    {
        ERR_clear_error();
        int result = SSL_shutdown(socket->tls);
        if (result >= 0)
        {
            return output(vm, socket, start, socket->timeout);
        }
        AtomStatus status = retry(vm, socket, SSL_get_error(socket->tls, result), start, socket->timeout);
        if (status != ATOM_OK)
        {
            return status;
        }
    }
}

void tls_close(NetSocket *socket)
{
    SSL_free(socket->tls);
    SSL_CTX_free(socket->tls_server);
    socket->tls = socket->tls_server = NULL;
}
