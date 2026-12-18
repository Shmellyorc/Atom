#include "frame.h"
#include <stdarg.h>
#include <stdio.h>

#define VALUE_EXCEPTION ((AtomType)125)

typedef struct
{
    AtomDiagnostic diagnostic;
    AtomValue raised;
    Frame *debug_frames;
    bool has_raised, debug_reported;
} SavedException;

void vm_clear(AtomVM *vm)
{
    vm->diagnostic = (AtomDiagnostic){ 0 };
    vm->raised = atom_null();
    vm->has_raised = false;
    vm->debug_exception_frames = NULL;
    vm->debug_exception_reported = false;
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
    vm->debug_exception_frames = NULL;
    vm->debug_exception_reported = false;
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

AtomStatus vm_save_exception(AtomVM *vm, AtomValue *out)
{
    SavedException *saved = mem_alloc(sizeof(*saved));
    if (!saved)
    {
        return vm_fail(vm, ATOM_NO_MEMORY, NULL, (Location){ 0 }, "memory allocation failed");
    }
    if (vm->diagnostic.status == ATOM_OK)
    {
        atom_error(vm, "runtime error");
    }
    vm_trace(vm);
    *saved = (SavedException){ vm->diagnostic,
                               vm->raised,
                               vm->debug_exception_frames,
                               vm->has_raised,
                               vm->debug_exception_reported };
    *out = value_object(VALUE_EXCEPTION, saved);
    return ATOM_OK;
}

AtomStatus vm_restore_exception(AtomVM *vm, AtomValue value)
{
    if (value.type != VALUE_EXCEPTION)
    {
        return vm_fail(vm, ATOM_BYTECODE_ERROR, NULL, (Location){ 0 }, "no saved exception");
    }
    const SavedException *saved = (const SavedException *)value.as.object;
    vm->diagnostic = saved->diagnostic;
    vm->raised = saved->raised;
    vm->has_raised = saved->has_raised;
    vm->debug_exception_frames = saved->debug_frames;
    vm->debug_exception_reported = saved->debug_reported;
    // Only runtime errors enter the saved exception path.
    return ATOM_RUNTIME_ERROR;
}

static void capture_trace(AtomVM *vm)
{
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

typedef struct
{
    Frame frame;
    size_t binding_count;
    AtomValue bindings[];
} DebugFrame;

size_t vm_debug_binding_count(const Frame *frame)
{
    if (!frame->regs)
    {
        return ((const DebugFrame *)frame)->binding_count;
    }
    return frame->function->prototype->debug_binding_count;
}

AtomValue vm_debug_binding_value(const Frame *frame, size_t index)
{
    if (!frame->regs)
    {
        return ((const DebugFrame *)frame)->bindings[index];
    }
    DebugBinding binding = frame->function->prototype->debug_bindings[index];
    switch (binding.kind)
    {
    case DEBUG_REGISTER:
        return frame->regs[binding.slot];
    case DEBUG_CELL:
        return frame->cells[binding.slot].value;
    case DEBUG_CAPTURE:
        return frame->function->captures[binding.slot]->value;
    case DEBUG_SLOT:
        return frame->binding_slots ? frame->binding_slots[binding.slot] : value_unset();
    }
    return value_unset();
}

static Frame *capture_debug_frames(const Frame *source)
{
    enum
    {
        SNAPSHOT_LIMIT = 1024 * 1024
    };
    // Reserve source frames before spending the remaining budget on named bindings.
    const size_t frame_bytes = sizeof(DebugFrame) + sizeof(Function);
    size_t frame_count = 0;
    for (const Frame *frame = source; frame && frame_count < SNAPSHOT_LIMIT / frame_bytes;
         frame = frame->caller)
    {
        ++frame_count;
    }
    size_t bindings_left = (SNAPSHOT_LIMIT - frame_count * frame_bytes) / sizeof(AtomValue);
    Frame *head = NULL;
    Frame **next = &head;
    for (; frame_count; --frame_count, source = source->caller)
    {
        size_t count = vm_debug_binding_count(source);
        if (count > bindings_left)
        {
            count = bindings_left;
        }
        DebugFrame *saved = mem_alloc(sizeof(*saved) + count * sizeof(*saved->bindings));
        if (!saved && count)
        {
            count = 0;
            saved = mem_alloc(sizeof(*saved));
        }
        Function *function = mem_alloc(sizeof(*function));
        if (!saved || !function)
        {
            break;
        }
        // The live function may be on the C stack. Keep only its source metadata.
        *function = (Function){ .program = source->function->program,
                                .prototype = source->function->prototype };
        // A debugger snapshot has named bindings in place of a live register file.
        saved->frame = (Frame){ .function = function, .current = source->current, .pc = source->pc };
        saved->binding_count = count;
        for (size_t i = 0; i < count; ++i)
        {
            saved->bindings[i] = vm_debug_binding_value(source, i);
        }
        bindings_left -= count;
        *next = &saved->frame;
        next = &saved->frame.caller;
    }
    return head;
}

void vm_trace(AtomVM *vm)
{
    if (!vm->diagnostic.trace)
    {
        capture_trace(vm);
    }
    if (!vm->debug_error || vm->diagnostic.status != ATOM_RUNTIME_ERROR || vm->debug_exception_reported)
    {
        return;
    }
    bool cleanup = false;
    for (const Frame *frame = vm->frame; frame; frame = frame->caller)
    {
        for (size_t i = 0; i < frame->handler_count; ++i)
        {
            if (!frame->handlers[i].cleanup)
            {
                return;
            }
            cleanup = true;
        }
    }
    if (cleanup || vm->coroutine)
    {
        // Cleanup can replace the error, and a detached coroutine's caller can catch it.
        if (!vm->debug_exception_frames)
        {
            vm->debug_exception_frames = capture_debug_frames(vm->frame);
        }
        return;
    }
    vm->debug_exception_reported = true;
    Frame *origin = vm->debug_exception_frames ? vm->debug_exception_frames : vm->frame;
    vm->debug_error(vm->debug_context, origin, &vm->diagnostic);
    vm->debug_exception_frames = NULL;
}

void atom_interrupt(AtomVM *vm)
{
    if (vm)
    {
        atomic_store_explicit(&vm->interrupted, true, memory_order_release);
    }
}
