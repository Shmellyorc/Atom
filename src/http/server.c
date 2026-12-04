#include "http.h"
#include <llhttp.h>

typedef struct
{
    AtomVM *vm;
    Buffer target, field, value, body;
    AtomValue headers;
    AtomStatus status;
    size_t header_bytes, max_body;
    unsigned rejection;
    bool done, headers_done;
} Request;

static int append_header(llhttp_t *parser, Buffer *buffer, const char *data, size_t length)
{
    Request *request = parser->data;
    if (length > 65536 - request->header_bytes)
    {
        request->rejection = 431;
        return HPE_USER;
    }
    request->header_bytes += length;
    if (!buf_write(buffer, data, length))
    {
        request->status = ATOM_NO_MEMORY;
        return HPE_USER;
    }
    return 0;
}

static int target_read(llhttp_t *parser, const char *data, size_t length)
{
    Request *request = parser->data;
    return append_header(parser, &request->target, data, length);
}

static int field_read(llhttp_t *parser, const char *data, size_t length)
{
    Request *request = parser->data;
    return append_header(parser, &request->field, data, length);
}

static int value_read(llhttp_t *parser, const char *data, size_t length)
{
    Request *request = parser->data;
    return append_header(parser, &request->value, data, length);
}

static int header_finished(llhttp_t *parser)
{
    Request *request = parser->data;
    const char *value = request->value.data ? request->value.data : "";
    size_t end = request->value.length;
    while (end && (value[end - 1] == ' ' || value[end - 1] == '\t'))
    {
        --end;
    }
    request->status =
        http_header(request->vm, request->headers, request->field.data, request->field.length, value, end);
    request->field.length = request->value.length = 0;
    return request->status == ATOM_OK ? 0 : HPE_USER;
}

static int headers_finished(llhttp_t *parser)
{
    Request *request = parser->data;
    request->headers_done = true;
    AtomValue expected;
    if (option(request->headers, "expect", &expected))
    {
        request->rejection = 417;
        return HPE_USER;
    }
    if (parser->content_length > request->max_body)
    {
        request->rejection = 413;
        return HPE_USER;
    }
    return 0;
}

static int body_read(llhttp_t *parser, const char *data, size_t length)
{
    Request *request = parser->data;
    if (length > request->max_body - request->body.length)
    {
        request->rejection = 413;
        return HPE_USER;
    }
    if (!buf_write(&request->body, data, length))
    {
        request->status = ATOM_NO_MEMORY;
        return HPE_USER;
    }
    return 0;
}

static int complete(llhttp_t *parser)
{
    ((Request *)parser->data)->done = true;
    return HPE_PAUSED;
}

