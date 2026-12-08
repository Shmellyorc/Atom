#include "debug_input.h"
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

enum
{
    FRAME_LIMIT = 16 * 1024 * 1024
};

static void close_fd(int fd)
{
#ifdef _WIN32
    _close(fd);
#else
    close(fd);
#endif
}

static int isolate_stdin(void)
{
#ifdef _WIN32
    int wire = _dup(0);
#else
    int wire = fcntl(STDIN_FILENO, F_DUPFD_CLOEXEC, 3);
#endif
    if (wire < 0)
    {
        return -1;
    }
#ifdef _WIN32
    HANDLE handle = (HANDLE)_get_osfhandle(wire);
    int null_fd = _open("NUL", _O_RDONLY | _O_BINARY);
    bool isolated = null_fd >= 0 && SetHandleInformation(handle, HANDLE_FLAG_INHERIT, 0) &&
                    _setmode(wire, _O_BINARY) != -1 && _dup2(null_fd, 0) != -1 &&
                    SetStdHandle(STD_INPUT_HANDLE, (HANDLE)_get_osfhandle(0));
#else
    int null_fd = open("/dev/null", O_RDONLY | O_CLOEXEC);
    bool isolated = null_fd >= 0 && dup2(null_fd, STDIN_FILENO) != -1;
#endif
    if (null_fd >= 0)
    {
        close_fd(null_fd);
    }
    if (!isolated)
    {
        close_fd(wire);
        return -1;
    }
    clearerr(stdin);
    return wire;
}

bool debug_input_open(DebugInput *input)
{
    int fd = isolate_stdin();
    if (fd < 0)
    {
        return false;
    }
    if (uv_loop_init(&input->loop))
    {
        close_fd(fd);
        return false;
    }
    if (uv_guess_handle(fd) == UV_FILE)
    {
#ifdef _WIN32
        input->file = _fdopen(fd, "rb");
#else
        input->file = fdopen(fd, "rb");
#endif
        if (input->file)
        {
            return true;
        }
    }
    else if (uv_pipe_init(&input->loop, &input->pipe, 0) == 0)
    {
        input->pipe.data = input;
        if (uv_pipe_open(&input->pipe, fd) == 0)
        {
            return true;
        }
        uv_close((uv_handle_t *)&input->pipe, NULL);
        uv_run(&input->loop, UV_RUN_DEFAULT);
    }
    close_fd(fd);
    uv_loop_close(&input->loop);
    return false;
}

static void allocate_chunk(uv_handle_t *handle, size_t suggested, uv_buf_t *buffer)
{
    (void)suggested;
    DebugInput *input = handle->data;
    *buffer = uv_buf_init(input->chunk, sizeof(input->chunk));
}

static void receive_chunk(uv_stream_t *pipe, ssize_t count, const uv_buf_t *buffer)
{
    (void)buffer;
    DebugInput *input = pipe->data;
    if (count)
    {
        uv_read_stop(pipe);
        input->reading = false;
        input->closed = count < 0;
        input->available = count > 0 ? (size_t)count : 0;
    }
}

static bool read_chunk(DebugInput *input, bool wait, const bool *expired)
{
    input->offset = 0;
    if (input->file)
    {
        input->available = fread(input->chunk, 1, sizeof(input->chunk), input->file);
        input->closed = input->available == 0;
        return input->available != 0;
    }
    input->available = 0;
    if (!input->reading)
    {
        if (uv_read_start((uv_stream_t *)&input->pipe, allocate_chunk, receive_chunk))
        {
            input->closed = true;
            return false;
        }
        input->reading = true;
    }
    do
    {
        uv_run(&input->loop, wait ? UV_RUN_ONCE : UV_RUN_NOWAIT);
    } while (wait && !input->available && !input->closed && !(expired && *expired));
    return input->available && !(expired && *expired);
}

static bool parse_header_line(DebugInput *input)
{
    const char *line = input->header + input->line_start;
    size_t length = input->header_size - input->line_start - 1;
    if (length && line[length - 1] == '\r')
    {
        --length;
    }
    input->line_start = input->header_size;
    if (!length)
    {
        input->body = input->body_size ? malloc(input->body_size) : NULL;
        return input->body != NULL;
    }
    static const char field[] = "Content-Length: ";
    if (length < sizeof(field) - 1 || memcmp(line, field, sizeof(field) - 1))
    {
        return true;
    }
    if (input->body_size)
    {
        return false;
    }
    size_t size = 0;
    for (size_t i = sizeof(field) - 1; i < length; ++i)
    {
        if (line[i] < '0' || line[i] > '9' || size > (FRAME_LIMIT - (line[i] - '0')) / 10u)
        {
            return false;
        }
        size = size * 10 + (line[i] - '0');
    }
    input->body_size = size;
    return size != 0;
}

yyjson_doc *debug_input_read(DebugInput *input, bool wait, const bool *expired)
{
    // Running code services at most one chunk from the OS per instruction.
    bool refill = true;
    while (!input->closed && !(expired && *expired))
    {
        if (input->offset == input->available)
        {
            if ((!wait && !refill) || !read_chunk(input, wait, expired))
            {
                return NULL;
            }
            refill = false;
        }
        const char *bytes = input->chunk + input->offset;
        size_t count = input->available - input->offset;
        if (!input->body)
        {
            const char *end = memchr(bytes, '\n', count);
            count = end ? (size_t)(end - bytes) + 1 : count;
            if (count > sizeof(input->header) - input->header_size)
            {
                input->closed = true;
                return NULL;
            }
            memcpy(input->header + input->header_size, bytes, count);
            input->header_size += count;
            input->offset += count;
            if (end && !parse_header_line(input))
            {
                input->closed = true;
            }
            continue;
        }
        size_t remaining = input->body_size - input->body_used;
        if (count > remaining)
        {
            count = remaining;
        }
        memcpy(input->body + input->body_used, bytes, count);
        input->body_used += count;
        input->offset += count;
        if (input->body_used == input->body_size)
        {
            yyjson_doc *doc = yyjson_read(input->body, input->body_size, 0);
            free(input->body);
            input->body = NULL;
            input->header_size = input->line_start = input->body_size = input->body_used = 0;
            input->closed = !doc;
            return doc;
        }
    }
    return NULL;
}

void debug_input_close(DebugInput *input)
{
    free(input->body);
    if (input->file)
    {
        fclose(input->file);
    }
    else
    {
        uv_close((uv_handle_t *)&input->pipe, NULL);
    }
    uv_run(&input->loop, UV_RUN_DEFAULT);
    uv_loop_close(&input->loop);
}
