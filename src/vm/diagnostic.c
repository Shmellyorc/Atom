#include "frame.h"
#include <stdarg.h>
#include <stdio.h>

void vm_clear(AtomVM *vm)
{
    vm->diagnostic = (AtomDiagnostic){ 0 };
    vm->raised = atom_null();
    vm->has_raised = false;
}

AtomStatus vm_fail(AtomVM *vm, AtomStatus status, const char *filename, Location loc, const char *format, ...)
{
    if (!vm)
    {
        return status;
    }
    char message[512];
    va_list args;
    va_start(args, format);
    int length = vsnprintf(message, sizeof(message), format, args);
    va_end(args);
    if (length < 0)
    {
        length = 0;
    }
    if ((size_t)length >= sizeof(message))
    {
        length = (int)sizeof(message) - 1;
    }
    char *copy = mem_text(message, (size_t)length);
    if (!filename && vm->frame)
    {
        Frame *frame = vm->frame;
        filename = frame->function->program->filename;
        loc = frame->function->prototype->locations[frame->current];
    }
    vm->diagnostic = (AtomDiagnostic){
        status, filename, loc.line, loc.column, copy ? copy : "memory allocation failed", NULL
    };
    return status;
}

AtomStatus atom_error(AtomVM *vm, const char *message)
{
    return vm_fail(vm, ATOM_RUNTIME_ERROR, NULL, (Location){ 0 }, "%s", message);
}

AtomStatus vm_raise(AtomVM *vm, AtomValue value)
{
    Buffer text = { 0 };
    AtomStatus status = value_repr(value, &text);
    if (status != ATOM_OK)
    {
        return status;
    }
    vm->raised = value;
    vm->has_raised = true;
    return vm_fail(vm, ATOM_RUNTIME_ERROR, NULL, (Location){ 0 }, "thrown: %s", text.data);
}

void vm_trace(AtomVM *vm)
{
    if (vm->diagnostic.trace)
    {
        return;
    }
    Buffer trace = { 0 };
    for (Frame *frame = vm->frame; frame; frame = frame->caller)
    {
        const Prototype *proto = frame->function->prototype;
        Location loc = proto->locations[frame->current];
        if (!buf_format(&trace,
                        "  at %s (%s:%u:%u)\n",
                        proto->name,
                        frame->function->program->filename,
                        loc.line,
                        loc.column))
        {
            return;
        }
    }
    vm->diagnostic.trace = trace.data;
}

void vm_begin(AtomVM *vm)
{
    if (vm->active++ == 0)
    {
        vm_clear(vm);
        vm->remaining = vm->config.instruction_limit;
    }
}

void vm_end(AtomVM *vm, AtomStatus status)
{
    if (--vm->active == 0 && status == ATOM_INTERRUPTED)
    {
        atomic_store_explicit(&vm->interrupted, false, memory_order_relaxed);
    }
}

void atom_interrupt(AtomVM *vm)
{
    if (vm)
    {
        atomic_store_explicit(&vm->interrupted, true, memory_order_release);
    }
}
