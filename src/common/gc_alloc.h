#ifndef ATOM_GC_ALLOC_H
#define ATOM_GC_ALLOC_H

#ifndef GC_NO_THREAD_REDIRECTS
#define GC_NO_THREAD_REDIRECTS
#endif
#include <gc_typed.h>

typedef struct
{
    GC_descr plain, budgeted;
} MemDescriptor;

// Leave one bitmap word for the budget header when constructing both descriptors.
#define MEM_BITMAP_SIZE(type) (GC_BITMAP_SIZE(type) + 1)

MemDescriptor mem_descriptor(GC_word *bitmap, size_t length);
void *mem_alloc_typed(size_t size, const MemDescriptor *descriptor);

#endif
