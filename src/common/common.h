#ifndef ATOM_COMMON_H
#define ATOM_COMMON_H

#include "atom.h"
#include <limits.h>
#include <stdlib.h>
#include <string.h>

typedef struct
{
    uint32_t line, column;
} Location;

void mem_init(void);
void *mem_alloc(size_t size);
void *mem_atomic(size_t size);
static inline void *mem_array(size_t count, size_t size, bool atomic)
{
    if (count > SIZE_MAX / size)
    {
        return NULL;
    }
    return atomic ? mem_atomic(count * size) : mem_alloc(count * size);
}
void *mem_root(size_t size);
void mem_free(void *pointer);
void mem_collect(void);
bool mem_has_heap_limit(void);
typedef struct HeapBudget HeapBudget;
void heap_initialize(void);
HeapBudget *heap_new(size_t limit);
HeapBudget *heap_enter(HeapBudget *budget);
size_t heap_used(const HeapBudget *budget);
typedef struct
{
    size_t heap, free, unmapped, since_collection, total, collections;
} MemoryStats;

typedef struct Weak Weak;
void mem_stats(MemoryStats *out);
Weak *mem_weak(void *object);
void *mem_weak_get(Weak *weak);
void mem_finalize(void *pointer, void (*function)(void *, void *));
bool mem_grow(void **data, size_t *capacity, size_t need, size_t size, bool atomic);
char *mem_text(const char *data, size_t length);
void package_index_config(AtomConfig *config);

typedef struct
{
    char *data;
    size_t length, capacity;
} Buffer;

bool buf_write(Buffer *buffer, const char *data, size_t length);
bool buf_format(Buffer *buffer, const char *format, ...);

size_t utf8_read(const char *data, size_t length, uint32_t *scalar);
size_t utf8_write(char data[4], uint32_t scalar);
double parse_real(const char *text, char **end);
bool format_real(Buffer *buffer, double value);

bool utf8_count(const char *data, size_t length, size_t *count);

#endif
