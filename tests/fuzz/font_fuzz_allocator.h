#ifndef NT_TEST_FONT_FUZZ_ALLOCATOR_H
#define NT_TEST_FONT_FUZZ_ALLOCATOR_H

#include "base/nt_alloc.h"

#define MAX_FUZZ_ALLOCATION (8u * 1024u * 1024u)

static inline void *bounded_alloc(void *user, size_t size, size_t align)
{
    return size <= MAX_FUZZ_ALLOCATION ? nt_alloc(user, size, align) : NULL;
}

static inline void *bounded_realloc(void *user, void *ptr, size_t old, size_t size, size_t align)
{
    return size <= MAX_FUZZ_ALLOCATION ? nt_realloc(user, ptr, old, size, align) : NULL;
}

static inline void bounded_free(void *user, void *ptr, size_t size) { nt_free(user, ptr, size); }

static inline nt_allocator fuzz_allocator(nt_allocator *base)
{
    *base = nt_allocator_resolve(NULL);
    return (nt_allocator){bounded_alloc, bounded_realloc, bounded_free, base};
}

#endif
