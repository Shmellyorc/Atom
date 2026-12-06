#include "stack.h"

#if defined(_WIN32)
#include <windows.h>
#elif defined(__linux__) || defined(__APPLE__)
#include <pthread.h>
#endif

typedef struct
{
    uintptr_t low, high;
} StackBounds;

static StackBounds thread_bounds(void)
{
#if defined(_WIN32)
    typedef void(WINAPI * StackLimits)(PULONG_PTR, PULONG_PTR);
    FARPROC symbol = GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "GetCurrentThreadStackLimits");
    if (symbol)
    {
        StackLimits limits;
        _Static_assert(sizeof(limits) == sizeof(symbol), "incompatible native symbol representation");
        memcpy(&limits, &symbol, sizeof(limits));
        ULONG_PTR low, high;
        limits(&low, &high);
        return (StackBounds){ low, high };
    }
#elif defined(__EMSCRIPTEN__)
    return (StackBounds){ emscripten_stack_get_end(), emscripten_stack_get_base() };
#elif defined(__APPLE__)
    pthread_t thread = pthread_self();
    uintptr_t high = (uintptr_t)pthread_get_stackaddr_np(thread);
    size_t size = pthread_get_stacksize_np(thread);
    if (size <= high)
    {
        return (StackBounds){ high - size, high };
    }
#elif defined(__linux__)
    pthread_attr_t attr;
    if (pthread_getattr_np(pthread_self(), &attr) == 0)
    {
        void *base;
        size_t size;
        int status = pthread_attr_getstack(&attr, &base, &size);
        pthread_attr_destroy(&attr);
        if (status == 0 && size <= UINTPTR_MAX - (uintptr_t)base)
        {
            return (StackBounds){ (uintptr_t)base, (uintptr_t)base + size };
        }
    }
#endif
    return (StackBounds){ 0 };
}

static bool contains(StackBounds bounds, uintptr_t position)
{
    return position >= bounds.low && position < bounds.high;
}

void vm_prepare_stack(AtomVM *vm)
{
    // Leave room for diagnostics, unwinding, and native code between Atom calls.
    enum
    {
        STACK_RESERVE = 48 * 1024
    };
    static _Thread_local StackBounds bounds;
    uintptr_t position = vm_stack_position();
    if (!contains(bounds, position))
    {
        bounds = thread_bounds();
    }
    vm->stack_limit = 0;
    if (contains(bounds, position))
    {
        uintptr_t size = bounds.high - bounds.low;
        vm->stack_limit = bounds.low + (size < STACK_RESERVE ? size : STACK_RESERVE);
    }
}

AtomStatus vm_stack_error(AtomVM *vm)
{
    return vm_fail(vm, ATOM_LIMIT, NULL, (Location){ 0 }, "native stack limit exceeded");
}
