#include "common/common.h"
#include "common/gc_alloc.h"
#include <pthread.h>
#include <stdio.h>

typedef struct
{
    unsigned char bytes[128];
} Payload;

typedef struct
{
    Payload *payload;
} Parent;

typedef struct
{
    HeapBudget *budget;
    MemDescriptor descriptor;
    void **short_link, **long_link;
    Payload *restored;
    size_t charged;
} Probe;

static void require(bool condition, const char *message)
{
    if (!condition)
    {
        fprintf(stderr, "%s\n", message);
        exit(EXIT_FAILURE);
    }
}

static void GC_CALLBACK restore_payload(void *object, void *context)
{
    const Parent *parent = object;
    Probe *probe = context;
    probe->restored = parent->payload;
}

static void *register_finalizer(void *context)
{
    Probe *probe = context;
    require(atom_thread_attach(), "Could not attach the diagnostic thread.");
    HeapBudget *saved = heap_enter(probe->budget);
    Payload *payload = mem_alloc_typed(sizeof(*payload), &probe->descriptor);
    heap_enter(saved);
    require(payload != NULL, "Could not allocate the metered payload.");
    probe->charged = heap_used(probe->budget);
    payload->bytes[0] = 42;

    Parent *parent = GC_malloc(sizeof(*parent));
    require(parent != NULL, "Could not allocate the host's finalizable object.");
    parent->payload = payload;

    void *base = GC_base(payload);
    *probe->short_link = payload;
    *probe->long_link = payload;
    require(GC_general_register_disappearing_link(probe->short_link, base) == GC_SUCCESS,
            "Could not register the disappearing link.");
    require(GC_register_long_link(probe->long_link, base) == GC_SUCCESS, "Could not register the long link.");
    GC_finalization_proc previous = restore_payload;
    GC_register_finalizer_no_order(parent, restore_payload, probe, &previous, NULL);
    require(previous == NULL, "Could not register the host finalizer.");

    // A separate thread lets collection run after the setup stack stops being a root.
    atom_thread_detach();
    return NULL;
}

int main(void)
{
    require(atom_thread_attach(), "Could not initialize the collector.");
    require(GC_get_java_finalization(),
            "This diagnostic expects the bundled collector's Java finalization mode.");
    Probe *probe = mem_root(sizeof(*probe));
    require(probe != NULL, "Could not allocate the diagnostic root.");
    probe->budget = heap_new(4096);
    probe->short_link = GC_malloc_atomic(sizeof(*probe->short_link));
    probe->long_link = GC_malloc_atomic(sizeof(*probe->long_link));
    require(probe->budget && probe->short_link && probe->long_link, "Could not initialize the diagnostic.");
    GC_word bitmap[MEM_BITMAP_SIZE(Payload)] = { 0 };
    probe->descriptor = mem_descriptor(bitmap, GC_WORD_LEN(Payload));

    pthread_t thread;
    require(pthread_create(&thread, NULL, register_finalizer, probe) == 0,
            "Could not start the diagnostic thread.");
    require(pthread_join(thread, NULL) == 0, "Could not join the diagnostic thread.");
    require(probe->charged >= sizeof(Payload), "The payload was not charged to the test budget.");
    for (unsigned attempt = 0; attempt < 5 && !probe->restored; ++attempt)
    {
        mem_collect();
    }
    require(probe->restored && probe->restored->bytes[0] == 42,
            "The host finalizer did not restore the payload.");
    require(!*probe->short_link && *probe->long_link == probe->restored,
            "The weak links did not show resurrection.");

    printf("Restored payload %u, disappearing link cleared, long link live\n",
           (unsigned)probe->restored->bytes[0]);
    printf("Managed charge before collection %zu bytes, after restoration %zu bytes\n",
           probe->charged,
           heap_used(probe->budget));
    GC_unregister_long_link(probe->long_link);
    mem_free(probe);
    atom_thread_detach();
    return EXIT_SUCCESS;
}
