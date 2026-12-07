#include "files.h"
#include "diagnostic.h"
#include "debug_output.h"
#include "project.h"
#include "debug_watch.h"
#include <errno.h>
#include <uv.h>
#include <yyjson.h>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#include <windows.h>
#else
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <unistd.h>
#endif

typedef struct
{
    uint32_t line;
    size_t id;
    bool verified;
} Breakpoint;

typedef struct BreakpointSource
{
    struct BreakpointSource *next;
    char *path;
    Breakpoint *items;
    size_t count;
    bool checked;
} BreakpointSource;

typedef enum
{
    CONTINUE,
    STEP_IN,
    STEP_OVER,
    STEP_OUT,
    PAUSE,
    ENTRY
} Step;

typedef struct
{
    FILE *wire;
    DebugOutput *native_output;
    uint64_t next_output_flush;
    AtomVM *vm;
    AtomProgram *program;
    yyjson_doc *launch, *disconnect;
    AtomModulePaths paths;
    const char **args;
    size_t explicit_paths, seq, breakpoint_id;
    BreakpointSource *sources;
    const ProgramData *last_program;
    BreakpointSource *last_source;
    Frame *stopped, *origin;
    const AtomDiagnostic *exception;
    AtomValue *references;
    size_t reference_count, reference_capacity;
    uint32_t origin_line;
    size_t origin_depth;
    Step step;
    bool active, done, configured, no_debug, break_on_error;
    bool input_closed, output_failed;
    bool zero_based_lines, zero_based_columns;
} Debugger;

typedef struct
{
    uv_loop_t loop;
    uv_timer_t timer;
    uv_pipe_t input, output;
    char buffer[4096];
    size_t offset, length;
    bool expired, eof, writing, written;
} DebugShutdown;

enum
{
    CAPTURE_REFERENCES = 1 << 20,
    COLLECTION_REFERENCES = 2 << 20,
    MAX_DEBUG_REFERENCES = 10000
};

static const char *string_field(yyjson_val *obj, const char *key)
{
    yyjson_val *value = yyjson_obj_get(obj, key);
    const char *text = yyjson_get_str(value);
    return text && strlen(text) == yyjson_get_len(value) ? text : NULL;
}

static yyjson_mut_doc *message(Debugger *d, const char *type, yyjson_mut_val **root)
{
    yyjson_mut_doc *doc = yyjson_mut_doc_new(NULL);
    *root = yyjson_mut_obj(doc);
    if (*root)
    {
        yyjson_mut_doc_set_root(doc, *root);
        yyjson_mut_obj_add_uint(doc, *root, "seq", ++d->seq);
        yyjson_mut_obj_add_str(doc, *root, "type", type);
    }
    return doc;
}

static char *encode_message(yyjson_mut_doc *doc, size_t *length)
{
    char *json = yyjson_mut_write_opts(
        doc, YYJSON_WRITE_ALLOW_INVALID_UNICODE | YYJSON_WRITE_ESCAPE_UNICODE, NULL, length, NULL);
    yyjson_mut_doc_free(doc);
    return json;
}

static bool write_message(Debugger *d, yyjson_mut_doc *doc)
{
    size_t length;
    char *json = encode_message(doc, &length);
    if (d->output_failed || !json || fprintf(d->wire, "Content-Length: %zu\r\n\r\n", length) < 0 ||
        fwrite(json, 1, length, d->wire) != length || fflush(d->wire))
    {
        d->done = true;
        d->output_failed = true;
    }
    free(json);
    return !d->output_failed;
}

static yyjson_mut_doc *response(Debugger *d, yyjson_val *request, const char *error, yyjson_mut_val **body)
{
    yyjson_mut_val *root;
    yyjson_mut_doc *doc = message(d, "response", &root);
    yyjson_mut_obj_add_uint(doc, root, "request_seq", yyjson_get_uint(yyjson_obj_get(request, "seq")));
    yyjson_mut_obj_add_str(doc, root, "command", string_field(request, "command"));
    yyjson_mut_obj_add_bool(doc, root, "success", error == NULL);
    if (error)
    {
        yyjson_mut_obj_add_str(doc, root, "message", error);
    }
    if (body)
    {
        *body = yyjson_mut_obj_add_obj(doc, root, "body");
    }
    return doc;
}

static yyjson_mut_doc *event(Debugger *d, const char *name, yyjson_mut_val **body)
{
    yyjson_mut_val *root;
    yyjson_mut_doc *doc = message(d, "event", &root);
    yyjson_mut_obj_add_str(doc, root, "event", name);
    if (body)
    {
        *body = yyjson_mut_obj_add_obj(doc, root, "body");
    }
    return doc;
}

static uint64_t diagnostic_column(const AtomDiagnostic *diagnostic)
{
    FILE *source = file_open_read(diagnostic->filename);
    if (!source)
    {
        return 0;
    }
    uint32_t line = 1, column = 1;
    uint64_t utf16 = 1;
    int byte;
    while (line < diagnostic->line && (byte = fgetc(source)) != EOF)
    {
        line += byte == '\n';
    }
    if (line == diagnostic->line)
    {
        // Atom columns count Unicode code points. DAP columns count UTF-16 code units.
        while (column < diagnostic->column && (byte = fgetc(source)) != EOF && byte != '\n')
        {
            if ((byte & 0xc0) != 0x80)
            {
                ++column;
                utf16 += byte >= 0xf0 && byte <= 0xf4 ? 2 : 1;
            }
        }
    }
    fclose(source);
    return line == diagnostic->line && column == diagnostic->column ? utf16 : 0;
}

