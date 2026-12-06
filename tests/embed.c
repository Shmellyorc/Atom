#include "atom.h"
#include <assert.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct
{
    unsigned char bytes[4096];
    size_t used;
} Bytes;

static bool write_bytes(void *ctx, const char *data, size_t length)
{
    Bytes *bytes = ctx;
    if (length > sizeof(bytes->bytes) - bytes->used)
    {
        return false;
    }
    memcpy(bytes->bytes + bytes->used, data, length);
    bytes->used += length;
    return true;
}

static AtomStatus evaluate(AtomVM *vm, const char *code, AtomValue *out)
{
    AtomSource input = { "<test>", code, strlen(code) };
    return atom_eval(vm, &input, out);
}

static uint32_t next(uint32_t *state)
{
    uint32_t x = *state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    return *state = x;
}

static void exercise_decoders(AtomVM *vm)
{
    static const char code[] =
        "func f(a = 1):\n    try:\n        return (a + 1) * 2\n    finally:\n        pass\nreturn f(3)\n";
    AtomSource input = { "fuzz.atom", code, sizeof(code) - 1 };
    AtomProgram *program = NULL;
    assert(atom_compile(vm, &input, &program) == ATOM_OK);
    Bytes valid = { 0 };
    assert(atom_encode(program, write_bytes, &valid) == ATOM_OK);
    atom_program_free(program);

    for (size_t length = 0; length < valid.used; ++length)
    {
        assert(atom_decode(vm, valid.bytes, length, &program) != ATOM_OK);
        assert(program == NULL);
    }

    uint32_t seed = 0x03761128;
    static const char tokens[] = " \n\t.0x1a+-/*()[]{}':=,_abcdefghijklmnopqrstuvwxyz";
    unsigned malformed = 0;
    for (size_t trial = 0; trial < 3000; ++trial)
    {
        Bytes changed = valid;
        size_t edits = next(&seed) % 5 + 1;
        for (size_t i = 0; i < edits; ++i)
        {
            size_t slot = next(&seed) % changed.used;
            changed.bytes[slot] ^= (unsigned char)next(&seed);
        }
        AtomStatus status = atom_decode(vm, changed.bytes, changed.used, &program);
        if (status != ATOM_OK)
        {
            ++malformed;
        }
        atom_program_free(program);

        char text[113];
        size_t length = next(&seed) % sizeof(text);
        for (size_t i = 0; i < length; ++i)
        {
            text[i] = tokens[next(&seed) % (sizeof(tokens) - 1)];
        }
        AtomSource mutated = { "fuzz.atom", text, length };
        atom_compile(vm, &mutated, &program);
        atom_program_free(program);
        if (trial % 100 == 0)
        {
            atom_collect(vm);
        }
    }
    assert(malformed > 2000);
}

static void *make_weak(void *ctx)
{
    AtomRoot **root = ctx;
    assert(atom_thread_attach());
    AtomVM *vm = atom_vm_new(NULL);
    assert(vm);
    AtomValue weak;
    assert(evaluate(vm, "use runtime\nvalue = []\nadd(value, value)\nreturn runtime.weak(value)\n", &weak) ==
           ATOM_OK);
    *root = atom_root_new(weak);
    assert(*root);
    atom_vm_free(vm);
    atom_thread_detach();
    return NULL;
}

static void exercise_weak(AtomVM *vm)
{
    AtomRoot *root = NULL;
    pthread_t thread;
    assert(pthread_create(&thread, NULL, make_weak, &root) == 0);
    assert(pthread_join(thread, NULL) == 0);
    assert(root);
    AtomValue result;
    for (unsigned i = 0; i < 5; ++i)
    {
        atom_collect(vm);
    }
    assert(atom_call(vm, atom_root_get(root), 0, NULL, &result) == ATOM_OK);
    assert(result.type == ATOM_NULL);
    atom_root_free(root);
}

