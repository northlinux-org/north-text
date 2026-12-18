#ifndef NT_BASE_NT_ARENA_H
#define NT_BASE_NT_ARENA_H

#include "base/nt_alloc.h"
#include "nt_base.h"

#include <stdbool.h>
#include <stddef.h>

typedef struct NtArenaBlock {
    struct NtArenaBlock *prev;
    unsigned char *buffer;
    size_t capacity;
    size_t offset;
    bool owned;
} NtArenaBlock;

typedef struct NtArena {
    NtArenaBlock base_block;
    NtArenaBlock *overflow;
    nt_allocator allocator;
    bool has_allocator;
    bool allow_grow;
    bool scratch_exhausted;
} NtArena;

typedef struct NtArenaTemp {
    NtArena *arena;
    NtArenaBlock *overflow_block;
    size_t offset;
} NtArenaTemp;

NtArena nt_arena_create(const nt_allocator *alloc, size_t initial_capacity, bool allow_grow);
NtArena nt_arena_from_scratch(nt_scratch scratch, const nt_allocator *fallback_alloc);
void nt_arena_destroy(NtArena *arena);
void nt_arena_reset(NtArena *arena);

void *nt_arena_alloc(NtArena *arena, size_t size, size_t align);
void *nt_arena_alloc_zero(NtArena *arena, size_t size, size_t align);

NtArenaTemp nt_arena_temp_begin(NtArena *arena);
void nt_arena_temp_end(NtArenaTemp temp);

bool nt_arena_is_exhausted(const NtArena *arena);
nt_status nt_arena_last_failure_status(const NtArena *arena);

#define nt_arena_push_type(arena, Type)                                                            \
    ((Type *)nt_arena_alloc((arena), sizeof(Type), _Alignof(Type)))

#define nt_arena_push_array(arena, Type, count)                                                    \
    (((count) <= SIZE_MAX / sizeof(Type))                                                          \
         ? ((Type *)nt_arena_alloc((arena), sizeof(Type) * (count), _Alignof(Type)))               \
         : NULL)

#define nt_arena_push_array_zero(arena, Type, count)                                               \
    (((count) <= SIZE_MAX / sizeof(Type))                                                          \
         ? ((Type *)nt_arena_alloc_zero((arena), sizeof(Type) * (count), _Alignof(Type)))          \
         : NULL)

#endif