static yyjson_mut_doc *output_event(
    Debugger *d, const char *category, const char *bytes, size_t length, const AtomDiagnostic *diagnostic)
{
    yyjson_mut_val *body;
    yyjson_mut_doc *doc = event(d, "output", &body);
    yyjson_mut_obj_add_str(doc, body, "category", category);
    yyjson_mut_obj_add_strn(doc, body, "output", bytes, length);
    if (diagnostic && diagnostic->filename && *diagnostic->filename)
    {
        yyjson_mut_val *source = yyjson_mut_obj_add_obj(doc, body, "source");
        yyjson_mut_obj_add_str(doc, source, "path", diagnostic->filename);
        if (diagnostic->line)
        {
            yyjson_mut_obj_add_uint(doc, body, "line", diagnostic->line - d->zero_based_lines);
            uint64_t column = diagnostic->column ? diagnostic_column(diagnostic) : 0;
            if (column)
            {
                yyjson_mut_obj_add_uint(doc, body, "column", column - d->zero_based_columns);
            }
        }
    }
    return doc;
}

static bool
output(Debugger *d, const char *category, const char *bytes, size_t length, const AtomDiagnostic *diagnostic)
{
    return write_message(d, output_event(d, category, bytes, length, diagnostic)) && !d->done;
}

static bool write_shutdown_message(DebugShutdown *shutdown, Debugger *d, yyjson_mut_doc *doc);
static bool write_native_batch(Debugger *d, const DebugOutputBuffer buffers[DEBUG_OUTPUT_STREAMS]);

static bool forward_output(Debugger *d, DebugShutdown *shutdown, yyjson_mut_doc *doc)
{
    return shutdown ? write_shutdown_message(shutdown, d, doc) : write_message(d, doc);
}

static bool forward_native_output(Debugger *d,
                                  DebugShutdown *shutdown,
                                  const DebugOutputBuffer buffers[DEBUG_OUTPUT_STREAMS])
{
    static const char *const categories[] = { "stdout", "stderr" };
    for (size_t i = 0; i < DEBUG_OUTPUT_STREAMS; ++i)
    {
        const DebugOutputBuffer *buffer = &buffers[i];
        if (buffer->length &&
            !forward_output(d, shutdown, output_event(d, categories[i], buffer->bytes, buffer->length, NULL)))
        {
            return false;
        }
        if (buffer->dropped)
        {
            char message[128];
            int length = snprintf(message,
                                  sizeof(message),
                                  "Atom debugger dropped %zu bytes of native %s output.\n",
                                  buffer->dropped,
                                  categories[i]);
            if (length > 0 &&
                !forward_output(d, shutdown, output_event(d, "console", message, (size_t)length, NULL)))
            {
                return false;
            }
        }
    }
    return true;
}

static void flush_native_output(Debugger *d)
{
    DebugOutputBuffer buffers[DEBUG_OUTPUT_STREAMS];
    debug_output_take(d->native_output, buffers);
    if ((buffers[0].length || buffers[0].dropped || buffers[1].length || buffers[1].dropped) &&
        !write_native_batch(d, buffers))
    {
        // A timed-out write may have delivered part of a frame. Stop using this transport.
        d->output_failed = d->done = true;
    }
}

static void check_native_output(Debugger *d)
{
    if (debug_output_pending(d->native_output))
    {
        uint64_t now = uv_hrtime();
        if (now >= d->next_output_flush)
        {
            d->next_output_flush = now + 16 * 1000 * 1000;
            flush_native_output(d);
        }
    }
}

static bool print_output(void *context, const char *bytes, size_t length)
{
    Debugger *d = context;
    check_native_output(d);
    return output(d, "stdout", bytes, length, NULL);
}

static void report_diagnostic(Debugger *d, const AtomDiagnostic *diagnostic)
{
    Buffer summary = { 0 };
    if (cli_diagnostic_summary(&summary, diagnostic) && buf_write(&summary, "\n", 1))
    {
        output(d, "stderr", summary.data, summary.length, diagnostic);
    }
    else
    {
        const char *message = diagnostic->message ? diagnostic->message : "Atom execution failed.";
        output(d, "stderr", message, strlen(message), diagnostic);
        output(d, "stderr", "\n", 1, NULL);
    }
    mem_free(summary.data);
    if (diagnostic->trace)
    {
        output(d, "stderr", diagnostic->trace, strlen(diagnostic->trace), NULL);
    }
}

static bool input_ready(void)
{
#ifdef _WIN32
    DWORD available = 0;
    HANDLE pipe = (HANDLE)_get_osfhandle(_fileno(stdin));
    if (PeekNamedPipe(pipe, NULL, 0, NULL, &available, NULL))
    {
        return available != 0;
    }
    DWORD error = GetLastError();
    return error == ERROR_BROKEN_PIPE || error == ERROR_PIPE_NOT_CONNECTED;
#else
    struct pollfd input = { STDIN_FILENO, POLLIN, 0 };
    return poll(&input, 1, 0) > 0;
#endif
}

static void reserve_shutdown_input(uv_handle_t *handle, size_t size, uv_buf_t *buf)
{
    (void)size;
    DebugShutdown *shutdown = handle->data;
    *buf = uv_buf_init(shutdown->buffer, sizeof(shutdown->buffer));
}

static void receive_shutdown_input(uv_stream_t *stream, ssize_t count, const uv_buf_t *buf)
{
    (void)buf;
    DebugShutdown *shutdown = stream->data;
    if (count)
    {
        uv_read_stop(stream);
        shutdown->eof = count < 0;
        shutdown->length = count > 0 ? (size_t)count : 0;
    }
}