static void exercise_heap_limits(void)
{
    AtomConfig limited = { .core_only = true, .heap_limit = 512 * 1024 };
    AtomConfig larger = { .core_only = true, .heap_limit = 2 * 1024 * 1024 };
    AtomVM *small = atom_vm_new(&limited), *large = atom_vm_new(&larger);
    assert(small && large && atom_vm_heap_bytes(small) > 0 && atom_vm_heap_bytes(large) > 0);
    AtomValue result;
    assert(evaluate(small, "return create(u8, 1048576)\n", &result) == ATOM_NO_MEMORY);
    assert(evaluate(large, "return create(u8, 1048576)\n", &result) == ATOM_OK);
    AtomRoot *root = atom_root_new(result);
    assert(root && atom_vm_heap_bytes(large) >= 1048576);
    // Allocate 1 MiB in total while leaving room for conservatively retained temporaries.
    assert(evaluate(small, "for i in 0..64:\n    x = create(u8, 16384)\nreturn count(x)\n", &result) ==
           ATOM_OK);
    assert(result.type == ATOM_INT && result.as.integer == 16384);
    assert(atom_vm_heap_bytes(small) <= limited.heap_limit);
    atom_vm_free(large);
    void *bytes;
    size_t size;
    assert(atom_packed_bytes(small, atom_root_get(root), &bytes, &size) == ATOM_OK);
    assert(size == 1048576 && ((const unsigned char *)bytes)[0] == 0);
    atom_root_free(root);

    assert(evaluate(small,
                    "func retain():\n"
                    "    data = { item = create(u8, 65536) }\n"
                    "    func count_items():\n"
                    "        return count(data.item)\n"
                    "    return count_items\n"
                    "return retain()\n",
                    &result) == ATOM_OK);
    root = atom_root_new(result);
    assert(root);
    atom_collect(small);
    assert(atom_call(small, atom_root_get(root), 0, NULL, &result) == ATOM_OK && result.as.integer == 65536);
    assert(atom_vm_heap_bytes(small) <= limited.heap_limit);
    atom_root_free(root);
    atom_vm_free(small);
}

static AtomStatus builtin_value(AtomVM *vm, void *context, size_t count, const AtomValue *args, AtomValue *out)
{
    (void)vm;
    (void)count;
    (void)args;
    *out = atom_int(*(const int *)context);
    return ATOM_OK;
}

static void exercise_builtin_registration(AtomVM *vm)
{
    static int first = 17, second = 41;
    AtomValue function, value;
    assert(atom_register(vm, "host_value", builtin_value, &first) == ATOM_OK);
    assert(evaluate(vm, "func read():\n    return host_value()\nreturn read\n", &function) == ATOM_OK);
    for (size_t i = 0; i < 64; ++i)
    {
        assert(atom_call(vm, function, 0, NULL, &value) == ATOM_OK && value.as.integer == first);
    }
    assert(atom_register(vm, "host_value", builtin_value, &second) == ATOM_OK);
    assert(atom_call(vm, function, 0, NULL, &value) == ATOM_OK && value.as.integer == second);
}

typedef struct
{
    pthread_mutex_t lock;
    pthread_cond_t changed;
    bool ready, finished;
} WorkerLifetime;

static void assert_list_value(AtomVM *vm, AtomValue list)
{
    AtomValue value;
    assert(atom_get(vm, list, atom_int(0), &value) == ATOM_OK);
    assert(value.type == ATOM_INT && value.as.integer == 37);
}

static void *first_worker(void *context)
{
    WorkerLifetime *lifetime = context;
    assert(atom_thread_attach());
    AtomVM *vm = atom_vm_new(NULL);
    assert(vm);
    AtomValue list;
    assert(evaluate(vm, "return [37]\n", &list) == ATOM_OK);
    AtomRoot *root = atom_root_new(list);
    assert(root);
    atom_collect(vm);
    if (lifetime)
    {
        assert(pthread_mutex_lock(&lifetime->lock) == 0);
        lifetime->ready = true;
        assert(pthread_cond_signal(&lifetime->changed) == 0);
        while (!lifetime->finished)
        {
            assert(pthread_cond_wait(&lifetime->changed, &lifetime->lock) == 0);
        }
        assert(pthread_mutex_unlock(&lifetime->lock) == 0);
    }
    assert_list_value(vm, atom_root_get(root));
    atom_root_free(root);
    atom_vm_free(vm);
    atom_thread_detach();
    return NULL;
}

