#include "http.h"
#include "task/worker.h"
#include <curl/curl.h>

typedef struct
{
    AtomVM *vm;
    AtomValue headers, consume;
    AtomStatus status;
    Buffer body;
    size_t received, maximum;
} Response;

static uv_once_t curl_once = UV_ONCE_INIT;
static CURLcode initialized;

static void initialize(void)
{
    initialized = curl_global_init(CURL_GLOBAL_DEFAULT);
}

static size_t receive_body(char *data, size_t size, size_t count, void *context)
{
    Response *response = context;
    if (size && count > SIZE_MAX / size)
    {
        return CURL_WRITEFUNC_ERROR;
    }
    size_t length = size * count;
    if (response->consume.type == ATOM_FUNCTION)
    {
        AtomValue chunk, result;
        response->status = bytes_copy(response->vm, data, length, &chunk);
        if (response->status == ATOM_OK)
        {
            response->status = vm_execute(response->vm, response->consume, 1, &chunk, &result);
        }
        if (response->status == ATOM_OK && result.type == ATOM_BOOL && !result.as.boolean)
        {
            response->status = atom_error(response->vm, "HTTP stream stopped by callback");
        }
    }
    else if (length > response->maximum - response->received)
    {
        response->status = atom_error(response->vm, "HTTP response exceeds max_body");
    }
    else if (!buf_write(&response->body, data, length))
    {
        response->status = ATOM_NO_MEMORY;
    }
    if (response->status != ATOM_OK)
    {
        return CURL_WRITEFUNC_ERROR;
    }
    if (response->consume.type != ATOM_FUNCTION)
    {
        response->received += length;
    }
    return length;
}

static size_t receive_header(char *data, size_t size, size_t count, void *context)
{
    Response *response = context;
    if (size && count > SIZE_MAX / size)
    {
        return CURL_WRITEFUNC_ERROR;
    }
    size_t length = size * count;
    if (length >= 5 && !memcmp(data, "HTTP/", 5))
    {
        table_clear(response->headers);
        response->received = 0;
        response->body.length = 0;
        return length;
    }
    const char *colon = memchr(data, ':', length);
    if (!colon)
    {
        return length;
    }
    const char *value = colon + 1, *end = data + length;
    while (value < end && (*value == ' ' || *value == '\t'))
    {
        ++value;
    }
    while (end > value && (end[-1] == '\r' || end[-1] == '\n' || end[-1] == ' ' || end[-1] == '\t'))
    {
        --end;
    }
    response->status = http_header(
        response->vm, response->headers, data, (size_t)(colon - data), value, (size_t)(end - value));
    return response->status == ATOM_OK ? length : CURL_WRITEFUNC_ERROR;
}

static int progress(
    void *context, curl_off_t download_size, curl_off_t downloaded, curl_off_t upload_size, curl_off_t uploaded)
{
    (void)download_size;
    (void)downloaded;
    (void)upload_size;
    (void)uploaded;
    Response *response = context;
    if (atomic_load_explicit(&response->vm->interrupted, memory_order_relaxed))
    {
        response->status = ATOM_INTERRUPTED;
        return 1;
    }
    return 0;
}

static AtomStatus header_line(AtomVM *vm, ByteSpan key, AtomValue value, struct curl_slist **list)
{
    ByteSpan bytes;
    AtomStatus status = bytes_read(vm, value, &bytes);
    if (status != ATOM_OK)
    {
        return status;
    }
    if (!http_field(bytes.data, bytes.length))
    {
        return atom_error(vm, "invalid HTTP header value");
    }
    Buffer line = { 0 };
    if (!buf_write(&line, (const char *)key.data, key.length) ||
        !buf_write(&line, bytes.length ? ": " : ";", bytes.length ? 2 : 1) ||
        !buf_write(&line, (const char *)bytes.data, bytes.length))
    {
        return ATOM_NO_MEMORY;
    }
    struct curl_slist *next = curl_slist_append(*list, line.data);
    if (!next)
    {
        return ATOM_NO_MEMORY;
    }
    *list = next;
    return ATOM_OK;
}

static AtomStatus request_headers(AtomVM *vm, AtomValue headers, struct curl_slist **list)
{
    if (headers.type != ATOM_DICT)
    {
        return atom_error(vm, "HTTP headers must be a dictionary");
    }
    AtomValue name, value;
    size_t index = 0;
    while (table_next(headers, &index, &name, &value))
    {
        ByteSpan key;
        AtomStatus status = bytes_read(vm, name, &key);
        if (status != ATOM_OK)
        {
            return status;
        }
        if (!http_token(key.data, key.length) || http_name_is(key, "content-length") ||
            http_name_is(key, "transfer-encoding"))
        {
            return atom_error(vm, "invalid or reserved HTTP request header");
        }
        if (value.type == ATOM_ARRAY)
        {
            Table *parts = (Table *)value.as.object;
            for (size_t i = 0; i < parts->length && status == ATOM_OK; ++i)
            {
                status = header_line(vm, key, parts->items[i], list);
            }
        }
        else
        {
            status = header_line(vm, key, value, list);
        }
        if (status != ATOM_OK)
        {
            return status;
        }
    }
    return ATOM_OK;
}

