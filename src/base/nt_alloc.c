#include "base/nt_alloc.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

static bool nt_is_power_of_two(size_t x) { return x != 0 && (x & (x - 1)) == 0; }

static size_t nt_effective_align(size_t align)
{
    size_t min_align = sizeof(void *);
    if (align < min_align) {
        return min_align;
    }
    return align;
}

static void *nt_aligned_alloc(void *user, size_t size, size_t align)
{
    (void)user;
    if (size == 0u) {
        return NULL;
    }
    if (!nt_is_power_of_two(align)) {
        align = sizeof(void *);
    }
    size_t eff_align = nt_effective_align(align);
    size_t prefix = sizeof(void *) + sizeof(size_t);
    size_t extra = eff_align - 1u + prefix;
    if (size > SIZE_MAX - extra) {
        return NULL;
    }
    unsigned char *raw = (unsigned char *)malloc(size + extra);
    if (!raw) {
        return NULL;
    }
    uintptr_t base_addr = (uintptr_t)(raw + prefix);
    size_t misalign = (size_t)(base_addr & (uintptr_t)(eff_align - 1u));
    size_t pad = misalign ? (eff_align - misalign) : 0u;
    unsigned char *aligned = raw + prefix + pad;
    void **raw_slot = (void **)(aligned - sizeof(void *));
    size_t *align_slot = (size_t *)(aligned - prefix);
    *raw_slot = raw;
    *align_slot = eff_align;
    return aligned;
}

static void nt_aligned_free(void *user, void *ptr, size_t size)
{
    (void)user;
    (void)size;
    if (!ptr) {
        return;
    }
    unsigned char *aligned = (unsigned char *)ptr;
    void **raw_slot = (void **)(aligned - sizeof(void *));
    free(*raw_slot);
}

static void *nt_aligned_realloc(void *user, void *ptr, size_t old_size, size_t new_size,
                                size_t align)
{
    if (!ptr) {
        return nt_aligned_alloc(user, new_size, align);
    }
    if (new_size == 0u) {
        nt_aligned_free(user, ptr, old_size);
        return NULL;
    }

    unsigned char *aligned = (unsigned char *)ptr;
    size_t prefix = sizeof(void *) + sizeof(size_t);
    size_t old_align = *(const size_t *)(aligned - prefix);
    size_t eff_align = nt_is_power_of_two(align) ? nt_effective_align(align) : old_align;
    if (eff_align < old_align) {
        eff_align = old_align;
    }

    void *next = nt_aligned_alloc(user, new_size, eff_align);
    if (!next) {
        return NULL;
    }
    size_t copy_size = old_size < new_size ? old_size : new_size;
    if (copy_size > 0u) {
        memcpy(next, ptr, copy_size);
    }
    nt_aligned_free(user, ptr, old_size);
    return next;
}

nt_allocator nt_allocator_resolve(const nt_allocator *alloc)
{
    if (alloc && alloc->alloc && alloc->free) {
        return *alloc;
    }
    nt_allocator std_alloc = {
        .alloc = nt_aligned_alloc,
        .realloc = nt_aligned_realloc,
        .free = nt_aligned_free,
        .user = NULL,
    };
    return std_alloc;
}

void *nt_alloc(const nt_allocator *alloc, size_t size, size_t align)
{
    if (size == 0) {
        return NULL;
    }
    nt_allocator resolved = nt_allocator_resolve(alloc);
    if (!nt_is_power_of_two(align)) {
        align = sizeof(void *);
    }
    return resolved.alloc(resolved.user, size, align);
}

void *nt_calloc(const nt_allocator *alloc, size_t count, size_t elem_size, size_t align)
{
    if (count == 0 || elem_size == 0) {
        return NULL;
    }
    if (count > SIZE_MAX / elem_size) {
        return NULL;
    }
    size_t total = count * elem_size;
    void *ptr = nt_alloc(alloc, total, align);
    if (ptr) {
        memset(ptr, 0, total);
    }
    return ptr;
}

void *nt_realloc(const nt_allocator *alloc, void *ptr, size_t old_size, size_t new_size,
                 size_t align)
{
    nt_allocator resolved = nt_allocator_resolve(alloc);
    if (!nt_is_power_of_two(align)) {
        align = sizeof(void *);
    }
    if (resolved.realloc) {
        return resolved.realloc(resolved.user, ptr, old_size, new_size, align);
    }
    if (!ptr) {
        return resolved.alloc(resolved.user, new_size, align);
    }
    if (new_size == 0) {
        resolved.free(resolved.user, ptr, old_size);
        return NULL;
    }
    void *next = resolved.alloc(resolved.user, new_size, align);
    if (!next) {
        return NULL;
    }
    size_t copy_size = old_size < new_size ? old_size : new_size;
    if (copy_size > 0) {
        memcpy(next, ptr, copy_size);
    }
    resolved.free(resolved.user, ptr, old_size);
    return next;
}

void nt_free(const nt_allocator *alloc, void *ptr, size_t size)
{
    if (!ptr) {
        return;
    }
    nt_allocator resolved = nt_allocator_resolve(alloc);
    resolved.free(resolved.user, ptr, size);
}
