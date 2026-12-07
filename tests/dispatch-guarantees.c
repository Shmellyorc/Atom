#include <atom_native.h>
#include <assert.h>
#include <inttypes.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef DISPATCH_AOT
#define main dispatch_fixture_entry
#ifdef DISPATCH_WIDE_AOT
#include "dispatch-fixture-wide.c"
#else
#include "dispatch-fixture.c"
#endif
#undef main
#endif

typedef struct
{
    AtomSource source;
    bool jit, request_interrupt;
    uint64_t budget;
    int64_t last_checkpoint;
    unsigned boolean_checkpoints;
    AtomVM *vm;
    AtomProgram *program;
    AtomValue result;
    int scenario;
} Run;

static void *interrupt_vm(void *context)
{
    atom_interrupt(context);
    return NULL;
}

static AtomStatus checkpoint(AtomVM *vm, void *context, size_t argc, const AtomValue *argv, AtomValue *out)
{
    Run *run = context;
    assert(argc == 1 && argv[0].type == ATOM_INT);
    run->last_checkpoint = argv[0].as.integer;
    if (run->request_interrupt && run->last_checkpoint == 4096)
    {
        pthread_t thread;
        assert(pthread_create(&thread, NULL, interrupt_vm, vm) == 0);
        assert(pthread_join(thread, NULL) == 0);
    }
    *out = atom_null();
    return ATOM_OK;
}

static AtomStatus dispatch_case(AtomVM *vm, void *context, size_t argc, const AtomValue *argv, AtomValue *out)
{
    (void)vm;
    (void)argv;
    assert(argc == 0);
    *out = atom_int(((const Run *)context)->scenario);
    return ATOM_OK;
}

static AtomStatus
boolean_checkpoint(AtomVM *vm, void *context, size_t argc, const AtomValue *argv, AtomValue *out)
{
    Run *run = context;
    (void)argv;
    assert(argc == 0);
    ++run->boolean_checkpoints;
    if (run->request_interrupt)
    {
        atom_interrupt(vm);
    }
    *out = atom_bool(false);
    return ATOM_OK;
}

static Run fresh(AtomSource source, bool jit, uint64_t budget)
{
    return (Run){ .source = source, .jit = jit, .budget = budget, .last_checkpoint = -1 };
}

static void start(Run *run)
{
    AtomConfig config = { .jit = run->jit, .instruction_limit = run->budget };
    run->vm = atom_vm_new(&config);
    assert(run->vm);
    assert(atom_register(run->vm, "checkpoint", checkpoint, run) == ATOM_OK);
    assert(atom_register(run->vm, "dispatch_case", dispatch_case, run) == ATOM_OK);
    assert(atom_register(run->vm, "boolean_checkpoint", boolean_checkpoint, run) == ATOM_OK);
#ifdef DISPATCH_AOT
    assert(atom_decode(run->vm, bytecode_0, sizeof(bytecode_0), &run->program) == ATOM_OK);
#else
    assert(atom_compile(run->vm, &run->source, &run->program) == ATOM_OK);
#endif
}

static void end(Run *run)
{
    atom_program_free(run->program);
    atom_vm_free(run->vm);
}

static AtomStatus call(Run *run, int scenario)
{
    run->scenario = scenario;
#ifdef DISPATCH_AOT
    return atom_run_native(run->vm,
                           run->program,
                           ATOM_NATIVE_ABI,
                           sizeof(functions_0) / sizeof(functions_0[0]),
                           functions_0,
                           &run->result);
#else
    return atom_run(run->vm, run->program, &run->result);
#endif
}

static AtomProfile profile(Run *run)
{
    AtomProfile state;
    assert(atom_profile_read(run->vm, &state));
    return state;
}

static void verify_budget(AtomSource source, bool jit, uint64_t budget, AtomStatus expected)
{
    Run run = fresh(source, jit, budget);
    start(&run);
    atom_profile_enable(run.vm, true);
    assert(call(&run, 0) == expected);
    AtomProfile state = profile(&run);
    assert(state.instructions == budget);
    if (expected == ATOM_LIMIT)
    {
        const AtomDiagnostic *diag = atom_diagnostic(run.vm);
        assert(strstr(diag->message, "instruction limit exceeded") && diag->line == 35);
    }
    end(&run);
}

static void verify_interrupt(AtomSource source, bool jit, bool accounting)
{
    Run run = fresh(source, jit, 0);
    start(&run);
    assert(call(&run, 0) == ATOM_OK);
    run.request_interrupt = true;
    atom_profile_enable(run.vm, accounting);
    assert(call(&run, 0) == ATOM_INTERRUPTED);
    assert(run.last_checkpoint == 4096);
    const AtomDiagnostic *diag = atom_diagnostic(run.vm);
    assert(diag->line >= 3 && diag->line <= 12 && strstr(diag->message, "execution interrupted"));
    assert(strstr(diag->trace, "at calculate"));
    printf("interruption accounting=%u at %u:%u after checkpoint=%" PRId64 "\n",
           accounting,
           diag->line,
           diag->column,
           run.last_checkpoint);
    run.request_interrupt = false;
    assert(call(&run, 0) == ATOM_OK);
    end(&run);
}

