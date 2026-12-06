#include "atom.h"
#include <emscripten.h>
#include <gc.h>
#include <gc_mark.h>
#include <stdint.h>
#include <string.h>

__attribute__((noinline)) static uint32_t *make_target(void **slot, uint32_t value)
{
    uint32_t *target = GC_malloc_atomic(4 * sizeof(uint32_t));
    if (!target)
    {
        return NULL;
    }
    target[1] = value;
    *slot = target;
    return GC_general_register_disappearing_link(slot, target) == GC_SUCCESS ? target + 1 : NULL;
}

EMSCRIPTEN_KEEPALIVE
int atom_test_wasm_roots(uint32_t seed, int scan_locals)
{
    GC_INIT();
    if (!scan_locals)
    {
        GC_set_push_other_roots(NULL);
    }
    // The slot must survive collection without holding its target strongly.
    void **slot = GC_malloc_atomic_uncollectable(sizeof(void *));
    if (!slot)
    {
        return 1;
    }
    for (uint32_t i = 0; i < 12; ++i)
    {
        uint32_t value = seed ^ (i * UINT32_C(2654435761));
        uint32_t *interior = make_target(slot, value);
        if (!interior)
        {
            return 2;
        }
        GC_gcollect();
        if (!*slot || *interior != value)
        {
            GC_free(slot);
            return 3;
        }
        GC_unregister_disappearing_link(slot);
    }
    GC_free(slot);
    return 0;
}

__attribute__((noinline)) static AtomRoot *make_embedding_root(void)
{
    AtomVM *vm = atom_vm_new(NULL);
    if (!vm)
    {
        return NULL;
    }
    static const char text[] = "use binary\n"
                               "bytes = create(u8, 8192)\n"
                               "bytes[99] = 37\n"
                               "return [binary.view(bytes, 96..104)]\n";
    AtomValue value;
    AtomStatus status = atom_eval(vm, &(AtomSource){ "root.atom", text, sizeof(text) - 1 }, &value);
    AtomRoot *root = status == ATOM_OK ? atom_root_new(value) : NULL;
    atom_vm_free(vm);
    return root;
}

EMSCRIPTEN_KEEPALIVE
int atom_test_embedding_root(void)
{
    AtomRoot *root = make_embedding_root();
    AtomVM *vm = atom_vm_new(NULL);
    if (!root || !vm)
    {
        atom_root_free(root);
        atom_vm_free(vm);
        return ATOM_NO_MEMORY;
    }
    for (int i = 0; i < 8; ++i)
    {
        atom_collect(vm);
    }
    AtomValue view;
    void *bytes = NULL;
    size_t length = 0;
    AtomStatus status = atom_get(vm, atom_root_get(root), atom_int(0), &view);
    if (status == ATOM_OK)
    {
        status = atom_packed_bytes(vm, view, &bytes, &length);
    }
    bool retained = status == ATOM_OK && length == 8 && ((unsigned char *)bytes)[3] == 37;
    atom_root_free(root);
    atom_vm_free(vm);
    return retained ? ATOM_OK : ATOM_RUNTIME_ERROR;
}

typedef struct
{
    const char *bytes;
    size_t left;
} Bytecode;

static bool compare_bytes(void *context, const char *bytes, size_t length)
{
    Bytecode *expected = context;
    if (length > expected->left || memcmp(expected->bytes, bytes, length))
    {
        return false;
    }
    expected->bytes += length;
    expected->left -= length;
    return true;
}

static bool ignore_output(void *context, const char *bytes, size_t length)
{
    (void)context;
    (void)bytes;
    (void)length;
    return true;
}

EMSCRIPTEN_KEEPALIVE
int atom_test_native_bytecode(const char *bytes, size_t length)
{
    AtomVM *vm = atom_vm_new(&(AtomConfig){ .write = ignore_output, .heap_limit = 16 * 1024 * 1024 });
    if (!vm)
    {
        return ATOM_NO_MEMORY;
    }
    AtomProgram *program = NULL;
    AtomStatus status = atom_decode(vm, bytes, length, &program);
    if (status == ATOM_OK)
    {
        Bytecode expected = { bytes, length };
        status = atom_encode(program, compare_bytes, &expected);
        if (status == ATOM_OK)
        {
            status = expected.left ? ATOM_BYTECODE_ERROR : atom_run(vm, program, NULL);
        }
        atom_program_free(program);
    }
    atom_vm_free(vm);
    return status;
}
