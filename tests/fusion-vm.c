#include "vm/frame.h"
#include "lexer/lexer.h"
#include <assert.h>
#include <pthread.h>
#include <stdio.h>

typedef struct
{
    size_t visits;
    bool interrupt;
} FusionProbe;

static FusionProbe probe;

static void *interrupt_vm(void *context)
{
    atom_interrupt(context);
    return NULL;
}

void atom_test_fused_read(AtomVM *vm, Frame *frame, size_t pc)
{
    ++probe.visits;
    assert(pc == 2);
    assert(frame->current == 1 && frame->pc == 2);
    assert(frame->regs[2].type == ATOM_INT && frame->regs[2].as.integer == 42);
    assert(frame->regs[3].type == VALUE_UNSET);
    if (probe.interrupt)
    {
        pthread_t thread;
        assert(pthread_create(&thread, NULL, interrupt_vm, vm) == 0);
        assert(pthread_join(thread, NULL) == 0);
    }
}

typedef struct
{
    AtomVM *vm;
    Prototype code;
    ProgramData program;
    Function function;
    Frame frame;
    Prototype *functions[1];
    Word words[4];
    AtomValue registers[4], result;
} Fixture;

static void prepare(Fixture *test, uint64_t budget, bool accounting)
{
    static Location positions[] = { { 100, 1 }, { 101, 3 }, { 102, 5 }, { 103, 7 } };
    static const uint8_t plan[4] = { [1] = PLAN_TEST_READ_PAIR };

    test->vm = atom_vm_new(&(AtomConfig){ .instruction_limit = budget, .core_only = true });
    assert(test->vm);
    test->registers[0] = atom_int(42);
    test->registers[1] = atom_int(99);
    test->registers[2] = test->registers[3] = value_unset();
    test->words[0] = abx(OP_JUMP, 0, 2);
    test->words[1] = abc(OP_READ, 2, 0, 0);
    test->words[2] = abc(OP_READ, 3, 1, 0);
    test->words[3] = abc(OP_RETURN, 3, 0, 0);
    test->code = (Prototype){ .name = "pair",
                              .parent = UINT32_MAX,
                              .registers = 4,
                              .code = test->words,
                              .instruction_plan = plan,
                              .locations = positions,
                              .length = 4 };
    test->functions[0] = &test->code;
    test->program = (ProgramData){ .filename = "fusion.atom", .functions = test->functions, .count = 1 };
    assert(bytecode_validate(test->vm, &test->program) == ATOM_OK);
    test->function = (Function){ .program = &test->program, .prototype = &test->code };
    test->frame = (Frame){ .function = &test->function, .regs = test->registers, .pc = 1 };
    test->vm->frame = &test->frame;
    atom_profile_enable(test->vm, accounting);
    vm_begin(test->vm);
    probe = (FusionProbe){ 0 };
}

static void finish(Fixture *test, AtomStatus status)
{
    vm_end(test->vm, status);
    test->vm->frame = NULL;
    atom_vm_free(test->vm);
}

static void verify_failure(
    uint64_t budget, unsigned unset, bool interrupt, bool accounting, AtomStatus expected, unsigned line)
{
    Fixture test = { 0 };
    prepare(&test, budget, accounting);
    if (unset < 2)
    {
        test.registers[unset] = value_unset();
    }
    probe.interrupt = interrupt;

    assert(vm_dispatch(test.vm, &test.frame, &test.result) == expected);
    const AtomDiagnostic *error = atom_diagnostic(test.vm);
    assert(error->line == line && error->column == (line == 101 ? 3 : 5));
    assert(probe.visits == (line == 102 ? 1 : 0));
    assert(test.registers[2].type == (line == 102 ? ATOM_INT : VALUE_UNSET));
    assert(test.registers[3].type == VALUE_UNSET);

    AtomProfile profile;
    assert(atom_profile_read(test.vm, &profile));
    unsigned instructions = unset == 1 ? 2 : 1;
    assert(profile.instructions == (accounting ? instructions : 0));
    finish(&test, expected);
}

