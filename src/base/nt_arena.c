#include "base/nt_arena.h"

#include <stdint.h>
#include <string.h>

#if defined(__SANITIZE_ADDRESS__) || (defined(__has_feature) && __has_feature(address_sanitizer))
#include <sanitizer/asan_interface.h>
#else
#define ASAN_POISON_MEMORY_REGION(addr, size) ((void)(addr), (void)(size))
#define ASAN_UNPOISON_MEMORY_REGION(addr, size) ((void)(addr), (void)(size))
#endif

#define NT_ARENA_DEFAULT_ALIGN sizeof(void *)

static bool nt_arena_is_pow2(size_t align) { return align != 0 && (align & (align - 1)) == 0; }

static NtArenaBlock *nt_arena_active_block(NtArena *arena)
{
    if (arena->overflow) {
        return arena->overflow;
    }
    return arena->base_block.buffer ? &arena->base_block : NULL;
}

NtArena nt_arena_create(const nt_allocator *alloc, size_t initial_capacity, bool allow_grow)
{
    NtArena arena = {0};
    arena.allocator = nt_allocator_resolve(alloc);
    arena.has_allocator = true;
    arena.allow_grow = allow_grow;

    if (initial_capacity == 0) {
        return arena;
    }

    unsigned char *buf =
        (unsigned char *)nt_alloc(&arena.allocator, initial_capacity, _Alignof(max_align_t));
    if (!buf) {
        return arena;
    }

    arena.base_block.buffer = buf;
    arena.base_block.capacity = initial_capacity;
    arena.base_block.offset = 0;
    arena.base_block.owned = true;
    ASAN_POISON_MEMORY_REGION(buf, initial_capacity);
    return arena;
}

NtArena nt_arena_from_scratch(nt_scratch scratch, const nt_allocator *fallback_alloc)
{
    NtArena arena = {0};
    if (fallback_alloc) {
        arena.allocator = nt_allocator_resolve(fallback_alloc);
        arena.has_allocator = true;
        arena.allow_grow = true;
    }

    if (scratch.data && scratch.size > 0) {
        arena.base_block.buffer = (unsigned char *)scratch.data;
        arena.base_block.capacity = scratch.size;
        arena.base_block.offset = 0;
        arena.base_block.owned = false;
        ASAN_POISON_MEMORY_REGION(arena.base_block.buffer, scratch.size);
    }
    return arena;
}

static void nt_arena_free_block(const NtArena *arena, NtArenaBlock *block)
{
    if (!block) {
        return;
    }
    if (block->buffer) {
        ASAN_UNPOISON_MEMORY_REGION(block->buffer, block->capacity);
    }
    if (block == &arena->base_block) {
        if (block->owned && block->buffer) {
            nt_free(&arena->allocator, block->buffer, block->capacity);
        }
        return;
    }
    if (block->owned && block->buffer) {
        nt_free(&arena->allocator, block->buffer, block->capacity);
    }
    nt_free(&arena->allocator, block, sizeof(*block));
}

void nt_arena_destroy(NtArena *arena)
{
    if (!arena) {
        return;
    }

    NtArenaBlock *block = arena->overflow;
    while (block) {
        NtArenaBlock *prev = block->prev;
        nt_arena_free_block(arena, block);
        block = prev;
    }
    nt_arena_free_block(arena, &arena->base_block);

    memset(arena, 0, sizeof(*arena));
}

void nt_arena_reset(NtArena *arena)
{
    if (!arena) {
        return;
    }

    NtArenaBlock *block = arena->overflow;
    while (block) {
        NtArenaBlock *prev = block->prev;
        nt_arena_free_block(arena, block);
        block = prev;
    }

    arena->overflow = NULL;
    arena->base_block.offset = 0;
    if (arena->base_block.buffer) {
        ASAN_POISON_MEMORY_REGION(arena->base_block.buffer, arena->base_block.capacity);
    }
    arena->scratch_exhausted = false;
}