static void collect_on_host(void)
{
    AtomVM *vm = atom_vm_new(NULL);
    assert(vm);
    AtomValue list;
    assert(evaluate(vm, "return [37]\n", &list) == ATOM_OK);
    atom_collect(vm);
    assert_list_value(vm, list);
    atom_vm_free(vm);
}

static void exercise_initial_thread(const char *mode)
{
    bool host_first = strcmp(mode, "host-first") == 0;
    bool short_worker = strcmp(mode, "short-worker-first") == 0;
    assert(host_first || short_worker || strcmp(mode, "persistent-worker-first") == 0);
    if (host_first)
    {
        collect_on_host();
    }
    WorkerLifetime lifetime = { 0 };
    assert(pthread_mutex_init(&lifetime.lock, NULL) == 0);
    assert(pthread_cond_init(&lifetime.changed, NULL) == 0);
    pthread_t worker;
    assert(pthread_create(&worker, NULL, first_worker, short_worker ? NULL : &lifetime) == 0);
    if (!short_worker)
    {
        assert(pthread_mutex_lock(&lifetime.lock) == 0);
        while (!lifetime.ready)
        {
            assert(pthread_cond_wait(&lifetime.changed, &lifetime.lock) == 0);
        }
        assert(pthread_mutex_unlock(&lifetime.lock) == 0);
        assert(atom_thread_attach());
        collect_on_host();
        assert(pthread_mutex_lock(&lifetime.lock) == 0);
        lifetime.finished = true;
        assert(pthread_cond_signal(&lifetime.changed) == 0);
        assert(pthread_mutex_unlock(&lifetime.lock) == 0);
    }
    assert(pthread_join(worker, NULL) == 0);
    assert(pthread_cond_destroy(&lifetime.changed) == 0);
    assert(pthread_mutex_destroy(&lifetime.lock) == 0);

    assert(atom_thread_attach());
    collect_on_host();
    atom_thread_detach();
    if (!host_first)
    {
        assert(atom_thread_attach());
    }
    collect_on_host();
    atom_thread_detach();
    printf("%s embedding lifetime passed\n", mode);
}

int main(int argc, char **argv)
{
    if (argc == 2)
    {
        exercise_initial_thread(argv[1]);
        return 0;
    }
    assert(argc == 1);
    const char *names[] = { "runtime", "task" };
    AtomConfig config = { .modules = names, .module_count = 2, .instruction_limit = 150000 };
    AtomVM *vm = atom_vm_new(&config);
    assert(vm);
    AtomValue value;
    atom_interrupt(vm);
    assert(evaluate(vm, "return 1\n", &value) == ATOM_INTERRUPTED);
    assert(evaluate(vm, "return 2\n", &value) == ATOM_OK && value.as.integer == 2);
    assert(evaluate(vm, "use math\n", &value) == ATOM_RUNTIME_ERROR);
    assert(evaluate(vm, "while true:\n    pass\n", &value) == ATOM_LIMIT);
    assert(evaluate(vm, "return 3\n", &value) == ATOM_OK && value.as.integer == 3);
    exercise_decoders(vm);
    exercise_weak(vm);
    exercise_heap_limits();
    exercise_builtin_registration(vm);
    atom_vm_free(vm);

    config.jit = true;
    vm = atom_vm_new(&config);
    assert(vm);
    assert(evaluate(vm, "n = 0\nwhile n >= 0:\n    n += 1\n", &value) == ATOM_LIMIT);
    assert(evaluate(vm, "return 4\n", &value) == ATOM_OK && value.as.integer == 4);
    exercise_builtin_registration(vm);
    atom_vm_free(vm);
    puts("embedding, decoder mutations, and weak references passed");
}
