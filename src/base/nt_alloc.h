#ifndef NT_BASE_NT_ALLOC_H
#define NT_BASE_NT_ALLOC_H

#include "nt_base.h"

#include <stddef.h>

nt_allocator nt_allocator_resolve(const nt_allocator *alloc);
void *nt_alloc(const nt_allocator *alloc, size_t size, size_t align);
void *nt_calloc(const nt_allocator *alloc, size_t count, size_t elem_size, size_t align);
void *nt_realloc(const nt_allocator *alloc, void *ptr, size_t old_size, size_t new_size,
                 size_t align);
void nt_free(const nt_allocator *alloc, void *ptr, size_t size);

#endif