static bool read_shutdown_bytes(DebugShutdown *shutdown, char *bytes, size_t length)
{
    while (length && !shutdown->expired && !shutdown->eof)
    {
        if (shutdown->offset == shutdown->length)
        {
            shutdown->offset = shutdown->length = 0;
            if (uv_read_start((uv_stream_t *)&shutdown->input, reserve_shutdown_input, receive_shutdown_input))
            {
                return false;
            }
            while (!shutdown->length && !shutdown->eof && !shutdown->expired)
            {
                uv_run(&shutdown->loop, UV_RUN_ONCE);
            }
            continue;
        }
        size_t available = shutdown->length - shutdown->offset;
        size_t count = available < length ? available : length;
        memcpy(bytes, shutdown->buffer + shutdown->offset, count);
        shutdown->offset += count;
        bytes += count;
        length -= count;
    }
    return length == 0;
}

static bool read_header(DebugShutdown *shutdown, char *line, size_t capacity)
{
    if (!shutdown)
    {
        return fgets(line, (int)capacity, stdin) && strchr(line, '\n');
    }
    for (size_t i = 0; i + 1 < capacity && read_shutdown_bytes(shutdown, line + i, 1); ++i)
    {
        if (line[i] == '\n')
        {
            line[i + 1] = 0;
            return true;
        }
    }
    return false;
}

static yyjson_doc *read_request(DebugShutdown *shutdown)
{
    enum
    {
        FRAME_LIMIT = 16 * 1024 * 1024
    };
    char header[256];
    size_t length = 0;
    while (read_header(shutdown, header, sizeof(header)))
    {
        if (!strcmp(header, "\r\n") || !strcmp(header, "\n"))
        {
            if (!length)
            {
                break;
            }
            char *bytes = malloc(length);
            if (!bytes)
            {
                break;
            }
            bool complete = shutdown ? read_shutdown_bytes(shutdown, bytes, length)
                                     : fread(bytes, 1, length, stdin) == length;
            yyjson_doc *doc = complete ? yyjson_read(bytes, length, 0) : NULL;
            free(bytes);
            return doc;
        }
        if (!strncmp(header, "Content-Length: ", 16))
        {
            char *end;
            const char *number = header + 16;
            errno = 0;
            unsigned long parsed = strtoul(number, &end, 10);
            if (length || errno || number == end || (*end != '\r' && *end != '\n') || !parsed ||
                parsed > FRAME_LIMIT)
            {
                break;
            }
            length = (size_t)parsed;
        }
    }
    return NULL;
}

static size_t frame_depth(const Frame *frame)
{
    size_t depth = 0;
    for (; frame; frame = frame->caller)
    {
        ++depth;
    }
    return depth;
}

static Frame *frame_at(Debugger *d, uint64_t id)
{
    Frame *frame = d->stopped;
    for (; frame && id > 1; --id)
    {
        frame = frame->caller;
    }
    return id == 1 ? frame : NULL;
}

static void stack_trace(Debugger *d, yyjson_val *args, yyjson_mut_doc *doc, yyjson_mut_val *body)
{
    yyjson_mut_val *frames = yyjson_mut_obj_add_arr(doc, body, "stackFrames");
    uint64_t skip = yyjson_get_uint(yyjson_obj_get(args, "startFrame"));
    uint64_t levels = yyjson_get_uint(yyjson_obj_get(args, "levels"));
    size_t depth = 0, emitted = 0;
    for (Frame *frame = d->stopped; frame; frame = frame->caller)
    {
        ++depth;
        if (depth <= skip || (levels && emitted >= levels))
        {
            continue;
        }
        ++emitted;
        const Prototype *proto = frame->function->prototype;
        size_t pc = depth == 1 && !d->exception ? frame->pc : frame->current;
        Location location = proto->locations[pc];
        yyjson_mut_val *item = yyjson_mut_arr_add_obj(doc, frames);
        yyjson_mut_obj_add_uint(doc, item, "id", depth);
        yyjson_mut_obj_add_str(doc, item, "name", proto->name);
        yyjson_mut_obj_add_uint(doc, item, "line", location.line);
        yyjson_mut_obj_add_uint(doc, item, "column", location.column);
        yyjson_mut_val *source = yyjson_mut_obj_add_obj(doc, item, "source");
        yyjson_mut_obj_add_str(doc, source, "path", frame->function->program->filename);
    }
    yyjson_mut_obj_add_uint(doc, body, "totalFrames", depth);
}

static size_t collection_reference(Debugger *d, AtomValue value)
{
    if (!value_table(value) || !table_count(value) || d->reference_count == MAX_DEBUG_REFERENCES ||
        !mem_grow((void **)&d->references,
                  &d->reference_capacity,
                  d->reference_count + 1,
                  sizeof(*d->references),
                  false))
    {
        return 0;
    }
    d->references[d->reference_count] = value;
    return COLLECTION_REFERENCES + ++d->reference_count;
}

static void variable(
    Debugger *d, yyjson_mut_doc *doc, yyjson_mut_val *items, const char *name, size_t length, AtomValue value)
{
    yyjson_mut_val *item = yyjson_mut_arr_add_obj(doc, items);
    yyjson_mut_obj_add_strncpy(doc, item, "name", name, length);
    yyjson_mut_obj_add_uint(doc, item, "variablesReference", collection_reference(d, value));
    yyjson_mut_obj_add_str(doc, item, "type", value_name(value));
    Buffer preview = { 0 };
    if (debug_preview(value, &preview) == ATOM_OK)
    {
        yyjson_mut_obj_add_strncpy(doc, item, "value", preview.data ? preview.data : "", preview.length);
    }
    else
    {
        yyjson_mut_obj_add_str(doc, item, "value", "<unavailable>");
    }
    mem_free(preview.data);
}