static AtomStatus query_parameters(AtomVM *vm, CURL *handle, CURLU *url, AtomValue parameters)
{
    if (parameters.type != ATOM_DICT)
    {
        return atom_error(vm, "HTTP query parameters must be a dictionary");
    }
    AtomValue key, value;
    size_t index = 0;
    while (table_next(parameters, &index, &key, &value))
    {
        ByteSpan name;
        AtomStatus status = bytes_read(vm, key, &name);
        Buffer rendered = { 0 };
        if (status == ATOM_OK)
        {
            status = value_repr(value, &rendered);
        }
        if (status != ATOM_OK)
        {
            return status;
        }
        if (name.length > INT_MAX || rendered.length > INT_MAX)
        {
            return atom_error(vm, "HTTP query parameter is too large");
        }
        char *first = curl_easy_escape(handle, (const char *)name.data, (int)name.length);
        char *second = curl_easy_escape(handle, rendered.data, (int)rendered.length);
        Buffer joined = { 0 };
        bool ok = first && second && buf_format(&joined, "%s=%s", first, second);
        curl_free(first);
        curl_free(second);
        if (!ok)
        {
            return ATOM_NO_MEMORY;
        }
        CURLUcode code = curl_url_set(url, CURLUPART_QUERY, joined.data, CURLU_APPENDQUERY);
        if (code)
        {
            return atom_error(vm, curl_url_strerror(code));
        }
    }
    return ATOM_OK;
}

static bool text_option(AtomValue value, const char **out)
{
    size_t length;
    return atom_string_bytes(value, out, &length) && length && !memchr(*out, 0, length);
}

