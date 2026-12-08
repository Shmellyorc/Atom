#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

typedef struct
{
    _Atomic uint64_t started, completed, elapsed_ns, longest_ns, slow_calls, ready_calls;
    _Atomic uint64_t zero_timeout, finite_timeout, infinite_timeout;
} AtomKeventMetrics;

static void *atom_map_measurements(const char *environment, size_t size, int protection)
{
    const char *path = getenv(environment);
    if (!path)
    {
        return NULL;
    }
    int fd = open(path, (protection & PROT_WRITE ? O_RDWR : O_RDONLY) | O_CLOEXEC);
    if (fd < 0)
    {
        return NULL;
    }
    struct stat status;
    void *mapping = MAP_FAILED;
    if (fstat(fd, &status) == 0 && status.st_size == (off_t)size)
    {
        mapping = mmap(NULL, size, protection, MAP_SHARED, fd, 0);
    }
    close(fd);
    return mapping == MAP_FAILED ? NULL : mapping;
}

static int atom_observe_kevent(int fd,
                              const struct kevent *changes,
                              int change_count,
                              struct kevent *events,
                              int event_count,
                              const struct timespec *timeout)
{
    static bool initialized;
    static const _Atomic uint64_t *poll;
    static AtomKeventMetrics *metrics;
    if (!pthread_main_np())
    {
        return kevent(fd, changes, change_count, events, event_count, timeout);
    }
    if (!initialized)
    {
        initialized = true;
        poll = atom_map_measurements("ATOM_DEBUG_POLL_METRICS_PATH", 6 * sizeof(uint64_t), PROT_READ);
        metrics = atom_map_measurements("ATOM_DEBUG_KEVENT_METRICS_PATH", sizeof(*metrics), PROT_READ | PROT_WRITE);
    }
    if (!metrics || !poll || atomic_load_explicit(poll, memory_order_relaxed) ==
                                 atomic_load_explicit(poll + 1, memory_order_relaxed))
    {
        return kevent(fd, changes, change_count, events, event_count, timeout);
    }

    _Atomic uint64_t *timeout_count = !timeout ? &metrics->infinite_timeout
                                     : timeout->tv_sec || timeout->tv_nsec ? &metrics->finite_timeout
                                                                           : &metrics->zero_timeout;
    atomic_store_explicit(timeout_count, atomic_load_explicit(timeout_count, memory_order_relaxed) + 1,
                          memory_order_relaxed);
    uint64_t next = atomic_load_explicit(&metrics->completed, memory_order_relaxed) + 1;
    uint64_t begin = uv_hrtime();
    atomic_store_explicit(&metrics->started, next, memory_order_release);
    int count = kevent(fd, changes, change_count, events, event_count, timeout);
    int error = errno;
    uint64_t duration = uv_hrtime() - begin;
    atomic_store_explicit(&metrics->elapsed_ns,
                          atomic_load_explicit(&metrics->elapsed_ns, memory_order_relaxed) + duration,
                          memory_order_relaxed);
    if (duration > atomic_load_explicit(&metrics->longest_ns, memory_order_relaxed))
    {
        atomic_store_explicit(&metrics->longest_ns, duration, memory_order_relaxed);
    }
    if (duration >= 1000000)
    {
        atomic_store_explicit(&metrics->slow_calls,
                              atomic_load_explicit(&metrics->slow_calls, memory_order_relaxed) + 1,
                              memory_order_relaxed);
    }
    if (count > 0)
    {
        atomic_store_explicit(&metrics->ready_calls,
                              atomic_load_explicit(&metrics->ready_calls, memory_order_relaxed) + 1,
                              memory_order_relaxed);
    }
    atomic_store_explicit(&metrics->completed, next, memory_order_release);
    errno = error;
    return count;
}