static void variables(Debugger *d, yyjson_val *args, yyjson_mut_doc *doc, yyjson_mut_val *body)
{
    yyjson_mut_val *items = yyjson_mut_obj_add_arr(doc, body, "variables");
    uint64_t id = yyjson_get_uint(yyjson_obj_get(args, "variablesReference"));
    uint64_t skip = yyjson_get_uint(yyjson_obj_get(args, "start"));
    uint64_t count = yyjson_get_uint(yyjson_obj_get(args, "count"));
    if (!count)
    {
        count = UINT64_MAX;
    }
    if (id > COLLECTION_REFERENCES && id - COLLECTION_REFERENCES <= d->reference_count)
    {
        AtomValue collection = d->references[id - COLLECTION_REFERENCES - 1], key, value;
        size_t cursor = 0;
        while (count && table_next(collection, &cursor, &key, &value))
        {
            if (skip)
            {
                --skip;
                continue;
            }
            Buffer name = { 0 };
            if (debug_preview(key, &name) == ATOM_OK)
            {
                variable(d, doc, items, name.data ? name.data : "", name.length, value);
            }
            mem_free(name.data);
            --count;
        }
        return;
    }
    bool captures = id > CAPTURE_REFERENCES;
    Frame *frame = frame_at(d, captures ? id - CAPTURE_REFERENCES : id);
    if (!frame)
    {
        return;
    }
    const Prototype *proto = frame->function->prototype;
    for (size_t i = 0; count && i < proto->debug_binding_count; ++i)
    {
        DebugBinding binding = proto->debug_bindings[i];
        if ((binding.kind == DEBUG_CAPTURE) != captures)
        {
            continue;
        }
        if (skip)
        {
            --skip;
            continue;
        }
        variable(d, doc, items, binding.name, strlen(binding.name), debug_binding_value(frame, binding));
        --count;
    }
}

static BreakpointSource *find_source(Debugger *d, const char *filename)
{
    for (BreakpointSource *source = d->sources; source; source = source->next)
    {
        if (file_same_path(source->path, filename))
        {
            return source;
        }
    }
    return NULL;
}

static void breakpoint_fields(yyjson_mut_doc *doc, yyjson_mut_val *item, Breakpoint point)
{
    yyjson_mut_obj_add_uint(doc, item, "id", point.id);
    yyjson_mut_obj_add_uint(doc, item, "line", point.line);
    yyjson_mut_obj_add_bool(doc, item, "verified", point.verified);
}

static void verify_breakpoints(Debugger *d, BreakpointSource *source, const ProgramData *program, bool announce)
{
    source->checked = true;
    for (size_t i = 0; i < source->count; ++i)
    {
        Breakpoint *point = &source->items[i];
        if (!point->line)
        {
            continue;
        }
        for (size_t f = 0; f < program->count && !point->verified; ++f)
        {
            const Prototype *proto = program->functions[f];
            for (size_t pc = 0; pc < proto->length; ++pc)
            {
                if (proto->locations[pc].line == point->line)
                {
                    point->verified = true;
                    break;
                }
            }
        }
        if (announce && point->verified)
        {
            yyjson_mut_val *body;
            yyjson_mut_doc *doc = event(d, "breakpoint", &body);
            yyjson_mut_obj_add_str(doc, body, "reason", "changed");
            breakpoint_fields(doc, yyjson_mut_obj_add_obj(doc, body, "breakpoint"), *point);
            write_message(d, doc);
        }
    }
}

static void set_breakpoints(Debugger *d, yyjson_val *request, yyjson_val *args)
{
    const char *path = string_field(yyjson_obj_get(args, "source"), "path");
    char *canonical = path ? atom_file_canonical(path) : NULL;
    yyjson_val *requested = yyjson_obj_get(args, "breakpoints");
    size_t count = yyjson_arr_size(requested);
    Breakpoint *items = count ? calloc(count, sizeof(*items)) : NULL;
    if (!canonical || (count && !items))
    {
        write_message(d, response(d, request, "Cannot read breakpoint source.", NULL));
        free(canonical);
        free(items);
        return;
    }
    BreakpointSource *source = find_source(d, canonical);
    if (!source)
    {
        source = calloc(1, sizeof(*source));
        if (!source)
        {
            write_message(d, response(d, request, "Cannot allocate breakpoints.", NULL));
            free(canonical);
            free(items);
            return;
        }
        source->path = canonical;
        source->next = d->sources;
        d->sources = source;
    }
    else
    {
        free(canonical);
    }
    free(source->items);
    source->items = items;
    source->count = count;
    source->checked = false;
    for (size_t i = 0; i < count; ++i)
    {
        uint64_t line = yyjson_get_uint(yyjson_obj_get(yyjson_arr_get(requested, i), "line"));
        items[i] = (Breakpoint){ .id = ++d->breakpoint_id, .line = line <= UINT32_MAX ? (uint32_t)line : 0 };
    }
    const ProgramData *program = d->program ? d->program->data : NULL;
    if (program && file_same_path(source->path, program->filename))
    {
        verify_breakpoints(d, source, program, false);
    }
    else
    {
        for (Frame *frame = d->stopped; frame; frame = frame->caller)
        {
            program = frame->function->program;
            if (file_same_path(source->path, program->filename))
            {
                verify_breakpoints(d, source, program, false);
                break;
            }
        }
    }
    yyjson_mut_val *body;
    yyjson_mut_doc *doc = response(d, request, NULL, &body);
    d->last_program = NULL;
    yyjson_mut_val *points = yyjson_mut_obj_add_arr(doc, body, "breakpoints");
    for (size_t i = 0; i < count; ++i)
    {
        breakpoint_fields(doc, yyjson_mut_arr_add_obj(doc, points), items[i]);
    }
    write_message(d, doc);
}

static bool handle(Debugger *d);

