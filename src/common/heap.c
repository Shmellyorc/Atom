#include "common.h"
#include "gc_alloc.h"
#include <stdatomic.h>

struct HeapBudget
{
    size_t limit;
    atomic_size_t used;
};

typedef union
{
    max_align_t alignment;
    struct
    {
        size_t bytes;
        void (*finalize)(void *, void *);
    } charge;
} Allocation;

typedef enum
{
    ALLOCATION_SCANNED,
    ALLOCATION_ATOMIC,
    ALLOCATION_TYPED
} AllocationKind;

static _Thread_local HeapBudget *active;
static _Thread_local bool collecting;

void heap_initialize(void)
{
    GC_register_displacement(sizeof(Allocation));
}

MemDescriptor mem_descriptor(GC_word *bitmap, size_t length)
{
    _Static_assert(sizeof(Allocation) % sizeof(GC_word) == 0 && GC_WORD_LEN(Allocation) < GC_WORDSZ,
                   "the budget header must fit within one bitmap word");
    MemDescriptor descriptor = { .plain = GC_make_descriptor(bitmap, length) };
    const size_t prefix = GC_WORD_LEN(Allocation);
    size_t words = (length + GC_WORDSZ - 1) / GC_WORDSZ;
    bitmap[words] = 0;
    // The header contains a byte count and an optional C finalizer, with no managed references.
    for (size_t i = words; i > 0; --i)
    {
        bitmap[i] = (bitmap[i] << prefix) | (bitmap[i - 1] >> (GC_WORDSZ - prefix));
    }
    bitmap[0] <<= prefix;
    descriptor.budgeted = GC_make_descriptor(bitmap, length + prefix);
    return descriptor;
}

HeapBudget *heap_new(size_t limit)
{
    HeapBudget *budget = GC_malloc_atomic(sizeof(*budget));
    if (budget)
    {
        budget->limit = limit;
        atomic_init(&budget->used, 0);
    }
    return budget;
}

HeapBudget *heap_enter(HeapBudget *budget)
{
    HeapBudget *saved = active;
    active = budget;
    return saved;
}

size_t heap_used(const HeapBudget *budget)
{
    return budget ? atomic_load_explicit(&budget->used, memory_order_relaxed) : 0;
}

static bool reserve(HeapBudget *budget, size_t bytes)
{
    size_t used = heap_used(budget);
    while (bytes <= budget->limit - used)
    {
        if (atomic_compare_exchange_weak_explicit(
                &budget->used, &used, used + bytes, memory_order_relaxed, memory_order_relaxed))
        {
            return true;
        }
    }
    return false;
}

static void release_allocation(void *base, void *context)
{
    Allocation *allocation = base;
    HeapBudget *budget = context;
    HeapBudget *saved = heap_enter(budget);
    if (allocation->charge.finalize)
    {
        allocation->charge.finalize(allocation + 1, NULL);
    }
    heap_enter(saved);
    atomic_fetch_sub_explicit(&budget->used, allocation->charge.bytes, memory_order_relaxed);
}

static void *allocate_managed(size_t size, AllocationKind kind, GC_descr descriptor)
{
    switch (kind)
    {
    case ALLOCATION_ATOMIC:
        return GC_malloc_atomic(size);
    case ALLOCATION_TYPED:
        return GC_malloc_explicitly_typed(size, descriptor);
    case ALLOCATION_SCANNED:
        return GC_malloc(size);
    }
    return NULL;
}

static void *allocate_budgeted(HeapBudget *budget, size_t size, AllocationKind kind, GC_descr descriptor)
{
    if (!size)
    {
        size = 1;
    }
    if (size > SIZE_MAX - sizeof(Allocation))
    {
        return NULL;
    }
    size_t bytes = sizeof(Allocation) + size;
    if (bytes > budget->limit)
    {
        return NULL;
    }
    if (!reserve(budget, bytes))
    {
        if (collecting)
        {
            return NULL;
        }
        collecting = true;
        mem_collect();
        collecting = false;
        if (!reserve(budget, bytes))
        {
            return NULL;
        }
    }

    Allocation *allocation = allocate_managed(bytes, kind, descriptor);
    if (!allocation)
    {
        atomic_fetch_sub_explicit(&budget->used, bytes, memory_order_relaxed);
        return NULL;
    }
    allocation->charge.bytes = bytes;
    allocation->charge.finalize = NULL;
    GC_finalization_proc previous = release_allocation;
    // The collector keeps the finalizer's client data alive even for atomic allocations.
    GC_register_finalizer_no_order(allocation, release_allocation, budget, &previous, NULL);
    if (previous)
    {
        GC_free(allocation);
        atomic_fetch_sub_explicit(&budget->used, bytes, memory_order_relaxed);
        return NULL;
    }
    return allocation + 1;
}

void *mem_alloc(size_t size)
{
    HeapBudget *budget = active;
    return budget ? allocate_budgeted(budget, size, ALLOCATION_SCANNED, 0) : GC_malloc(size);
}

void *mem_alloc_typed(size_t size, const MemDescriptor *descriptor)
{
    HeapBudget *budget = active;
    return budget ? allocate_budgeted(budget, size, ALLOCATION_TYPED, descriptor->budgeted)
                  : GC_malloc_explicitly_typed(size, descriptor->plain);
}

void *mem_atomic(size_t size)
{
    HeapBudget *budget = active;
    return budget ? allocate_budgeted(budget, size, ALLOCATION_ATOMIC, 0) : GC_malloc_atomic(size);
}

void mem_finalize(void *pointer, void (*function)(void *, void *))
{
    Allocation *base = GC_base(pointer);
    if (base && (void *)(base + 1) == pointer)
    {
        base->charge.finalize = function;
    }
    else
    {
        GC_register_finalizer_no_order(pointer, function, NULL, NULL, NULL);
    }
}

void mem_free(void *pointer)
{
    if (!pointer)
    {
        return;
    }
    Allocation *base = GC_base(pointer);
    if (base && (void *)(base + 1) == pointer)
    {
        void *budget = NULL;
        GC_register_finalizer_no_order(base, NULL, NULL, NULL, &budget);
        if (budget)
        {
            release_allocation(base, budget);
        }
        GC_free(base);
    }
    else
    {
        GC_free(pointer);
    }
}
