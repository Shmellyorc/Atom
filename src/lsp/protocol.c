#include "lsp.h"
#include <stdio.h>
#include <stdlib.h>
#include <uv.h>

#define INPUT_CAPACITY 8
#define FRAME_LIMIT (16u * 1024u * 1024u)

typedef struct
{
    yyjson_doc *doc;
    bool invalid;
} FrameMessage;

struct Input
{
    uv_thread_t thread;
    uv_mutex_t mutex;
    uv_cond_t changed;
    FrameMessage queue[INPUT_CAPACITY];
    unsigned head, count;
    bool finished, stop, reader_exiting;
};

static bool ascii_equal(const char *text, const char *lower, size_t n)
{
    for (size_t i = 0; i < n; ++i)
    {
        unsigned char c = (unsigned char)text[i];
        if (c >= 'A' && c <= 'Z')
        {
            c += 'a' - 'A';
        }
        if (c != (unsigned char)lower[i])
        {
            return false;
        }
    }
    return true;
}

static bool content_length(const char *p, size_t *length)
{
    while (*p == ' ' || *p == '\t')
    {
        ++p;
    }
    if (*p < '0' || *p > '9')
    {
        return false;
    }
    size_t n = 0;
    while (*p >= '0' && *p <= '9')
    {
        if (n > FRAME_LIMIT)
        {
            return false;
        }
        n = n * 10 + (size_t)(*p++ - '0');
    }
    while (*p == ' ' || *p == '\t')
    {
        ++p;
    }
    if (*p || !n || n > FRAME_LIMIT)
    {
        return false;
    }
    *length = n;
    return true;
}

static bool read_frame(FrameMessage *out)
{
    size_t length = 0, headers = 0;
    bool seen = false, valid = true;
    for (;;)
    {
        char line[1024];
        size_t n = 0;
        bool line_valid = true;
        int c;
        while ((c = fgetc(stdin)) != '\n' && c != EOF)
        {
            if (++headers > 8192)
            {
                return false;
            }
            if (c == 0 || n + 1 >= sizeof(line))
            {
                line_valid = false;
            }
            else
            {
                line[n++] = (char)c;
            }
        }
        if (c == EOF)
        {
            return false;
        }
        if (n && line[n - 1] == '\r')
        {
            --n;
        }
        line[n] = 0;
        if (!n && line_valid)
        {
            break;
        }
        valid &= line_valid;
        if (n >= 15 && line[14] == ':' && ascii_equal(line, "content-length", 14))
        {
            size_t found;
            // A malformed length leaves the stream boundary unknown.
            if (!content_length(line + 15, &found) || (seen && found != length))
            {
                return false;
            }
            valid &= !seen;
            seen = true;
            length = found;
        }
        else if (!strchr(line, ':'))
        {
            valid = false;
        }
    }
    if (!seen)
    {
        out->invalid = true;
        return true;
    }
    char *body = malloc(length);
    if (!body)
    {
        return false;
    }
    bool whole = fread(body, 1, length, stdin) == length;
    if (whole && valid)
    {
        // Bound nesting before any deep copies or equality checks on client JSON.
        unsigned depth = 0;
        bool quoted = false;
        for (size_t i = 0; i < length; ++i)
        {
            char c = body[i];
            if (quoted && c == '\\')
            {
                ++i;
            }
            else if (c == '"')
            {
                quoted = !quoted;
            }
            else if (!quoted && (c == '{' || c == '['))
            {
                if (++depth > 128)
                {
                    valid = false;
                    break;
                }
            }
            else if (!quoted && (c == '}' || c == ']') && depth)
            {
                --depth;
            }
        }
        if (valid)
        {
            out->doc = yyjson_read(body, length, 0);
        }
    }
    free(body);
    out->invalid = !out->doc;
    return whole;
}

static void read_input(void *context)
{
    Input *in = context;
    for (;;)
    {
        FrameMessage message = { 0 };
        if (!read_frame(&message))
        {
            break;
        }
        Json *root = yyjson_doc_get_root(message.doc);
        const char *method = field(root, "method"), *version = field(root, "jsonrpc");
        bool exit_message =
            version && !strcmp(version, "2.0") && method && !strcmp(method, "exit") && !get(root, "id");
        uv_mutex_lock(&in->mutex);
        while (in->count == INPUT_CAPACITY && !in->stop)
        {
            uv_cond_wait(&in->changed, &in->mutex);
        }
        if (in->stop)
        {
            uv_mutex_unlock(&in->mutex);
            yyjson_doc_free(message.doc);
            break;
        }
        in->queue[(in->head + in->count++) % INPUT_CAPACITY] = message;
        in->reader_exiting = exit_message;
        uv_cond_signal(&in->changed);
        uv_mutex_unlock(&in->mutex);
        if (exit_message)
        {
            break;
        }
    }
    uv_mutex_lock(&in->mutex);
    in->finished = true;
    uv_cond_signal(&in->changed);
    uv_mutex_unlock(&in->mutex);
}

