#include "common.h"
#define GC_NO_THREAD_REDIRECTS
#include <gc.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdatomic.h>

#ifdef GC_THREADS
static _Thread_local bool attached;

static void initialize_memory(bool explicit_attach)
{
    static atomic_bool initialized;
    static atomic_flag lock = ATOMIC_FLAG_INIT;
    if (atomic_load_explicit(&initialized, memory_order_acquire))
    {
        return;
    }
    while (atomic_flag_test_and_set_explicit(&lock, memory_order_acquire))
    {
    }
    if (!atomic_load_explicit(&initialized, memory_order_relaxed))
    {
        // GC_INIT registers its caller. An explicit first attach owns that
        // registration when Atom starts the collector.
        bool owns_initial_thread = explicit_attach && !GC_is_init_called();
        heap_initialize();
        GC_INIT();
        GC_enable_incremental();
        GC_allow_register_threads();
        if (owns_initial_thread)
        {
            attached = GC_thread_is_registered();
        }
        atomic_store_explicit(&initialized, true, memory_order_release);
    }
    atomic_flag_clear_explicit(&lock, memory_order_release);
}

void mem_init(void)
{
    initialize_memory(false);
}

bool atom_thread_attach(void)
{
    initialize_memory(true);
    if (GC_thread_is_registered())
    {
        return true;
    }
    struct GC_stack_base base;
    if (GC_get_stack_base(&base) != GC_SUCCESS)
    {
        return false;
    }
    int status = GC_register_my_thread(&base);
    attached = status == GC_SUCCESS;
    return attached || status == GC_DUPLICATE;
}

void atom_thread_detach(void)
{
    if (attached)
    {
        GC_unregister_my_thread();
        attached = false;
    }
}
#else
void mem_init(void)
{
    if (!GC_is_init_called())
    {
        heap_initialize();
        GC_INIT();
    }
}

bool atom_thread_attach(void)
{
    mem_init();
    return true;
}

void atom_thread_detach(void)
{
}
#endif

struct Weak
{
    void *pointer;
};

void mem_stats(MemoryStats *out)
{
    struct GC_prof_stats_s stats;
    GC_get_prof_stats(&stats, sizeof(stats));
    *out = (MemoryStats){ stats.heapsize_full - stats.unmapped_bytes,
                          stats.free_bytes_full - stats.unmapped_bytes,
                          stats.unmapped_bytes,
                          stats.bytes_allocd_since_gc,
                          stats.allocd_bytes_before_gc + stats.bytes_allocd_since_gc,
                          stats.gc_no };
}

static atomic_bool heap_limited;

bool mem_has_heap_limit(void)
{
    return atomic_load_explicit(&heap_limited, memory_order_relaxed);
}

static void *set_heap_limit_locked(void *context)
{
    size_t limit = *(size_t *)context;
    GC_set_max_heap_size(limit);
    atomic_store_explicit(&heap_limited, limit != 0, memory_order_relaxed);
    return NULL;
}

void atom_set_heap_limit(size_t bytes)
{
    mem_init();
    GC_call_with_alloc_lock(set_heap_limit_locked, &bytes);
}

Weak *mem_weak(void *object)
{
    Weak *weak = mem_atomic(sizeof(*weak));
    if (!weak)
    {
        return NULL;
    }
    weak->pointer = object;
    int status = GC_general_register_disappearing_link(&weak->pointer, GC_base(object));
    return status == GC_SUCCESS || status == GC_DUPLICATE ? weak : NULL;
}

static void *weak_target(void *weak)
{
    return ((Weak *)weak)->pointer;
}

void *mem_weak_get(Weak *weak)
{
    return GC_call_with_alloc_lock(weak_target, weak);
}

void *mem_root(size_t size)
{
    return GC_malloc_uncollectable(size);
}
void mem_collect(void)
{
    GC_gcollect();
    GC_invoke_finalizers();
}

bool mem_grow(void **data, size_t *capacity, size_t need, size_t size, bool atomic)
{
    if (need <= *capacity)
    {
        return true;
    }
    if (need > SIZE_MAX / size)
    {
        return false;
    }
    const size_t limit = SIZE_MAX / size;
    size_t next = *capacity ? *capacity : (limit < 8 ? limit : 8);
    while (next < need)
    {
        next = next > limit / 2 ? limit : next * 2;
    }
    void *allocation = atomic ? mem_atomic(next * size) : mem_alloc(next * size);
    if (!allocation)
    {
        return false;
    }
    if (*capacity)
    {
        memcpy(allocation, *data, *capacity * size);
    }
    *data = allocation;
    *capacity = next;
    return true;
}

char *mem_text(const char *data, size_t length)
{
    if (length == SIZE_MAX)
    {
        return NULL;
    }
    char *text = mem_atomic(length + 1);
    if (!text)
    {
        return NULL;
    }
    if (length)
    {
        memcpy(text, data, length);
    }
    text[length] = '\0';
    return text;
}

bool buf_write(Buffer *buffer, const char *data, size_t length)
{
    if (length >= SIZE_MAX - buffer->length ||
        !mem_grow((void **)&buffer->data, &buffer->capacity, buffer->length + length + 1, 1, true))
    {
        return false;
    }
    if (length)
    {
        memcpy(buffer->data + buffer->length, data, length);
    }
    buffer->length += length;
    buffer->data[buffer->length] = '\0';
    return true;
}

bool buf_format(Buffer *buffer, const char *format, ...)
{
    char local[160];
    va_list args, copy;
    va_start(args, format);
    va_copy(copy, args);
    int size = vsnprintf(local, sizeof(local), format, args);
    va_end(args);
    bool ok = false;
    if (size >= 0 && (size_t)size < sizeof(local))
    {
        ok = buf_write(buffer, local, (size_t)size);
    }
    else if (size >= 0 && (size_t)size < SIZE_MAX - buffer->length &&
             mem_grow((void **)&buffer->data, &buffer->capacity, buffer->length + (size_t)size + 1, 1, true))
    {
        vsnprintf(buffer->data + buffer->length, (size_t)size + 1, format, copy);
        buffer->length += (size_t)size;
        ok = true;
    }
    va_end(copy);
    return ok;
}