static void verify_branch_target(void)
{
    Fixture test = { 0 };
    prepare(&test, 0, true);
    test.frame.pc = 0;
    assert(vm_dispatch(test.vm, &test.frame, &test.result) == ATOM_OK);
    assert(probe.visits == 0 && test.registers[2].type == VALUE_UNSET);
    assert(test.result.type == ATOM_INT && test.result.as.integer == 99);
    finish(&test, ATOM_OK);
}

static void verify_native_fallback(void)
{
    Fixture test = { 0 };
    prepare(&test, 0, true);
    AtomNativeFrame native = { .vm = test.vm, .frame = &test.frame, .result = &test.result };
    assert(atom_native_step(&native, 1) == 2);
    assert(probe.visits == 0 && test.registers[2].type == ATOM_INT && test.registers[3].type == VALUE_UNSET);
    assert(atom_native_step(&native, 2) == 3);
    assert(test.registers[3].type == ATOM_INT && test.registers[3].as.integer == 99);
    AtomProfile profile;
    assert(atom_profile_read(test.vm, &profile));
    assert(profile.instructions == 2 && profile.runtime_steps == 2);
    finish(&test, ATOM_OK);
}

static bool save_bytecode(void *context, const char *bytes, size_t length)
{
    return buf_write(context, bytes, length);
}

static void verify_cursor_plan(const ProgramData *program)
{
    unsigned checked = 0;
    for (size_t i = 0; i < program->count; ++i)
    {
        const Prototype *function = program->functions[i];
        bool array_path = !strcmp(function->name, "array_pair_path") ||
                          !strcmp(function->name, "array_pair_with_record_calls");
        bool mixed_path = !strcmp(function->name, "mixed_pair_path");
        if (array_path || mixed_path)
        {
            bool borrow = false, pair = false;
            for (size_t pc = 0; function->instruction_plan && pc < function->length; ++pc)
            {
                borrow |= (function->instruction_plan[pc] & PLAN_BORROW_RECORD) != 0;
                pair |= reuse_array_pair_at(function, pc);
            }
            assert(borrow == mixed_path && pair == array_path);
            ++checked;
            continue;
        }
        bool borrowed = !strncmp(function->name, "borrowed_", 9);
        if (!borrowed && strncmp(function->name, "owned_", 6))
        {
            continue;
        }
        bool planned = false;
        for (size_t pc = 0; function->instruction_plan && pc < function->length; ++pc)
        {
            planned |= (function->instruction_plan[pc] & PLAN_BORROW_RECORD) != 0;
        }
        if (planned != borrowed)
        {
            fprintf(stderr, "unexpected cursor plan for %s\n", function->name);
        }
        assert(planned == borrowed);
        ++checked;
    }
    assert(checked == 20);
}

static void verify_frame_plans(const ProgramData *program)
{
    unsigned checked = 0;
    for (size_t i = 0; i < program->count; ++i)
    {
        const Prototype *function = program->functions[i];
        bool stack = !strncmp(function->name, "stack_", 6);
        bool guarded = !strncmp(function->name, "guarded_", 8);
        bool unguarded = !strncmp(function->name, "unguarded_", 10);
        if (!stack && !guarded && !unguarded && strncmp(function->name, "heap_", 5))
        {
            continue;
        }
        if (function->stack_frame_safe != stack)
        {
            fprintf(stderr, "unexpected suspension plan for %s\n", function->name);
        }
        assert(function->stack_frame_safe == stack);
        if (stack || guarded || unguarded)
        {
            assert((function->stack_call_capture != 0) == guarded);
        }
        ++checked;
    }
    assert(checked == 15);
}

