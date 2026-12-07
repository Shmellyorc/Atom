#include "debug_output.h"
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <uv.h>
#ifdef _WIN32
#include <io.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

typedef struct
{
    uv_pipe_t pipe;
    DebugOutput *output;
    DebugOutputBuffer pending;
    char input[4096];
} OutputStream;

struct DebugOutput
{
    uv_loop_t loop;
    uv_async_t stop;
    uv_timer_t deadline;
    uv_thread_t thread;
    uv_mutex_t mutex;
    OutputStream streams[DEBUG_OUTPUT_STREAMS];
    atomic_bool pending;
    bool stopping;
    int original_stderr;
};

static void fd_close(int fd)
{
#ifdef _WIN32
    _close(fd);
#else
    close(fd);
#endif
}

static int save_stderr(void)
{
#ifdef _WIN32
    int fd = _dup(2);
    if (fd >= 0 && !SetHandleInformation((HANDLE)_get_osfhandle(fd), HANDLE_FLAG_INHERIT, 0))
#else
    int fd = dup(2);
    if (fd >= 0 && fcntl(fd, F_SETFD, FD_CLOEXEC) == -1)
#endif
    {
        fd_close(fd);
        return -1;
    }
    return fd;
}

static bool redirect_output(unsigned stream, int fd)
{
    int target = (int)stream + 1;
#ifdef _WIN32
    if (_dup2(fd, target) == -1)
    {
        return false;
    }
    return SetStdHandle(stream ? STD_ERROR_HANDLE : STD_OUTPUT_HANDLE, (HANDLE)_get_osfhandle(target));
#else
    return dup2(fd, target) != -1;
#endif
}

static void restore_output(DebugOutput *output)
{
    for (unsigned stream = 0; stream < DEBUG_OUTPUT_STREAMS; ++stream)
    {
        if (!redirect_output(stream, output->original_stderr))
        {
            fd_close((int)stream + 1);
        }
    }
    fd_close(output->original_stderr);
}

static void close_streams(DebugOutput *output)
{
    for (size_t i = 0; i < DEBUG_OUTPUT_STREAMS; ++i)
    {
        uv_handle_t *pipe = (uv_handle_t *)&output->streams[i].pipe;
        if (!uv_is_closing(pipe))
        {
            uv_close(pipe, NULL);
        }
    }
    if (!uv_is_closing((uv_handle_t *)&output->deadline))
    {
        uv_close((uv_handle_t *)&output->deadline, NULL);
    }
    if (!uv_is_closing((uv_handle_t *)&output->stop))
    {
        uv_close((uv_handle_t *)&output->stop, NULL);
    }
}

static bool streams_closed(const DebugOutput *output)
{
    for (size_t i = 0; i < DEBUG_OUTPUT_STREAMS; ++i)
    {
        if (!uv_is_closing((const uv_handle_t *)&output->streams[i].pipe))
        {
            return false;
        }
    }
    return true;
}

static void allocate_output(uv_handle_t *handle, size_t suggested, uv_buf_t *buffer)
{
    (void)suggested;
    OutputStream *stream = handle->data;
    *buffer = uv_buf_init(stream->input, sizeof(stream->input));
}

static void receive_output(uv_stream_t *pipe, ssize_t read, const uv_buf_t *buffer)
{
    OutputStream *stream = pipe->data;
    DebugOutput *output = stream->output;
    if (read < 0)
    {
        if (!uv_is_closing((uv_handle_t *)pipe))
        {
            uv_close((uv_handle_t *)pipe, NULL);
        }
        if (output->stopping && streams_closed(output))
        {
            close_streams(output);
        }
    }
    else if (read > 0)
    {
        uv_mutex_lock(&output->mutex);
        DebugOutputBuffer *pending = &stream->pending;
        size_t bytes = (size_t)read, available = sizeof(pending->bytes) - pending->length;
        size_t accepted = bytes < available ? bytes : available;
        memcpy(pending->bytes + pending->length, buffer->base, accepted);
        pending->length += accepted;
        size_t dropped = bytes - accepted;
        pending->dropped += dropped < SIZE_MAX - pending->dropped ? dropped : SIZE_MAX - pending->dropped;
        atomic_store_explicit(&output->pending, true, memory_order_release);
        uv_mutex_unlock(&output->mutex);
    }
}

static void expire_output(uv_timer_t *timer)
{
    close_streams(timer->data);
}

static void stop_output(uv_async_t *stop)
{
    DebugOutput *output = stop->data;
    output->stopping = true;
    if (streams_closed(output))
    {
        close_streams(output);
    }
    else
    {
        // An inherited native writer can keep a capture pipe open after the VM exits.
        uv_timer_start(&output->deadline, expire_output, 100, 0);
    }
}

static void read_output(void *context)
{
    DebugOutput *output = context;
    uv_run(&output->loop, UV_RUN_DEFAULT);
}

