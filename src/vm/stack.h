#ifndef ATOM_VM_STACK_H
#define ATOM_VM_STACK_H

#include "vm.h"
#if defined(_MSC_VER)
#include <intrin.h>
#elif defined(__EMSCRIPTEN__)
#include <emscripten/stack.h>
#endif

static inline uintptr_t vm_stack_position(void)
{
    // Sanitizers can move local variables to a separate stack.
#if defined(_MSC_VER)
    return (uintptr_t)_AddressOfReturnAddress();
#elif defined(__EMSCRIPTEN__)
    return emscripten_stack_get_current();
#elif defined(__GNUC__) || defined(__clang__)
    return (uintptr_t)__builtin_frame_address(0);
#else
    return 0;
#endif
}

static inline bool vm_stack_available(const AtomVM *vm)
{
    return vm_stack_position() >= vm->stack_limit;
}

static inline bool vm_stack_available_for(const AtomVM *vm, size_t bytes)
{
    uintptr_t current = vm_stack_position();
    return vm->stack_limit && current >= vm->stack_limit && bytes <= current - vm->stack_limit;
}

void vm_prepare_stack(AtomVM *vm);
AtomStatus vm_stack_error(AtomVM *vm);

#endif
