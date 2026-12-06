#include "atom.h"
#include <emscripten.h>
#include <stdio.h>
#include <string.h>

enum
{
    SOURCE_CAP = 128 * 1024,
    OUTPUT_CAP = 64 * 1024,
    HEAP_CAP = 32 * 1024 * 1024,
    CALL_CAP = 256,
    INSTRUCTION_CAP = 50000000
};

static struct
{
    char output[OUTPUT_CAP];
    char message[1024];
    char trace[4096];
    size_t length, heap, output_limit;
    uint32_t line, column;
    bool output_limit_hit;
} result;

static bool write_output(void *context, const char *bytes, size_t length)
{
    (void)context;
    if (result.output_limit_hit || length > result.output_limit - result.length)
    {
        result.output_limit_hit = true;
        return false;
    }
    memcpy(result.output + result.length, bytes, length);
    result.length += length;
    return true;
}

static void clear_result(void)
{
    result.length = 0;
    result.heap = 0;
    result.line = 0;
    result.column = 0;
    result.message[0] = '\0';
    result.trace[0] = '\0';
    result.output_limit_hit = false;
}

EMSCRIPTEN_KEEPALIVE
void atom_web_initialize(void)
{
    atom_set_heap_limit(96 * 1024 * 1024);
}

EMSCRIPTEN_KEEPALIVE
int atom_web_run(const char *source,
                 size_t length,
                 uint32_t instructions,
                 uint32_t calls,
                 size_t heap_limit,
                 size_t output_limit)
{
    clear_result();
    if (length > SOURCE_CAP || !instructions || instructions > INSTRUCTION_CAP || !calls || calls > CALL_CAP ||
        !heap_limit || heap_limit > HEAP_CAP || !output_limit || output_limit > OUTPUT_CAP)
    {
        snprintf(result.message, sizeof(result.message), "source or execution limits are out of range");
        return ATOM_LIMIT;
    }
    result.output_limit = output_limit;
    const AtomConfig config = {
        .write = write_output,
        .instruction_limit = instructions,
        .call_limit = calls,
        .heap_limit = heap_limit,
    };
    AtomVM *vm = atom_vm_new(&config);
    if (!vm)
    {
        snprintf(result.message, sizeof(result.message), "could not initialize the VM within its memory limit");
        return ATOM_NO_MEMORY;
    }
    const AtomSource input = { "playground.atom", source, length };
    AtomStatus status = atom_eval(vm, &input, NULL);
    const AtomDiagnostic *diagnostic = atom_diagnostic(vm);
    result.heap = atom_vm_heap_bytes(vm);
    result.line = diagnostic->line;
    result.column = diagnostic->column;
    if (diagnostic->trace)
    {
        snprintf(result.trace, sizeof(result.trace), "%s", diagnostic->trace);
    }
    if (diagnostic->message)
    {
        snprintf(result.message, sizeof(result.message), "%s", diagnostic->message);
    }
    if (result.output_limit_hit)
    {
        snprintf(result.message, sizeof(result.message), "output limit exceeded");
        status = ATOM_LIMIT;
    }
    atom_vm_free(vm);
    return status;
}

EMSCRIPTEN_KEEPALIVE
const char *atom_web_output(void)
{
    return result.output;
}

EMSCRIPTEN_KEEPALIVE
size_t atom_web_output_size(void)
{
    return result.length;
}

EMSCRIPTEN_KEEPALIVE
const char *atom_web_message(void)
{
    return result.message;
}

EMSCRIPTEN_KEEPALIVE
const char *atom_web_trace(void)
{
    return result.trace;
}

EMSCRIPTEN_KEEPALIVE
uint32_t atom_web_line(void)
{
    return result.line;
}

EMSCRIPTEN_KEEPALIVE
uint32_t atom_web_column(void)
{
    return result.column;
}

EMSCRIPTEN_KEEPALIVE
size_t atom_web_heap_bytes(void)
{
    return result.heap;
}