static void verify_plans_after_decode(const char *path, void (*verify)(const ProgramData *))
{
    char *text;
    size_t length;
    assert(atom_file_read(path, &text, &length));
    AtomVM *vm = atom_vm_new(&(AtomConfig){ .core_only = true });
    assert(vm);
    AtomProgram *program, *decoded;
    assert(atom_compile(vm, &(AtomSource){ path, text, length }, &program) == ATOM_OK);
    verify(program->data);
    Buffer bytes = { 0 };
    assert(atom_encode(program, save_bytecode, &bytes) == ATOM_OK);
    assert(atom_decode(vm, bytes.data, bytes.length, &decoded) == ATOM_OK);
    verify(decoded->data);
    atom_program_free(decoded);
    atom_program_free(program);
    atom_vm_free(vm);
    free(text);
}

static void verify_pair_method_plan(Word lookup, unsigned key, bool expected)
{
    AtomValue constants[] = { atom_int(0), atom_int(1) };
    Word words[] = {
        abc(OP_CALL, 0, 1, 0),  abx(OP_LOAD, 2, 0), abc(OP_GET, 3, 0, 2), abx(OP_LOAD, key, 1), lookup,
        abc(OP_GET, 3, 0, key), abx(OP_JUMP, 0, 0)
    };
    Prototype function = { .registers = 8,
                           .code = words,
                           .length = sizeof(words) / sizeof(*words),
                           .constants = constants,
                           .constant_count = sizeof(constants) / sizeof(*constants) };
    bytecode_plan(&function);
    assert(reuse_array_pair_at(&function, 0) == expected);
    mem_free((void *)function.instruction_plan);
}

static void verify_source_locations(void)
{
    AtomVM *vm = atom_vm_new(NULL);
    assert(vm);
    AtomSource source = { "source-location.atom", "xx", 2 };
    Tokens tokens = { 0 };
    assert(lex(vm, &source, (Location){ 1, UINT32_MAX - 1 }, false, &tokens) == ATOM_SYNTAX_ERROR);
    assert(atom_diagnostic(vm)->column == UINT32_MAX);
    assert(strstr(atom_diagnostic(vm)->message, "source column number exceeds"));
    source.source = "\nx";
    assert(lex(vm, &source, (Location){ UINT32_MAX, 1 }, false, &tokens) == ATOM_SYNTAX_ERROR);
    assert(atom_diagnostic(vm)->line == UINT32_MAX);
    assert(strstr(atom_diagnostic(vm)->message, "source line number exceeds"));
    assert(lex(vm, &source, (Location){ 1, UINT32_MAX }, false, &tokens) == ATOM_OK);
    atom_vm_free(vm);
}

int main(int argc, char **argv)
{
    assert(argc == 3);
    verify_failure(1, UINT_MAX, false, true, ATOM_LIMIT, 102);
    verify_failure(0, 0, false, true, ATOM_RUNTIME_ERROR, 101);
    verify_failure(0, 1, false, true, ATOM_RUNTIME_ERROR, 102);
    verify_failure(0, UINT_MAX, true, false, ATOM_INTERRUPTED, 102);
    verify_failure(0, UINT_MAX, true, true, ATOM_INTERRUPTED, 102);
    verify_branch_target();
    verify_native_fallback();
    verify_source_locations();
    verify_pair_method_plan(abc(OP_METHOD, 4, 5, 6), 2, true);
    verify_pair_method_plan(abc(OP_METHOD, 0, 5, 6), 2, false);
    verify_pair_method_plan(abc(OP_METHOD, 4, 0, 6), 2, false);
    verify_pair_method_plan(abc(OP_METHOD, 4, 5, 0), 2, false);
    verify_pair_method_plan(abc(OP_METHOD, 4, 5, 6), 4, false);
    verify_pair_method_plan(abc(OP_METHOD, 4, 5, 6), 5, false);
    verify_plans_after_decode(argv[1], verify_cursor_plan);
    verify_plans_after_decode(argv[2], verify_frame_plans);
    puts("Fused read boundaries, packed cursor plans, and suspension analysis passed.");
}