static bool open_stream(OutputStream *stream, uv_file *writer)
{
    uv_file pipe[2];
    if (uv_pipe(pipe, UV_NONBLOCK_PIPE, 0))
    {
        return false;
    }
    if (uv_pipe_open(&stream->pipe, pipe[0]))
    {
        fd_close(pipe[0]);
        fd_close(pipe[1]);
        return false;
    }
    *writer = pipe[1];
    return uv_read_start((uv_stream_t *)&stream->pipe, allocate_output, receive_output) == 0;
}

DebugOutput *debug_output_open(void)
{
    DebugOutput *output = calloc(1, sizeof(*output));
    if (!output)
    {
        return NULL;
    }
    output->original_stderr = save_stderr();
    if (output->original_stderr < 0 || uv_loop_init(&output->loop))
    {
        if (output->original_stderr >= 0)
        {
            fd_close(output->original_stderr);
        }
        free(output);
        return NULL;
    }
    if (uv_mutex_init(&output->mutex))
    {
        uv_loop_close(&output->loop);
        fd_close(output->original_stderr);
        free(output);
        return NULL;
    }
    atomic_init(&output->pending, false);
    uv_timer_init(&output->loop, &output->deadline);
    if (uv_async_init(&output->loop, &output->stop, stop_output))
    {
        uv_close((uv_handle_t *)&output->deadline, NULL);
        read_output(output);
        uv_loop_close(&output->loop);
        uv_mutex_destroy(&output->mutex);
        fd_close(output->original_stderr);
        free(output);
        return NULL;
    }
    output->stop.data = output->deadline.data = output;
    uv_file writers[DEBUG_OUTPUT_STREAMS] = { -1, -1 };
    for (size_t i = 0; i < DEBUG_OUTPUT_STREAMS; ++i)
    {
        OutputStream *stream = &output->streams[i];
        uv_pipe_init(&output->loop, &stream->pipe, 0);
        stream->pipe.data = stream;
        stream->output = output;
    }
    bool ready = open_stream(&output->streams[0], &writers[0]) &&
                 open_stream(&output->streams[1], &writers[1]) && redirect_output(0, writers[0]) &&
                 redirect_output(1, writers[1]) && uv_thread_create(&output->thread, read_output, output) == 0;
    for (size_t i = 0; i < DEBUG_OUTPUT_STREAMS; ++i)
    {
        if (writers[i] >= 0)
        {
            fd_close(writers[i]);
        }
    }
    if (!ready)
    {
        restore_output(output);
        close_streams(output);
        read_output(output);
        uv_loop_close(&output->loop);
        uv_mutex_destroy(&output->mutex);
        free(output);
        return NULL;
    }
    setvbuf(stdout, NULL, _IONBF, 0);
    setvbuf(stderr, NULL, _IONBF, 0);
    return output;
}

bool debug_output_pending(const DebugOutput *output)
{
    return output && atomic_load_explicit(&output->pending, memory_order_acquire);
}

static size_t complete_prefix(const char *bytes, size_t length)
{
    if (!length)
    {
        return 0;
    }
    size_t at = length - 1;
    while (at && length - at < 4 && (bytes[at] & 0xc0) == 0x80)
    {
        --at;
    }
    unsigned char lead = (unsigned char)bytes[at];
    if (lead < 0xc2 || lead > 0xf4)
    {
        return length;
    }
    size_t width = lead < 0xe0 ? 2 : lead < 0xf0 ? 3 : 4;
    return width > length - at ? at : length;
}

static void take_output(DebugOutput *output, DebugOutputBuffer buffers[DEBUG_OUTPUT_STREAMS], bool final)
{
    uv_mutex_lock(&output->mutex);
    for (size_t i = 0; i < DEBUG_OUTPUT_STREAMS; ++i)
    {
        DebugOutputBuffer *pending = &output->streams[i].pending;
        size_t length =
            pending->dropped || final ? pending->length : complete_prefix(pending->bytes, pending->length);
        buffers[i].length = length;
        buffers[i].dropped = pending->dropped;
        memcpy(buffers[i].bytes, pending->bytes, length);
        pending->length -= length;
        pending->dropped = 0;
        memmove(pending->bytes, pending->bytes + length, pending->length);
    }
    atomic_store_explicit(&output->pending, false, memory_order_release);
    uv_mutex_unlock(&output->mutex);
}

void debug_output_take(DebugOutput *output, DebugOutputBuffer buffers[DEBUG_OUTPUT_STREAMS])
{
    take_output(output, buffers, false);
}

void debug_output_finish(DebugOutput *output, DebugOutputBuffer buffers[DEBUG_OUTPUT_STREAMS])
{
    if (output)
    {
        fflush(stdout);
        fflush(stderr);
        restore_output(output);
        uv_async_send(&output->stop);
        uv_thread_join(&output->thread);
        uv_loop_close(&output->loop);
        take_output(output, buffers, true);
        uv_mutex_destroy(&output->mutex);
        free(output);
    }
    else
    {
        for (size_t i = 0; i < DEBUG_OUTPUT_STREAMS; ++i)
        {
            buffers[i].length = buffers[i].dropped = 0;
        }
    }
}