static void stop(Debugger *d, Frame *frame, const char *reason, size_t breakpoint)
{
    check_native_output(d);
    d->stopped = frame;
    d->step = CONTINUE;
    yyjson_mut_val *body;
    yyjson_mut_doc *doc = event(d, "stopped", &body);
    yyjson_mut_obj_add_str(doc, body, "reason", reason);
    yyjson_mut_obj_add_uint(doc, body, "threadId", 1);
    yyjson_mut_obj_add_bool(doc, body, "allThreadsStopped", true);
    if (d->exception && d->exception->message)
    {
        yyjson_mut_obj_add_str(doc, body, "text", d->exception->message);
    }
    if (breakpoint)
    {
        yyjson_mut_arr_append(yyjson_mut_obj_add_arr(doc, body, "hitBreakpointIds"),
                              yyjson_mut_uint(doc, breakpoint));
    }
    write_message(d, doc);
    while (d->stopped && !d->done)
    {
        handle(d);
    }
    mem_free(d->references);
    d->references = NULL;
    d->reference_count = d->reference_capacity = 0;
}

static void at_error(void *context, Frame *frame, const AtomDiagnostic *diagnostic)
{
    Debugger *d = context;
    if (d->break_on_error && !d->done && frame)
    {
        d->exception = diagnostic;
        stop(d, frame, "exception", 0);
        d->exception = NULL;
    }
}

static bool at_instruction(void *context, Frame *frame)
{
    Debugger *d = context;
    while (!d->done && input_ready() && handle(d))
    {
    }
    if (d->done)
    {
        return false;
    }
    check_native_output(d);
    const ProgramData *program = frame->function->program;
    const Prototype *proto = frame->function->prototype;
    uint32_t line = proto->locations[frame->pc].line;
    bool new_line = frame->pc <= frame->current || line != proto->locations[frame->current].line;
    if (d->last_program != program)
    {
        d->last_program = program;
        d->last_source = find_source(d, program->filename);
    }
    BreakpointSource *source = d->last_source;
    size_t breakpoint = 0;
    if (source)
    {
        if (!source->checked)
        {
            verify_breakpoints(d, source, program, true);
        }
        for (size_t i = 0; new_line && i < source->count; ++i)
        {
            if (source->items[i].verified && source->items[i].line == line)
            {
                breakpoint = source->items[i].id;
                break;
            }
        }
    }
    const char *reason = NULL;
    if (breakpoint)
    {
        reason = "breakpoint";
    }
    else if (d->step == ENTRY || d->step == PAUSE)
    {
        reason = d->step == ENTRY ? "entry" : "pause";
    }
    else if (d->step == STEP_IN)
    {
        if (frame != d->origin || line != d->origin_line || new_line)
        {
            reason = "step";
        }
    }
    else if (d->step == STEP_OVER || d->step == STEP_OUT)
    {
        size_t depth = frame_depth(frame);
        if (depth < d->origin_depth || (d->step == STEP_OVER && depth == d->origin_depth &&
                                        (frame != d->origin || line != d->origin_line || new_line)))
        {
            reason = "step";
        }
    }
    if (reason)
    {
        stop(d, frame, reason, breakpoint);
    }
    return !d->done;
}

static const char *launch(Debugger *d, yyjson_val *args, Buffer *summary)
{
    const char *program = string_field(args, "program");
    yyjson_val *arguments = yyjson_obj_get(args, "args"), *module_paths = yyjson_obj_get(args, "modulePaths");
    size_t count = yyjson_arr_size(arguments), dirs = yyjson_arr_size(module_paths);
    d->args = count ? calloc(count, sizeof(*d->args)) : NULL;
    const char **directories = dirs ? calloc(dirs, sizeof(*directories)) : NULL;
    d->paths.directories = directories;
    d->paths.count = dirs;
    d->explicit_paths = dirs;
    if (!program || (count && !d->args) || (dirs && !d->paths.directories))
    {
        return "Cannot initialize debug launch.";
    }
    for (size_t i = 0; i < count; ++i)
    {
        d->args[i] = yyjson_get_str(yyjson_arr_get(arguments, i));
        if (!d->args[i])
        {
            return "Debug arguments must be strings.";
        }
    }
    for (size_t i = 0; i < dirs; ++i)
    {
        directories[i] = yyjson_get_str(yyjson_arr_get(module_paths, i));
        if (!directories[i])
        {
            return "Debug module paths must be strings.";
        }
    }
    const char *project = string_field(args, "project");
    if (project && !project_load(project, &d->paths, &d->explicit_paths))
    {
        return "Cannot load the Atom project configuration.";
    }
    AtomConfig config = { .write = print_output,
                          .write_context = d,
                          .load_module = atom_path_module_load,
                          .release_module = atom_file_module_release,
                          .module_context = &d->paths,
                          .share_loaders_with_workers = true,
                          .allow_ffi = true,
                          .allow_files = true,
                          .allow_process = true,
                          .allow_network = true,
                          .argc = count,
                          .argv = d->args };
    d->vm = atom_vm_new(&config);
    if (!d->vm)
    {
        return "Cannot initialize the Atom VM.";
    }
    d->no_debug = yyjson_get_bool(yyjson_obj_get(args, "noDebug"));
    d->vm->debug_step = d->no_debug ? NULL : at_instruction;
    d->vm->debug_error = d->no_debug ? NULL : at_error;
    d->vm->debug_context = d;
    d->step = yyjson_get_bool(yyjson_obj_get(args, "stopOnEntry")) ? ENTRY : CONTINUE;
    char *file = atom_file_canonical(program), *bytes = NULL;
    size_t length;
    if (!file || !atom_file_read(file, &bytes, &length))
    {
        free(file);
        return "Cannot open the Atom source file.";
    }
    AtomSource source = { file, bytes, length };
    AtomStatus status = atom_compile(d->vm, &source, &d->program);
    free(bytes);
    free(file);
    if (status == ATOM_OK)
    {
        return NULL;
    }
    const AtomDiagnostic *diagnostic = atom_diagnostic(d->vm);
    return cli_diagnostic_summary(summary, diagnostic) ? summary->data : diagnostic->message;
}

