#ifndef ATOM_GC_ALLOC_H
#define ATOM_GC_ALLOC_H

#ifndef GC_NO_THREAD_REDIRECTS
#define GC_NO_THREAD_REDIRECTS
#endif
#include <gc_typed.h>

void *mem_alloc_typed(size_t size, GC_descr descriptor);

#endif
