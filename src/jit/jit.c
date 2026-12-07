#include "emit.h"
#include <sys/mman.h>
#include <unistd.h>

typedef struct HotFunction HotFunction;
struct HotFunction
{
    HotFunction *next;
    const Prototype *prototype;
    AtomNativeEntry entry;
    unsigned calls, backedges;
    bool attempted;
};

struct Jit
{
    MIR_context_t context;
    HotFunction *functions;
    uint64_t names;
};

typedef int (*Step)(AtomNativeFrame *, unsigned);
typedef int (*FixedCall)(AtomNativeFrame *, unsigned, AtomValue *, AtomValue *, unsigned);
typedef int (*RecordPair)(AtomNativeFrame *, unsigned, unsigned);
typedef unsigned char *(*PackedSpan)(const AtomValue *, int64_t, int64_t);

static int unmetered_frame(AtomNativeFrame *frame, unsigned pc)
{
    (void)pc;
    return atom_native_unmetered(frame);
}

static int project_indexed_frame(AtomNativeFrame *native, unsigned pc)
{
    Frame *frame = native->frame;
    const Prototype *prototype = frame->function->prototype;
    Word get = prototype->code[pc], load = prototype->code[pc + 1];
    AtomValue *registers = frame->regs;
    return atom_native_index_project(native,
                                     pc,
                                     registers + a_of(get),
                                     registers + b_of(get),
                                     registers + c_of(get),
                                     registers + a_of(load),
                                     prototype->constants[x_of(load)]);
}

static void register_external(MIR_context_t context, const char *name, const void *function)
{
    void *address;
    _Static_assert(sizeof(Step) == sizeof(address) && sizeof(RecordPair) == sizeof(address) &&
                       sizeof(PackedSpan) == sizeof(address) && sizeof(FixedCall) == sizeof(address),
                   "MIR requires compatible native code pointers");
    memcpy(&address, function, sizeof(address));
    MIR_load_external(context, name, address);
}

static bool executable_memory(void)
{
    long page = sysconf(_SC_PAGESIZE);
    if (page <= 0)
    {
        return false;
    }
    size_t length = (size_t)page;
    void *memory = mmap(NULL, length, PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (memory == MAP_FAILED)
    {
        return false;
    }
    bool allowed = mprotect(memory, length, PROT_WRITE | PROT_EXEC) == 0 &&
                   mprotect(memory, length, PROT_READ | PROT_EXEC) == 0;
    munmap(memory, length);
    return allowed;
}

static bool jit_initialize(struct Jit *state)
{
    if (!executable_memory())
    {
        return false;
    }
    state->context = MIR_init();
    if (!state->context)
    {
        return false;
    }
    MIR_gen_init(state->context);
    MIR_gen_set_optimize_level(state->context, 1);
    const Step step = atom_native_step, tick = atom_native_tick, call = atom_native_call;
    const Step access = atom_native_access, iterate = atom_native_iterate;
    const Step project = project_indexed_frame;
    const FixedCall call_fixed = atom_native_call_fixed, call_scalar = atom_native_call_scalar;
    const Step call_plain = atom_native_call_plain, unmetered = unmetered_frame;
    const RecordPair pair = atom_native_record_pair;
    const PackedSpan span = packed_f64_span;
    register_external(state->context, "atom_next", &step);
    register_external(state->context, "atom_tick", &tick);
    register_external(state->context, "atom_unmetered", &unmetered);
    register_external(state->context, "atom_call", &call);
    register_external(state->context, "atom_call_plain", &call_plain);
    register_external(state->context, "atom_call_fixed", &call_fixed);
    register_external(state->context, "atom_call_scalar", &call_scalar);
    register_external(state->context, "atom_access", &access);
    register_external(state->context, "atom_project_indexed", &project);
    register_external(state->context, "atom_iterate", &iterate);
    register_external(state->context, "atom_record_pair", &pair);
    register_external(state->context, "atom_packed_span", &span);
    return true;
}

void jit_free(AtomVM *vm)
{
    if (!vm->jit)
    {
        return;
    }
    if (vm->jit->context)
    {
        MIR_gen_finish(vm->jit->context);
        MIR_finish(vm->jit->context);
    }
    vm->jit = NULL;
}

AtomNativeEntry jit_entry(AtomVM *vm, const Prototype *prototype, bool backedge)
{
    if (prototype->wide_code)
    {
        return NULL;
    }
    if (!vm->jit)
    {
        vm->jit = mem_alloc(sizeof(*vm->jit));
        if (!vm->jit)
        {
            vm->config.jit = false;
            return NULL;
        }
    }
    struct Jit *state = vm->jit;
    HotFunction *hot = state->functions;
    if (hot && hot->prototype != prototype)
    {
        HotFunction **link = &hot->next;
        while (*link && (*link)->prototype != prototype)
        {
            link = &(*link)->next;
        }
        hot = *link;
        if (hot)
        {
            *link = hot->next;
            hot->next = state->functions;
            state->functions = hot;
        }
    }
    if (!hot)
    {
        hot = mem_alloc(sizeof(*hot));
        if (!hot)
        {
            return NULL;
        }
        hot->prototype = prototype;
        hot->next = state->functions;
        state->functions = hot;
    }
    // MIR lowers the whole prototype. Larger functions need more loop activity to repay compilation.
    size_t backedge_threshold = 64 * (prototype->length + 1);
    if (!hot->attempted &&
        ((backedge && ++hot->backedges >= backedge_threshold) || (!backedge && ++hot->calls >= 8)))
    {
        hot->attempted = true;
        if (!vm->jit->context && !jit_initialize(vm->jit))
        {
            vm->config.jit = false;
            return NULL;
        }
        const AtomValue *sample =
            vm->frame && vm->frame->function->prototype == prototype ? vm->frame->regs : NULL;
        hot->entry = jit_compile(vm->jit->context, vm->jit->names++, prototype, sample);
        if (hot->entry)
        {
            ++vm->profile.jit_compilations;
        }
    }
    return hot->entry;
}