static void verify_boolean_interrupt(AtomSource source, bool jit, bool accounting)
{
    Run run = fresh(source, jit, accounting ? 128 : 0);
    start(&run);
    atom_profile_enable(run.vm, true);
    // Warm the root entry past the JIT call threshold before switching off accounting.
    for (unsigned i = 0; i < 12; ++i)
    {
        assert(call(&run, 3) == ATOM_OK && run.result.type == ATOM_BOOL && run.result.as.boolean);
    }
    AtomProfile warm = profile(&run);
#ifdef DISPATCH_AOT
    assert(warm.aot_entries > 0);
#else
    assert(jit ? warm.jit_compilations >= 2 && warm.jit_entries > 0 : warm.native_entries == 0);
#endif
    atom_profile_enable(run.vm, false);
    atom_profile_enable(run.vm, accounting);
    run.boolean_checkpoints = 0;
    run.request_interrupt = true;
    assert(call(&run, 3) == ATOM_INTERRUPTED && run.boolean_checkpoints == 1);
    const AtomDiagnostic *diag = atom_diagnostic(run.vm);
    assert(strstr(diag->message, "execution interrupted") && diag->line == 42 && diag->column == 12);
    assert(strstr(diag->trace, "at boolean_negation"));
    if (accounting)
    {
        assert(profile(&run).instructions == 26);
    }
    run.request_interrupt = false;
    assert(call(&run, 3) == ATOM_OK && run.result.type == ATOM_BOOL && run.result.as.boolean);
    assert(run.boolean_checkpoints == 2);
    assert(atom_diagnostic(run.vm)->status == ATOM_OK);
    end(&run);
}

static void check_text(AtomVM *vm, AtomValue list, int index, const char *expected)
{
    AtomValue item;
    const char *text;
    size_t length;
    assert(atom_get(vm, list, atom_int(index), &item) == ATOM_OK);
    assert(atom_string_bytes(item, &text, &length));
    assert(length == strlen(expected) && !memcmp(text, expected, length));
}

int main(int argc, char **argv)
{
    assert(argc == 3 || (argc == 4 && !strcmp(argv[3], "wide")));
    bool wide = argc == 4;
    char *bytes;
    size_t length;
    assert(atom_file_read(argv[1], &bytes, &length));
    AtomSource source = { "dispatch-guarantees.atom", bytes, length };
    bool jit = !strcmp(argv[2], "jit");
    Run run = fresh(source, jit, 0);
    start(&run);
    atom_profile_enable(run.vm, true);
    assert(call(&run, 0) == ATOM_OK && run.result.type == ATOM_INT);
    AtomProfile state = profile(&run);
    uint64_t budget = state.instructions;
    assert((wide ? budget > 643994 : budget == 643994) && run.result.as.integer == 479860);
    printf("%s%s result=%" PRId64 " instructions=%" PRIu64 " native=%" PRIu64 "\n",
           argv[2],
           wide ? " with wide fallback" : "",
           run.result.as.integer,
           budget,
           state.native_instructions);
#ifdef DISPATCH_AOT
    assert(state.aot_entries > 0 && state.native_instructions > 0);
#else
    assert(jit && !wide ? state.jit_entries > 0 && state.native_instructions > 0 : state.native_entries == 0);
#endif
    assert(call(&run, 1) == ATOM_OK);
    check_text(run.vm, run.result, 0, "inner cleanup");
    check_text(run.vm, run.result, 1, "dispatch marker");
    check_text(run.vm, run.result, 2, "outer cleanup");
    assert(call(&run, 2) == ATOM_RUNTIME_ERROR);
    const AtomDiagnostic *diag = atom_diagnostic(run.vm);
    assert(strstr(diag->filename, wide ? "dispatch-guarantees" : "dispatch-guarantees.atom") &&
           diag->line == 15 && diag->column == 5);
    assert(strstr(diag->message, "dispatch marker"));
    assert(strstr(diag->trace, "at throw_marker") && strstr(diag->trace, "at error_trace"));
    printf("exception %u:%u with leaf and caller frames, cleanup order verified\n", diag->line, diag->column);
    end(&run);
    verify_budget(source, jit, budget, ATOM_OK);
    verify_budget(source, jit, budget - 1, ATOM_LIMIT);
    printf("boundary %" PRIu64 " succeeds; %" PRIu64 " returns ATOM_LIMIT\n", budget, budget - 1);
    verify_interrupt(source, jit, true);
    verify_interrupt(source, jit, false);
    verify_boolean_interrupt(source, jit, true);
    verify_boolean_interrupt(source, jit, false);
    free(bytes);
}