static bool handle(Debugger *d)
{
    yyjson_doc *input = read_request(NULL);
    yyjson_val *request = yyjson_doc_get_root(input);
    const char *command = string_field(request, "command");
    if (!command)
    {
        yyjson_doc_free(input);
        d->input_closed = true;
        d->done = true;
        return false;
    }
    yyjson_val *args = yyjson_obj_get(request, "arguments");
    yyjson_mut_val *body;
    yyjson_mut_doc *doc;
    const char *error = NULL;
    if (!strcmp(command, "initialize"))
    {
        d->zero_based_lines = yyjson_is_false(yyjson_obj_get(args, "linesStartAt1"));
        d->zero_based_columns = yyjson_is_false(yyjson_obj_get(args, "columnsStartAt1"));
        doc = response(d, request, NULL, &body);
        yyjson_mut_obj_add_bool(doc, body, "supportsConfigurationDoneRequest", true);
        yyjson_mut_obj_add_bool(doc, body, "supportsTerminateRequest", true);
        yyjson_mut_obj_add_bool(doc, body, "supportsExceptionInfoRequest", true);
        yyjson_mut_obj_add_bool(doc, body, "supportsEvaluateForHovers", true);
        yyjson_mut_val *filters = yyjson_mut_obj_add_arr(doc, body, "exceptionBreakpointFilters");
        yyjson_mut_val *filter = yyjson_mut_arr_add_obj(doc, filters);
        yyjson_mut_obj_add_str(doc, filter, "filter", "uncaught");
        yyjson_mut_obj_add_str(doc, filter, "label", "Uncaught runtime errors");
        yyjson_mut_obj_add_bool(doc, filter, "default", true);
        write_message(d, doc);
    }
    else if (!strcmp(command, "launch") && !d->launch)
    {
        d->launch = input;
        Buffer summary = { 0 };
        error = launch(d, args, &summary);
        if (!d->program && !error)
        {
            error = "Cannot compile the Atom source file.";
        }
        write_message(d, response(d, request, error, NULL));
        mem_free(summary.data);
        if (error)
        {
            d->done = true;
        }
        else
        {
            write_message(d, event(d, "initialized", NULL));
        }
        input = NULL;
    }
    else if (!strcmp(command, "configurationDone") && d->program && !d->active)
    {
        write_message(d, response(d, request, NULL, NULL));
        d->configured = true;
    }
    else if (!strcmp(command, "setBreakpoints"))
    {
        set_breakpoints(d, request, args);
    }
    else if (!strcmp(command, "setExceptionBreakpoints"))
    {
        yyjson_val *filters = yyjson_obj_get(args, "filters");
        d->break_on_error = false;
        for (size_t i = 0; i < yyjson_arr_size(filters); ++i)
        {
            d->break_on_error |= yyjson_equals_str(yyjson_arr_get(filters, i), "uncaught");
        }
        write_message(d, response(d, request, NULL, NULL));
    }
    else if (!strcmp(command, "exceptionInfo"))
    {
        const AtomDiagnostic *exception = d->exception;
        doc = response(d, request, exception ? NULL : "Atom is not stopped on an exception.", &body);
        if (exception)
        {
            yyjson_mut_obj_add_str(doc, body, "exceptionId", "Atom runtime error");
            yyjson_mut_obj_add_str(doc, body, "description", exception->message);
            yyjson_mut_obj_add_str(doc, body, "breakMode", "unhandled");
            yyjson_mut_val *details = yyjson_mut_obj_add_obj(doc, body, "details");
            if (exception->trace)
            {
                yyjson_mut_obj_add_str(doc, details, "stackTrace", exception->trace);
            }
        }
        write_message(d, doc);
    }
    else if (!strcmp(command, "threads"))
    {
        doc = response(d, request, NULL, &body);
        yyjson_mut_val *thread = yyjson_mut_arr_add_obj(doc, yyjson_mut_obj_add_arr(doc, body, "threads"));
        yyjson_mut_obj_add_uint(doc, thread, "id", 1);
        yyjson_mut_obj_add_str(doc, thread, "name", "Atom program");
        write_message(d, doc);
    }
    else if (!strcmp(command, "stackTrace"))
    {
        doc = response(d, request, NULL, &body);
        stack_trace(d, args, doc, body);
        write_message(d, doc);
    }
    else if (!strcmp(command, "scopes"))
    {
        uint64_t id = yyjson_get_uint(yyjson_obj_get(args, "frameId"));
        doc = response(d, request, NULL, &body);
        yyjson_mut_val *scopes = yyjson_mut_obj_add_arr(doc, body, "scopes");
        Frame *frame = frame_at(d, id);
        if (frame)
        {
            const Prototype *proto = frame->function->prototype;
            yyjson_mut_val *scope = yyjson_mut_arr_add_obj(doc, scopes);
            yyjson_mut_obj_add_str(doc, scope, "name", proto->index ? "Locals" : "Module bindings");
            yyjson_mut_obj_add_uint(doc, scope, "variablesReference", id);
            yyjson_mut_obj_add_bool(doc, scope, "expensive", false);
            if (proto->capture_count)
            {
                scope = yyjson_mut_arr_add_obj(doc, scopes);
                yyjson_mut_obj_add_str(doc, scope, "name", "Closure captures");
                yyjson_mut_obj_add_uint(doc, scope, "variablesReference", CAPTURE_REFERENCES + id);
                yyjson_mut_obj_add_bool(doc, scope, "expensive", false);
            }
        }
        write_message(d, doc);
    }
    else if (!strcmp(command, "variables"))
    {
        doc = response(d, request, NULL, &body);
        variables(d, args, doc, body);
        write_message(d, doc);
    }
    else if (!strcmp(command, "evaluate"))
    {
        uint64_t id = yyjson_get_uint(yyjson_obj_get(args, "frameId"));
        Frame *frame = frame_at(d, id ? id : 1);
        Buffer result = { 0 };
        error = "Select a stopped Atom frame to evaluate an expression.";
        if (frame && debug_watch(frame, string_field(args, "expression"), &result, &error) == ATOM_OK)
        {
            error = NULL;
        }
        doc = response(d, request, error, error ? NULL : &body);
        if (!error)
        {
            yyjson_mut_obj_add_strncpy(doc, body, "result", result.data ? result.data : "", result.length);
            yyjson_mut_obj_add_uint(doc, body, "variablesReference", 0);
        }
        write_message(d, doc);
        mem_free(result.data);
    }
    else if (!strcmp(command, "pause"))
    {
        if (!d->stopped)
        {
            d->step = PAUSE;
        }
        write_message(d, response(d, request, NULL, NULL));
    }
    else if (!strcmp(command, "disconnect"))
    {
        d->disconnect = input;
        input = NULL;
        d->done = true;
    }
    else if (!strcmp(command, "terminate"))
    {
        write_message(d, response(d, request, NULL, NULL));
        d->done = true;
    }
    else
    {
        Step action = !strcmp(command, "continue")  ? CONTINUE
                      : !strcmp(command, "stepIn")  ? STEP_IN
                      : !strcmp(command, "next")    ? STEP_OVER
                      : !strcmp(command, "stepOut") ? STEP_OUT
                                                    : PAUSE;
        if (action == PAUSE || !d->stopped)
        {
            write_message(
                d,
                response(
                    d, request, action == PAUSE ? "Unsupported debug request." : "Atom is running.", NULL));
        }
        else
        {
            d->origin = d->stopped;
            d->origin_depth = frame_depth(d->stopped);
            size_t pc = d->exception ? d->stopped->current : d->stopped->pc;
            d->origin_line = d->stopped->function->prototype->locations[pc].line;
            d->stopped = NULL;
            d->step = action;
            doc = response(d, request, NULL, action == CONTINUE ? &body : NULL);
            if (action == CONTINUE)
            {
                yyjson_mut_obj_add_bool(doc, body, "allThreadsContinued", true);
            }
            write_message(d, doc);
        }
    }
    yyjson_doc_free(input);
    return !d->done;
}