static void *nt_arena_try_block(NtArenaBlock *block, size_t size, size_t align)
{
    if (!block || !block->buffer) {
        return NULL;
    }
    uintptr_t cur = (uintptr_t)(block->buffer + block->offset);
    size_t misalign = (size_t)(cur & (uintptr_t)(align - 1u));
    size_t padding = misalign ? (align - misalign) : 0u;
    size_t remaining = block->capacity - block->offset;
    if (padding > remaining || size > remaining - padding) {
        return NULL;
    }
    unsigned char *ptr = block->buffer + block->offset + padding;
    block->offset += padding + size;
    ASAN_UNPOISON_MEMORY_REGION(ptr, size);
    return ptr;
}

void *nt_arena_alloc(NtArena *arena, size_t size, size_t align)
{
    if (!arena || size == 0) {
        return NULL;
    }
    if (align == 0) {
        align = NT_ARENA_DEFAULT_ALIGN;
    }
    if (!nt_arena_is_pow2(align)) {
        return NULL;
    }

    NtArenaBlock *active = nt_arena_active_block(arena);
    void *ptr = nt_arena_try_block(active, size, align);
    if (ptr) {
        return ptr;
    }

    if (!arena->allow_grow || !arena->has_allocator) {
        arena->scratch_exhausted = true;
        return NULL;
    }

    size_t prev_cap = active ? active->capacity : 4096u;
    size_t next_cap = prev_cap <= SIZE_MAX / 2u ? prev_cap * 2u : SIZE_MAX;
    size_t min_needed = size;
    if (align - 1u <= SIZE_MAX - size) {
        min_needed = size + align - 1u;
    }
    if (next_cap < min_needed) {
        next_cap = min_needed;
    }

    NtArenaBlock *new_block =
        (NtArenaBlock *)nt_alloc(&arena->allocator, sizeof(*new_block), _Alignof(NtArenaBlock));
    if (!new_block) {
        return NULL;
    }
    unsigned char *new_buf = (unsigned char *)nt_alloc(&arena->allocator, next_cap, align);
    if (!new_buf) {
        nt_free(&arena->allocator, new_block, sizeof(*new_block));
        return NULL;
    }

    new_block->prev = arena->overflow;
    new_block->buffer = new_buf;
    new_block->capacity = next_cap;
    new_block->offset = 0;
    new_block->owned = true;
    arena->overflow = new_block;
    ASAN_POISON_MEMORY_REGION(new_buf, next_cap);

    return nt_arena_try_block(new_block, size, align);
}

void *nt_arena_alloc_zero(NtArena *arena, size_t size, size_t align)
{
    void *ptr = nt_arena_alloc(arena, size, align);
    if (ptr) {
        memset(ptr, 0, size);
    }
    return ptr;
}

NtArenaTemp nt_arena_temp_begin(NtArena *arena)
{
    NtArenaTemp temp = {0};
    if (!arena) {
        return temp;
    }
    NtArenaBlock *active = nt_arena_active_block(arena);
    temp.arena = arena;
    temp.overflow_block = arena->overflow;
    temp.offset = active ? active->offset : 0;
    return temp;
}

void nt_arena_temp_end(NtArenaTemp temp)
{
    NtArena *arena = temp.arena;
    if (!arena) {
        return;
    }

    while (arena->overflow && arena->overflow != temp.overflow_block) {
        NtArenaBlock *prev = arena->overflow->prev;
        nt_arena_free_block(arena, arena->overflow);
        arena->overflow = prev;
    }

    NtArenaBlock *active = nt_arena_active_block(arena);
    if (active && temp.offset <= active->offset) {
        size_t rolled_back = active->offset - temp.offset;
        if (rolled_back > 0u) {
            ASAN_POISON_MEMORY_REGION(active->buffer + temp.offset, rolled_back);
        }
        active->offset = temp.offset;
    }
}

bool nt_arena_is_exhausted(const NtArena *arena)
{
    return arena ? arena->scratch_exhausted : false;
}

nt_status nt_arena_last_failure_status(const NtArena *arena)
{
    if (!arena) {
        return NT_ERR_INVALID_ARGUMENT;
    }
    if (arena->scratch_exhausted) {
        return NT_ERR_SCRATCH_EXHAUSTED;
    }
    return NT_ERR_OUT_OF_MEMORY;
}