static AtomStatus
receive(AtomVM *vm, NetSocket *socket, size_t max_body, AtomValue *out, bool *head, unsigned *rejection)
{
    Request request = { .vm = vm, .max_body = max_body };
    AtomStatus status = table_new(ATOM_DICT, &request.headers);
    if (status != ATOM_OK)
    {
        return status;
    }
    llhttp_settings_t settings;
    llhttp_settings_init(&settings);
    settings.on_url = target_read;
    settings.on_header_field = field_read;
    settings.on_header_value = value_read;
    settings.on_header_value_complete = header_finished;
    settings.on_headers_complete = headers_finished;
    settings.on_body = body_read;
    settings.on_message_complete = complete;
    llhttp_t parser;
    llhttp_init(&parser, HTTP_REQUEST, &settings);
    parser.data = &request;
    size_t wire_header = 0;
    while (!request.done)
    {
        AtomValue chunk;
        status = net_read_bytes(vm, socket, 8192, socket->timeout, &chunk);
        if (status != ATOM_OK)
        {
            return status;
        }
        ByteSpan bytes;
        status = bytes_read(vm, chunk, &bytes);
        if (status != ATOM_OK)
        {
            return status;
        }
        if (!bytes.length)
        {
            *rejection = 400;
            return atom_error(vm, "HTTP connection ended before a complete request");
        }
        if (!request.headers_done)
        {
            wire_header += bytes.length;
        }
        llhttp_errno_t parsed = llhttp_execute(&parser, (const char *)bytes.data, bytes.length);
        if (!request.headers_done && wire_header >= 65536)
        {
            *rejection = 431;
            return atom_error(vm, "HTTP request headers exceed the limit");
        }
        if (parsed != HPE_OK && !(parsed == HPE_PAUSED && request.done))
        {
            *rejection = request.rejection ? request.rejection : 400;
            if (request.status != ATOM_OK)
            {
                return request.status;
            }
            return vm_fail(vm,
                           ATOM_RUNTIME_ERROR,
                           NULL,
                           (Location){ 0 },
                           "invalid HTTP request: %s",
                           llhttp_errno_name(parsed));
        }
    }
    if (!request.target.length)
    {
        *rejection = 400;
        return atom_error(vm, "empty HTTP request target");
    }
    const char *method = llhttp_method_name((llhttp_method_t)llhttp_get_method(&parser));
    *head = strcmp(method, "HEAD") == 0;
    AtomValue target, body;
    status = atom_string(request.target.data, request.target.length, &target);
    if (status == ATOM_RUNTIME_ERROR)
    {
        *rejection = 400;
        return atom_error(vm, "HTTP request target is not UTF-8");
    }
    if (status == ATOM_OK)
    {
        status = http_payload(vm, request.body.data, request.body.length, false, &body);
    }
    if (status == ATOM_OK)
    {
        status = table_new(ATOM_DICT, out);
    }
    if (status == ATOM_OK)
    {
        status = module_text(vm, *out, "method", method);
    }
    if (status == ATOM_OK)
    {
        status = module_value(vm, *out, "target", target);
    }
    if (status == ATOM_OK)
    {
        status = module_value(vm, *out, "headers", request.headers);
    }
    if (status == ATOM_OK)
    {
        status = module_value(vm, *out, "body", body);
    }
    return status;
}

static const char *reason(unsigned status)
{
    switch (status)
    {
    case 200:
        return "OK";
    case 201:
        return "Created";
    case 204:
        return "No Content";
    case 301:
        return "Moved Permanently";
    case 302:
        return "Found";
    case 304:
        return "Not Modified";
    case 400:
        return "Bad Request";
    case 403:
        return "Forbidden";
    case 404:
        return "Not Found";
    case 413:
        return "Content Too Large";
    case 417:
        return "Expectation Failed";
    case 431:
        return "Request Header Fields Too Large";
    case 500:
        return "Internal Server Error";
    default:
        return "Response";
    }
}

static AtomStatus append_field(AtomVM *vm, Buffer *header, ByteSpan key, AtomValue value)
{
    ByteSpan bytes;
    AtomStatus status = bytes_read(vm, value, &bytes);
    if (status != ATOM_OK)
    {
        return status;
    }
    if (!http_field(bytes.data, bytes.length))
    {
        return atom_error(vm, "invalid HTTP response field");
    }
    if (key.length > 65536 - header->length || bytes.length > 65536 - header->length - key.length ||
        65536 - header->length - key.length - bytes.length < 4)
    {
        return atom_error(vm, "HTTP response headers exceed the limit");
    }
    if (!buf_write(header, (const char *)key.data, key.length) || !buf_write(header, ": ", 2) ||
        !buf_write(header, (const char *)bytes.data, bytes.length) || !buf_write(header, "\r\n", 2))
    {
        return ATOM_NO_MEMORY;
    }
    return ATOM_OK;
}