AtomStatus http_request(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    (void)ctx;
    if (!vm->config.allow_network || argc != 1 || argv[0].type != ATOM_DICT)
    {
        return atom_error(vm, "http.request expects request options and network access");
    }
    const char *uri = NULL, *verb = "GET", *ca = NULL;
    AtomValue options = argv[0], setting;
    if (!option(options, "url", &setting) || !text_option(setting, &uri))
    {
        return atom_error(vm, "HTTP request requires a URL");
    }
    if (option(options, "method", &setting) &&
        (!text_option(setting, &verb) || !http_token((const unsigned char *)verb, strlen(verb))))
    {
        return atom_error(vm, "invalid HTTP method");
    }
    if (option(options, "ca", &setting) && (!vm->config.allow_files || !text_option(setting, &ca)))
    {
        return atom_error(vm, "custom CA requires a readable CA file path");
    }
    long redirects = 0, timeout_ms = 30000;
    if (option(options, "redirects", &setting))
    {
        if (setting.type != ATOM_INT || setting.as.integer < 0 || setting.as.integer > LONG_MAX)
        {
            return atom_error(vm, "redirects must be a nonnegative integer");
        }
        redirects = (long)setting.as.integer;
    }
    if (option(options, "timeout", &setting))
    {
        uint64_t nanos;
        AtomStatus status = task_duration(vm, setting, &nanos);
        if (status != ATOM_OK)
        {
            return status;
        }
        uint64_t ms = nanos / 1000000 + (nanos % 1000000 != 0);
        if (nanos != UINT64_MAX && (ms == 0 || ms > LONG_MAX))
        {
            return atom_error(vm, "HTTP timeout must be a positive duration or null");
        }
        timeout_ms = nanos == UINT64_MAX ? 0 : (long)ms;
    }
    bool binary = false;
    if (option(options, "binary", &setting))
    {
        if (setting.type != ATOM_BOOL)
        {
            return atom_error(vm, "binary must be boolean");
        }
        binary = setting.as.boolean;
    }
    Response response = { .vm = vm, .maximum = 64u * 1024u * 1024u };
    if (option(options, "max_body", &setting))
    {
        if (setting.type != ATOM_INT || setting.as.integer < 0 || (uint64_t)setting.as.integer > SIZE_MAX)
        {
            return atom_error(vm, "max_body must be a nonnegative byte count");
        }
        response.maximum = (size_t)setting.as.integer;
    }
    if (option(options, "on_chunk", &response.consume) && response.consume.type != ATOM_FUNCTION)
    {
        return atom_error(vm, "on_chunk must be a function");
    }
    ByteSpan body;
    bool has_body = option(options, "body", &setting);
    AtomStatus status = has_body ? bytes_read(vm, setting, &body) : ATOM_OK;
    if (status != ATOM_OK)
    {
        return status;
    }
    if (has_body && (body.length > INT64_MAX || !strcmp(verb, "HEAD")))
    {
        return atom_error(vm, "invalid HTTP request body for this method");
    }
    uv_once(&curl_once, initialize);
    if (initialized != CURLE_OK)
    {
        return atom_error(vm, curl_easy_strerror(initialized));
    }
    CURL *handle = curl_easy_init();
    CURLU *url = curl_url();
    struct curl_slist *headers = NULL;
    if (!handle || !url)
    {
        status = ATOM_NO_MEMORY;
    }
    if (status == ATOM_OK)
    {
        CURLUcode code = curl_url_set(url, CURLUPART_URL, uri, 0);
        if (code)
        {
            status = atom_error(vm, curl_url_strerror(code));
        }
    }
    if (status == ATOM_OK && option(options, "query", &setting))
    {
        status = query_parameters(vm, handle, url, setting);
    }
    if (status == ATOM_OK && option(options, "headers", &setting))
    {
        status = request_headers(vm, setting, &headers);
    }
    if (status == ATOM_OK)
    {
        status = table_new(ATOM_DICT, &response.headers);
    }

    CURLcode code = CURLE_OK;
    char detail[CURL_ERROR_SIZE] = { 0 };
#define SET(opt, arg) do { if (code == CURLE_OK) code = curl_easy_setopt(handle, CURLOPT_##opt, arg); } while (0)
    if (status == ATOM_OK)
    {
        SET(ERRORBUFFER, detail);
        SET(CURLU, url);
        SET(PROTOCOLS_STR, "http,https");
        SET(REDIR_PROTOCOLS_STR, "http,https");
        SET(FOLLOWLOCATION, redirects ? (long)CURLFOLLOW_OBEYCODE : 0L);
        SET(MAXREDIRS, redirects);
        SET(TIMEOUT_MS, timeout_ms);
        SET(NOSIGNAL, 1L);
        SET(SSL_VERIFYPEER, 1L);
        SET(SSL_VERIFYHOST, 2L);
        if (ca)
        {
            SET(CAINFO, ca);
        }
#ifdef _WIN32
        else
        {
            SET(SSL_OPTIONS, (long)CURLSSLOPT_NATIVE_CA);
        }
#endif
        if (headers)
        {
            SET(HTTPHEADER, headers);
        }
        SET(CUSTOMREQUEST, verb);
        if (!strcmp(verb, "HEAD"))
        {
            SET(NOBODY, 1L);
        }
        if (has_body)
        {
            SET(POSTFIELDS, (const char *)body.data);
            SET(POSTFIELDSIZE_LARGE, (curl_off_t)body.length);
        }
        else if (!strcmp(verb, "POST"))
        {
            SET(POST, 1L);
            SET(POSTFIELDSIZE, 0L);
        }
        SET(WRITEFUNCTION, receive_body);
        SET(WRITEDATA, &response);
        SET(HEADERFUNCTION, receive_header);
        SET(HEADERDATA, &response);
        SET(NOPROGRESS, 0L);
        SET(XFERINFOFUNCTION, progress);
        SET(XFERINFODATA, &response);
        if (code == CURLE_OK)
        {
            code = curl_easy_perform(handle);
        }
        if (response.status != ATOM_OK)
        {
            status = response.status;
        }
        else if (code != CURLE_OK)
        {
            status = atom_error(vm, detail[0] ? detail : curl_easy_strerror(code));
        }
    }
#undef SET
    if (status == ATOM_OK)
    {
        long status_code = 0;
        char *effective = NULL;
        code = curl_easy_getinfo(handle, CURLINFO_RESPONSE_CODE, &status_code);
        if (code == CURLE_OK)
        {
            code = curl_easy_getinfo(handle, CURLINFO_EFFECTIVE_URL, &effective);
        }
        status = code == CURLE_OK ? table_new(ATOM_DICT, out) : atom_error(vm, curl_easy_strerror(code));
        AtomValue payload = atom_null();
        if (status == ATOM_OK && response.consume.type != ATOM_FUNCTION)
        {
            status = http_payload(vm, response.body.data, response.body.length, binary, &payload);
        }
        if (status == ATOM_OK)
        {
            status = module_value(vm, *out, "status", atom_int(status_code));
        }
        if (status == ATOM_OK)
        {
            status = module_value(vm, *out, "headers", response.headers);
        }
        if (status == ATOM_OK)
        {
            status = module_value(vm, *out, "body", payload);
        }
        if (status == ATOM_OK && effective)
        {
            status = module_text(vm, *out, "url", effective);
        }
    }
    curl_slist_free_all(headers);
    curl_easy_cleanup(handle);
    curl_url_cleanup(url);
    return status;
}