bool input_start(Server *s)
{
    Input *in = calloc(1, sizeof(*in));
    if (!in)
    {
        return false;
    }
    if (uv_mutex_init(&in->mutex))
    {
        free(in);
        return false;
    }
    if (uv_cond_init(&in->changed))
    {
        uv_mutex_destroy(&in->mutex);
        free(in);
        return false;
    }
    if (uv_thread_create(&in->thread, read_input, in))
    {
        uv_cond_destroy(&in->changed);
        uv_mutex_destroy(&in->mutex);
        free(in);
        return false;
    }
    s->input = in;
    return true;
}

yyjson_doc *input_next(Server *s, bool background, bool *closed, bool *invalid)
{
    Input *in = s->input;
    uv_mutex_lock(&in->mutex);
    while (!in->count && !in->finished && !background)
    {
        uv_cond_wait(&in->changed, &in->mutex);
    }
    FrameMessage message = { 0 };
    if (in->count)
    {
        message = in->queue[in->head];
        in->head = (in->head + 1) % INPUT_CAPACITY;
        --in->count;
        uv_cond_signal(&in->changed);
    }
    *closed = in->finished && !message.doc && !message.invalid;
    uv_mutex_unlock(&in->mutex);
    *invalid = message.invalid;
    return message.doc;
}

bool cancelled(Server *s, Json *id)
{
    if (!id)
    {
        return false;
    }
    Input *in = s->input;
    bool found = false;
    uv_mutex_lock(&in->mutex);
    for (unsigned i = 0; i < in->count && !found; ++i)
    {
        Json *root = yyjson_doc_get_root(in->queue[(in->head + i) % INPUT_CAPACITY].doc);
        const char *method = field(root, "method");
        Json *target = get(get(root, "params"), "id");
        found = method && !strcmp(method, "$/cancelRequest") && target && yyjson_equals(id, target);
    }
    uv_mutex_unlock(&in->mutex);
    return found;
}

bool newer_edits(Server *s, Document *doc)
{
    if (!doc || !doc->open)
    {
        return false;
    }
    Input *in = s->input;
    bool newer = false;
    uv_mutex_lock(&in->mutex);
    for (unsigned i = 0; i < in->count && !newer; ++i)
    {
        Json *root = yyjson_doc_get_root(in->queue[(in->head + i) % INPUT_CAPACITY].doc);
        const char *method = field(root, "method");
        if (!method || (strcmp(method, "textDocument/didChange") && strcmp(method, "textDocument/didClose")))
        {
            continue;
        }
        Json *item = get(get(root, "params"), "textDocument");
        const char *uri = field(item, "uri");
        newer =
            uri && !strcmp(uri, doc->uri) &&
            (!strcmp(method, "textDocument/didClose") || yyjson_get_sint(get(item, "version")) > doc->version);
    }
    uv_mutex_unlock(&in->mutex);
    return newer;
}

void input_stop(Server *s)
{
    Input *in = s->input;
    uv_mutex_lock(&in->mutex);
    bool finished = in->finished || in->reader_exiting;
    in->stop = true;
    for (unsigned i = 0; i < in->count; ++i)
    {
        yyjson_doc_free(in->queue[(in->head + i) % INPUT_CAPACITY].doc);
    }
    in->count = 0;
    uv_cond_signal(&in->changed);
    uv_mutex_unlock(&in->mutex);
    // On output failure the reader may still be blocked on an open client pipe.
    if (!finished)
    {
        return;
    }
    uv_thread_join(&in->thread);
    uv_cond_destroy(&in->changed);
    uv_mutex_destroy(&in->mutex);
    free(in);
}

bool write_response(Reply *reply)
{
    size_t length;
    char *body = yyjson_mut_write(reply, 0, &length);
    if (!body)
    {
        return false;
    }
    bool ok = fprintf(stdout, "Content-Length: %zu\r\n\r\n", length) > 0 &&
              fwrite(body, 1, length, stdout) == length && fflush(stdout) == 0;
    free(body);
    return ok;
}

void notify(Server *s, const char *method, Reply *reply, Value *params)
{
    Value *root = object(reply);
    string(root, reply, "jsonrpc", "2.0");
    string(root, reply, "method", method);
    put(root, reply, "params", params);
    yyjson_mut_doc_set_root(reply, root);
    if (!write_response(reply))
    {
        s->output_failed = true;
    }
}
