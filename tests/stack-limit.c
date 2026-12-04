#include <assert.h>
#include <atom_native.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#else
#include <pthread.h>
#endif

#ifdef STACK_TEST_AOT
#define main stack_fixture_entry
#include "stack-fixture.c"
#undef main
#endif

typedef struct
{
    AtomSource source;
    const char *library;
    bool jit;
    int64_t depth, kind;
} Test;

static AtomStatus depth_value(AtomVM *vm, void *context, size_t argc, const AtomValue *argv, AtomValue *out)
{
    (void)vm;
    (void)argc;
    (void)argv;
    *out = atom_int(((Test *)context)->depth);
    return ATOM_OK;
}

static AtomStatus kind_value(AtomVM *vm, void *context, size_t argc, const AtomValue *argv, AtomValue *out)
{
    (void)vm;
    (void)argc;
    (void)argv;
    *out = atom_int(((Test *)context)->kind);
    return ATOM_OK;
}

static AtomStatus run(AtomVM *vm, AtomProgram *program, AtomValue *out)
{
#ifdef STACK_TEST_AOT
    return atom_run_native(
        vm, program, ATOM_NATIVE_ABI, sizeof(functions_0) / sizeof(functions_0[0]), functions_0, out);
#else
    return atom_run(vm, program, out);
#endif
}

static void verify(Test *test)
{
    assert(atom_thread_attach());
    const char *args[] = { test->library };
    AtomConfig config = { .jit = test->jit, .call_limit = 10000, .allow_ffi = true, .argc = 1, .argv = args };
    AtomVM *vm = atom_vm_new(&config);
    assert(vm);
    assert(atom_register(vm, "stack_depth", depth_value, test) == ATOM_OK);
    assert(atom_register(vm, "stack_kind", kind_value, test) == ATOM_OK);
    AtomProgram *program;
#ifdef STACK_TEST_AOT
    assert(atom_decode(vm, bytecode_0, sizeof(bytecode_0), &program) == ATOM_OK);
#else
    assert(atom_compile(vm, &test->source, &program) == ATOM_OK);
#endif

    for (test->kind = 0; test->kind < 3; ++test->kind)
    {
        AtomValue out;
        test->depth = 12;
        AtomStatus status = run(vm, program, &out);
        if (status != ATOM_OK)
        {
            fprintf(stderr, "%s\n", atom_diagnostic(vm)->message);
        }
        assert(status == ATOM_OK && out.type == ATOM_INT && out.as.integer == 13);

        test->depth = 10000;
        assert(run(vm, program, &out) == ATOM_LIMIT);
        const AtomDiagnostic *diagnostic = atom_diagnostic(vm);
        assert(diagnostic->message && !strcmp(diagnostic->message, "native stack limit exceeded"));
        assert(diagnostic->line == (test->kind == 2 ? 21 : 8));
        assert(diagnostic->trace && strstr(diagnostic->trace, test->kind == 2 ? "at recurse" : "at descend"));

        test->depth = 12;
        assert(run(vm, program, &out) == ATOM_OK && out.type == ATOM_INT && out.as.integer == 13);
    }
    atom_program_free(program);
    atom_vm_free(vm);
    atom_thread_detach();
}

#ifdef _WIN32
static DWORD WINAPI verify_thread(void *context)
{
    verify(context);
    return 0;
}
#else
static void *verify_thread(void *context)
{
    verify(context);
    return NULL;
}
#endif

int main(int argc, char **argv)
{
    assert(argc == 4);
    assert(atom_thread_attach());
    char *bytes;
    size_t length;
    assert(atom_file_read(argv[1], &bytes, &length));
    Test test = { .source = { "stack-limit.atom", bytes, length },
                  .library = argv[2],
                  .jit = !strcmp(argv[3], "jit") };
    enum
    {
        STACK_SIZE = 256 * 1024
    };
#ifdef _WIN32
    HANDLE thread =
        CreateThread(NULL, STACK_SIZE, verify_thread, &test, STACK_SIZE_PARAM_IS_A_RESERVATION, NULL);
    assert(thread && WaitForSingleObject(thread, INFINITE) == WAIT_OBJECT_0);
    assert(CloseHandle(thread));
#else
    pthread_attr_t attr;
    pthread_t thread;
    assert(pthread_attr_init(&attr) == 0);
    assert(pthread_attr_setstacksize(&attr, STACK_SIZE) == 0);
    assert(pthread_create(&thread, &attr, verify_thread, &test) == 0);
    pthread_attr_destroy(&attr);
    assert(pthread_join(thread, NULL) == 0);
#endif
    free(bytes);
    atom_thread_detach();
    printf(
        "%s 256 KiB stack limit and recovery passed for recursion, coroutine resumption, and FFI callbacks\n",
        argv[3]);
}