static AtomStatus send_response(AtomVM *vm, NetSocket *socket, AtomValue response, unsigned code, bool head)
{
    Buffer header = { 0 };
    ByteSpan body = { .data = (const unsigned char *)"" };
    AtomValue fields = atom_null(), payload = response, setting;
    if (response.type == ATOM_DICT)
    {
        option(response, "headers", &fields);
        option(response, "body", &payload);
        if (option(response, "status", &setting))
        {
            if (setting.type != ATOM_INT || setting.as.integer < 200 || setting.as.integer > 599)
            {
                return atom_error(vm, "HTTP response status must be between 200 and 599");
            }
            code = (unsigned)setting.as.integer;
        }
    }
    if (payload.type != ATOM_NULL)
    {
        AtomStatus status = bytes_read(vm, payload, &body);
        if (status != ATOM_OK)
        {
            return status;
        }
    }
    bool permitted = code != 204 && code != 304;
    if (!buf_format(&header, "HTTP/1.1 %u %s\r\nConnection: close\r\n", code, reason(code)))
    {
        return ATOM_NO_MEMORY;
    }
    if (permitted && !buf_format(&header, "Content-Length: %zu\r\n", body.length))
    {
        return ATOM_NO_MEMORY;
    }
    if (fields.type != ATOM_NULL)
    {
        if (fields.type != ATOM_DICT)
        {
            return atom_error(vm, "HTTP response headers must be a dictionary");
        }
        size_t index = 0;
        AtomValue key, item;
        while (table_next(fields, &index, &key, &item))
        {
            ByteSpan name;
            AtomStatus status = bytes_read(vm, key, &name);
            if (status != ATOM_OK)
            {
                return status;
            }
            if (!http_token(name.data, name.length) || http_name_is(name, "content-length") ||
                http_name_is(name, "transfer-encoding") || http_name_is(name, "connection"))
            {
                return atom_error(vm, "invalid or reserved HTTP response field");
            }
            if (item.type == ATOM_ARRAY)
            {
                Table *parts = (Table *)item.as.object;
                for (size_t i = 0; i < parts->length && status == ATOM_OK; ++i)
                {
                    status = append_field(vm, &header, name, parts->items[i]);
                }
            }
            else
            {
                status = append_field(vm, &header, name, item);
            }
            if (status != ATOM_OK)
            {
                return status;
            }
        }
    }
    if (!buf_write(&header, "\r\n", 2))
    {
        return ATOM_NO_MEMORY;
    }
    AtomStatus status =
        net_write_bytes(vm, socket, (const unsigned char *)header.data, header.length, socket->timeout);
    if (status == ATOM_OK && permitted && !head && body.length)
    {
        status = net_write_bytes(vm, socket, body.data, body.length, socket->timeout);
    }
    return status;
}

AtomStatus http_serve(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    (void)ctx;
    if (argc < 2 || argc > 4 || argv[1].type != ATOM_FUNCTION ||
        (argc >= 3 && (argv[2].type != ATOM_INT || argv[2].as.integer < 0)) ||
        (argc == 4 &&
         (argv[3].type != ATOM_INT || argv[3].as.integer < 0 || (uint64_t)argv[3].as.integer > SIZE_MAX)))
    {
        return atom_error(
            vm, "http.serve expects listener, handler, optional request limit, and optional max_body");
    }
    NetSocket *server = net_socket(vm, argv[0]);
    if (!server || !server->listening)
    {
        return atom_error(vm, "http.serve expects a TCP listener");
    }
    uint64_t limit = argc >= 3 ? (uint64_t)argv[2].as.integer : UINT64_MAX;
    size_t max_body = argc == 4 ? (size_t)argv[3].as.integer : 8u * 1024u * 1024u;
    uint64_t count = 0;
    for (; count < limit; ++count)
    {
        AtomValue client, request, response;
        AtomStatus status = net_accept(vm, server, server->timeout, &client);
        if (status != ATOM_OK)
        {
            return status;
        }
        NetSocket *socket = (NetSocket *)client.as.object;
        unsigned rejection = 0;
        bool head = false;
        status = receive(vm, socket, max_body, &request, &head, &rejection);
        if (status == ATOM_RUNTIME_ERROR && rejection)
        {
            (void)send_response(vm, socket, atom_null(), rejection, false);
            net_close(socket);
            uv_run(&socket->loop->loop, UV_RUN_NOWAIT);
            vm_clear(vm);
            continue;
        }
        if (status == ATOM_OK)
        {
            status = vm_execute(vm, argv[1], 1, &request, &response);
            if (status == ATOM_OK)
            {
                status = send_response(vm, socket, response, 200, head);
            }
            else if (status == ATOM_RUNTIME_ERROR)
            {
                AtomDiagnostic diagnostic = vm->diagnostic;
                (void)send_response(vm, socket, atom_null(), 500, head);
                vm->diagnostic = diagnostic;
            }
        }
#ifdef ATOM_WITH_TLS
        if (status == ATOM_OK && socket->tls)
        {
            status = tls_shutdown(vm, socket);
        }
#endif
        net_close(socket);
        uv_run(&socket->loop->loop, UV_RUN_NOWAIT);
        if (status != ATOM_OK)
        {
            return status;
        }
    }
    *out = atom_uint(count);
    return ATOM_OK;
}
