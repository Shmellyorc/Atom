#define _POSIX_C_SOURCE 200809L
#include "runtime/runtime.h"
#include <gc.h>
#include <inttypes.h>
#include <stdio.h>
#include <time.h>

typedef struct
{
    uint64_t start, total;
    size_t count;
} Phase;

static Phase mark, reclaim, pause;

static uint64_t now(void)
{
    struct timespec stamp;
    if (clock_gettime(CLOCK_MONOTONIC, &stamp))
    {
        abort();
    }
    return (uint64_t)stamp.tv_sec * 1000000000 + (uint64_t)stamp.tv_nsec;
}

static void end_phase(Phase *phase)
{
    if (phase->start)
    {
        phase->total += now() - phase->start;
        phase->start = 0;
        ++phase->count;
    }
}

static void observe(GC_EventType event)
{
    switch (event)
    {
    case GC_EVENT_MARK_START:
        mark.start = now();
        break;
    case GC_EVENT_MARK_END:
        end_phase(&mark);
        break;
    case GC_EVENT_RECLAIM_START:
        reclaim.start = now();
        break;
    case GC_EVENT_RECLAIM_END:
        end_phase(&reclaim);
        break;
    case GC_EVENT_POST_STOP_WORLD:
        pause.start = now();
        break;
    case GC_EVENT_PRE_START_WORLD:
        end_phase(&pause);
        break;
    default:
        break;
    }
}

static void checked(AtomStatus status)
{
    if (status != ATOM_OK)
    {
        abort();
    }
}

static uint64_t allocate_raw(size_t count)
{
    uint64_t checksum = 0;
    for (size_t i = 0; i < count; ++i)
    {
        void *node = mem_alloc(sizeof(Table) + 2 * sizeof(Entry));
        if (!node)
        {
            abort();
        }
        checksum += i;
        GC_reachable_here(node);
    }
    return checksum;
}

static uint64_t allocate_nodes(AtomVM *vm, size_t count, AtomValue key, AtomValue link)
{
    uint64_t checksum = 0;
    for (size_t i = 0; i < count; ++i)
    {
        AtomValue node, value;
        checked(table_new(ATOM_DICT, &node));
        checked(table_store(vm, node, key, atom_int((int64_t)i)));
        checked(table_store(vm, node, link, node));
        if (!table_lookup(node, link, &value) || !table_lookup(value, key, &value))
        {
            abort();
        }
        checksum += (uint64_t)value.as.integer;
    }
    return checksum;
}

int main(int argc, char **argv)
{
    if (argc != 4 || (strcmp(argv[1], "raw") && strcmp(argv[1], "nodes")) ||
        (strcmp(argv[2], "on") && strcmp(argv[2], "off")))
    {
        fprintf(stderr, "usage: atom-collector raw|nodes on|off COUNT\n");
        return 2;
    }
    size_t count = strtoull(argv[3], NULL, 10);
    if (!count || count > 10000000)
    {
        return 2;
    }
    bool raw = !strcmp(argv[1], "raw");
    bool automatic = !strcmp(argv[2], "on");
    AtomVM *vm = atom_vm_new(NULL);
    if (!vm)
    {
        abort();
    }
    AtomValue key, link;
    checked(atom_string("value", 5, &key));
    checked(atom_string("next", 4, &link));
    atom_collect(vm);
    GC_set_on_collection_event(observe);
    if (!automatic)
    {
        GC_disable();
    }
    size_t before = GC_get_total_bytes();
    uint64_t started = now();
    uint64_t checksum = raw ? allocate_raw(count) : allocate_nodes(vm, count, key, link);
    uint64_t elapsed = now() - started;
    size_t allocated = GC_get_total_bytes() - before;
    if (!automatic)
    {
        GC_enable();
    }
    GC_set_on_collection_event(NULL);
    started = now();
    atom_collect(vm);
    uint64_t forced = now() - started;
    printf("%" PRIu64 " %.6f %zu %.6f %.6f %.6f %zu %.6f\n",
           checksum,
           elapsed / 1e6,
           allocated,
           mark.total / 1e6,
           reclaim.total / 1e6,
           pause.total / 1e6,
           pause.count,
           forced / 1e6);
    atom_vm_free(vm);
    return checksum == (uint64_t)count * (count - 1) / 2 ? 0 : 1;
}