static void expire_shutdown(uv_timer_t *timer)
{
    DebugShutdown *shutdown = timer->data;
    shutdown->expired = true;
}

static void finish_shutdown_write(uv_write_t *request, int status)
{
    DebugShutdown *shutdown = request->data;
    shutdown->writing = false;
    shutdown->written = status == 0;
}

static bool write_shutdown_message(DebugShutdown *shutdown, Debugger *d, yyjson_mut_doc *doc)
{
    if (!uv_is_writable((uv_stream_t *)&shutdown->output))
    {
        return write_message(d, doc);
    }
    size_t length;
    char *json = encode_message(doc, &length);
    if (!json)
    {
        return false;
    }
    char header[64];
    int count = snprintf(header, sizeof(header), "Content-Length: %zu\r\n\r\n", length);
    uv_buf_t buffers[] = { uv_buf_init(header, (unsigned)count), uv_buf_init(json, (unsigned)length) };
    uv_write_t request = { .data = shutdown };
    shutdown->written = false;
    if (uv_write(&request, (uv_stream_t *)&shutdown->output, buffers, 2, finish_shutdown_write) == 0)
    {
        shutdown->writing = true;
        while (shutdown->writing && !shutdown->expired)
        {
            uv_run(&shutdown->loop, UV_RUN_ONCE);
        }
        if (shutdown->writing)
        {
            uv_close((uv_handle_t *)&shutdown->output, NULL);
            uv_run(&shutdown->loop, UV_RUN_DEFAULT);
        }
    }
    free(json);
    return shutdown->written && !shutdown->expired;
}

static bool open_shutdown_pipe(uv_pipe_t *pipe, int fd)
{
    if (uv_guess_handle(fd) != UV_NAMED_PIPE)
    {
        return false;
    }
#ifdef _WIN32
    int copy = _dup(fd);
#else
    int copy = dup(fd);
#endif
    if (copy < 0)
    {
        return false;
    }
    if (uv_pipe_open(pipe, copy) == 0)
    {
        return true;
    }
#ifdef _WIN32
    _close(copy);
#else
    close(copy);
#endif
    return false;
}

static bool write_native_batch(Debugger *d, const DebugOutputBuffer buffers[DEBUG_OUTPUT_STREAMS])
{
#ifdef _WIN32
    int fd = _fileno(d->wire);
#else
    int fd = fileno(d->wire);
    int original_flags = fcntl(fd, F_GETFL);
    if (original_flags < 0)
    {
        return false;
    }
#endif
    if (uv_guess_handle(fd) != UV_NAMED_PIPE)
    {
        return forward_native_output(d, NULL, buffers);
    }
    DebugShutdown transport = { 0 };
    if (uv_loop_init(&transport.loop))
    {
        return false;
    }
    uv_pipe_init(&transport.loop, &transport.output, 0);
    uv_timer_init(&transport.loop, &transport.timer);
    transport.timer.data = &transport;
    uv_timer_start(&transport.timer, expire_shutdown, 1000, 0);
    bool sent = open_shutdown_pipe(&transport.output, fd) && forward_native_output(d, &transport, buffers);
    uv_close((uv_handle_t *)&transport.timer, NULL);
    if (!uv_is_closing((uv_handle_t *)&transport.output))
    {
        uv_close((uv_handle_t *)&transport.output, NULL);
    }
    uv_run(&transport.loop, UV_RUN_DEFAULT);
    uv_loop_close(&transport.loop);
#ifndef _WIN32
    // The duplicate shares descriptor status flags with the synchronous protocol stream.
    if (fcntl(fd, F_SETFL, original_flags) == -1)
    {
        return false;
    }
#endif
    return sent;
}

