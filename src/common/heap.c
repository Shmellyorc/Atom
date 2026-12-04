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

static _Thread_local HeapBudget *active;
static _Thread_local bool collecting;

void heap_initialize(void)
{
    GC_register_displacement(sizeof(Allocation));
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

static void *allocate(size_t size, bool atomic)
{
    HeapBudget *budget = active;
    if (!budget)
    {
        return atomic ? GC_malloc_atomic(size) : GC_malloc(size);
    }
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

    Allocation *allocation = atomic ? GC_malloc_atomic(bytes) : GC_malloc(bytes);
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
    return allocate(size, false);
}
void *mem_alloc_typed(size_t size, GC_descr descriptor)
{
    // Budgeted objects also carry a charge and its finalizer.
    return active ? mem_alloc(size) : GC_malloc_explicitly_typed(size, descriptor);
}

void *mem_atomic(size_t size)
{
    return allocate(size, true);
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
