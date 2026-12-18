#ifndef NT_BASE_NT_COLLECTIONS_H
#define NT_BASE_NT_COLLECTIONS_H

#include "base/nt_alloc.h"
#include "base/nt_str8.h"

#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* 1. Allocator-backed Stretchy Buffer */

typedef struct NtBufferHeader {
    nt_allocator allocator;
    size_t capacity;
    size_t count;
} NtBufferHeader;

#define nt_sb__header(b) ((NtBufferHeader *)((char *)(b) - sizeof(NtBufferHeader)))
#define nt_sb__need_grow(b, n)                                                                     \
    ((b) == NULL || (n) > nt_sb__header(b)->capacity - nt_sb__header(b)->count)
#define nt_sb__maybe_grow(alloc, b, n)                                                             \
    (nt_sb__need_grow((b), (n))                                                                    \
         ? nt_sb__grow((alloc), (void **)&(b), (n), sizeof(*(b)), _Alignof(max_align_t))           \
         : 1)

#define nt_sb_count(b) ((b) ? nt_sb__header(b)->count : 0)
#define nt_sb_capacity(b) ((b) ? nt_sb__header(b)->capacity : 0)
#define nt_sb_push(alloc, b, v)                                                                    \
    (nt_sb__maybe_grow((alloc), (b), 1) ? ((b)[nt_sb__header(b)->count++] = (v), 1) : 0)
#define nt_sb_reserve(alloc, b, n) nt_sb__maybe_grow((alloc), (b), (n))
#define nt_sb_pop(b)                                                                               \
    (assert((b) != NULL && nt_sb__header(b)->count > 0), (b)[--nt_sb__header(b)->count])
#define nt_sb_last(b)                                                                              \
    (assert((b) != NULL && nt_sb__header(b)->count > 0), (b)[nt_sb__header(b)->count - 1])
#define nt_sb_clear(b) ((b) ? (nt_sb__header(b)->count = 0) : (size_t)0)
#define nt_sb_free(b) ((b) ? (nt_sb__free_impl((void **)&(b), sizeof(*(b)))) : (void)0)

int nt_sb__grow(const nt_allocator *alloc, void **buf, size_t increment, size_t item_size,
                size_t item_align);
void nt_sb__free_impl(void **buf, size_t item_size);

/* 2. Open-Addressing Hash Map (FNV-1a, power-of-two capacity, tombstone deletion) */

typedef enum NtSlotState {
    NT_SLOT_EMPTY = 0,
    NT_SLOT_OCCUPIED = 1,
    NT_SLOT_TOMBSTONE = 2
} NtSlotState;

typedef struct NtHashSlot {
    uint8_t *key_bytes;
    size_t key_len;
    uint32_t hash;
    NtSlotState state;
    uintptr_t value;
} NtHashSlot;

typedef struct NtHashMap {
    nt_allocator allocator;
    NtHashSlot *slots;
    size_t capacity;
    size_t count;
    size_t tombstones;
} NtHashMap;

NtHashMap nt_hash_map_create(const nt_allocator *alloc, size_t initial_capacity);
void nt_hash_map_destroy(NtHashMap *map);
bool nt_hash_map_set_bytes(NtHashMap *map, NtString8 key, uintptr_t value);
bool nt_hash_map_get_bytes(const NtHashMap *map, NtString8 key, uintptr_t *out_val);
bool nt_hash_map_delete_bytes(NtHashMap *map, NtString8 key);

static inline bool nt_hash_map_set(NtHashMap *map, const char *key, uintptr_t value)
{
    if (!key) {
        return false;
    }
    return nt_hash_map_set_bytes(map, nt_str8_from_cstr(key), value);
}

static inline bool nt_hash_map_get(const NtHashMap *map, const char *key, uintptr_t *out_val)
{
    if (!key) {
        return false;
    }
    return nt_hash_map_get_bytes(map, nt_str8_from_cstr(key), out_val);
}

static inline bool nt_hash_map_delete(NtHashMap *map, const char *key)
{
    if (!key) {
        return false;
    }
    return nt_hash_map_delete_bytes(map, nt_str8_from_cstr(key));
}

/* 3. Circular Ring Buffer */

typedef struct NtRingBuffer {
    nt_allocator allocator;
    uint8_t *buffer;
    size_t capacity;
    size_t mask;
    size_t head;
    size_t tail;
} NtRingBuffer;

NtRingBuffer nt_ring_buffer_create(const nt_allocator *alloc, size_t capacity);
void nt_ring_buffer_destroy(NtRingBuffer *rb);

static inline size_t nt_ring_buffer_count(const NtRingBuffer *rb)
{
    return rb ? (rb->head - rb->tail) : 0;
}

static inline size_t nt_ring_buffer_available(const NtRingBuffer *rb)
{
    return rb ? (rb->capacity - nt_ring_buffer_count(rb)) : 0;
}

static inline bool nt_ring_buffer_push(NtRingBuffer *rb, uint8_t byte)
{
    if (!rb || !rb->buffer || nt_ring_buffer_count(rb) == rb->capacity) {
        return false;
    }
    rb->buffer[rb->head & rb->mask] = byte;
    rb->head++;
    return true;
}

static inline bool nt_ring_buffer_pop(NtRingBuffer *rb, uint8_t *out_byte)
{
    if (!rb || !rb->buffer || rb->head == rb->tail) {
        return false;
    }
    if (out_byte) {
        *out_byte = rb->buffer[rb->tail & rb->mask];
    }
    rb->tail++;
    return true;
}

#endif