static void finish_transport(Debugger *d, int exit_code, const DebugOutputBuffer buffers[DEBUG_OUTPUT_STREAMS])
{
    if (d->input_closed || d->output_failed)
    {
        return;
    }
    DebugShutdown shutdown = { 0 };
    if (uv_loop_init(&shutdown.loop))
    {
        return;
    }
    uv_pipe_init(&shutdown.loop, &shutdown.input, 0);
    uv_pipe_init(&shutdown.loop, &shutdown.output, 0);
    uv_timer_init(&shutdown.loop, &shutdown.timer);
    shutdown.input.data = shutdown.timer.data = &shutdown;
#ifdef _WIN32
    bool input = open_shutdown_pipe(&shutdown.input, _fileno(stdin));
    open_shutdown_pipe(&shutdown.output, _fileno(d->wire));
#else
    bool input = open_shutdown_pipe(&shutdown.input, fileno(stdin));
    open_shutdown_pipe(&shutdown.output, fileno(d->wire));
#endif
    // One deadline covers the event, partial requests, and the reply.
    uv_timer_start(&shutdown.timer, expire_shutdown, 1000, 0);
    bool sent = forward_native_output(d, &shutdown, buffers);
    if (sent && exit_code >= 0)
    {
        yyjson_mut_val *body;
        yyjson_mut_doc *doc = event(d, "exited", &body);
        yyjson_mut_obj_add_uint(doc, body, "exitCode", (uint64_t)exit_code);
        sent = write_shutdown_message(&shutdown, d, doc);
    }
    sent = sent && write_shutdown_message(&shutdown, d, event(d, "terminated", NULL));
    if (sent && d->disconnect)
    {
        write_shutdown_message(&shutdown, d, response(d, yyjson_doc_get_root(d->disconnect), NULL, NULL));
    }
    while (sent && input && !d->disconnect && !shutdown.expired)
    {
        yyjson_doc *doc = read_request(&shutdown);
        yyjson_val *request = yyjson_doc_get_root(doc);
        const char *command = string_field(request, "command");
        if (!command)
        {
            yyjson_doc_free(doc);
            break;
        }
        bool disconnect = !strcmp(command, "disconnect");
        sent = write_shutdown_message(
            &shutdown, d, response(d, request, disconnect ? NULL : "The Atom program has terminated.", NULL));
        yyjson_doc_free(doc);
        if (disconnect)
        {
            break;
        }
    }
    uv_close((uv_handle_t *)&shutdown.timer, NULL);
    uv_close((uv_handle_t *)&shutdown.input, NULL);
    if (!uv_is_closing((uv_handle_t *)&shutdown.output))
    {
        uv_close((uv_handle_t *)&shutdown.output, NULL);
    }
    uv_run(&shutdown.loop, UV_RUN_DEFAULT);
    uv_loop_close(&shutdown.loop);
}

int atom_debug(void)
{
    // Reserve the original standard output for DAP. Native code writing to
    // stdout uses the adapter's stderr rather than corrupting protocol frames.
#ifdef _WIN32
    int fd = _dup(_fileno(stdout));
    FILE *wire = fd >= 0 ? _fdopen(fd, "wb") : NULL;
    if (!wire || _setmode(_fileno(stdin), _O_BINARY) == -1 || _setmode(fd, _O_BINARY) == -1 ||
        !SetHandleInformation((HANDLE)_get_osfhandle(fd), HANDLE_FLAG_INHERIT, 0) ||
        _dup2(_fileno(stderr), _fileno(stdout)) == -1 ||
        !SetStdHandle(STD_OUTPUT_HANDLE, (HANDLE)_get_osfhandle(_fileno(stdout))))
#else
    int fd = dup(STDOUT_FILENO);
    FILE *wire = fd >= 0 ? fdopen(fd, "w") : NULL;
    if (!wire || fcntl(fd, F_SETFD, FD_CLOEXEC) == -1 || signal(SIGPIPE, SIG_IGN) == SIG_ERR ||
        dup2(STDERR_FILENO, STDOUT_FILENO) == -1)
#endif
    {
        return 1;
    }
    setvbuf(stdin, NULL, _IONBF, 0);
    Debugger d = { .wire = wire, .native_output = debug_output_open() };
    while (!d.configured && !d.done)
    {
        handle(&d);
    }
    int exit_code = -1;
    if (!d.done)
    {
        d.active = true;
        AtomStatus status = atom_run(d.vm, d.program, NULL);
        if (!d.done)
        {
            if (status != ATOM_OK)
            {
                report_diagnostic(&d, atom_diagnostic(d.vm));
            }
            exit_code = status == ATOM_OK ? 0 : 1;
        }
    }
    atom_program_free(d.program);
    atom_vm_free(d.vm);
    while (d.sources)
    {
        BreakpointSource *source = d.sources;
        d.sources = source->next;
        free(source->path);
        free(source->items);
        free(source);
    }
    project_free(&d.paths, d.explicit_paths);
    yyjson_doc_free(d.launch);
    free(d.args);
    DebugOutputBuffer buffers[DEBUG_OUTPUT_STREAMS];
    debug_output_finish(d.native_output, buffers);
    finish_transport(&d, exit_code, buffers);
    yyjson_doc_free(d.disconnect);
    fclose(wire);
    return 0;
}
