#include "base/nt_collections.h"

#include <string.h>

#define NT_FNV_OFFSET_BASIS 2166136261u
#define NT_FNV_PRIME 16777619u

int nt_sb__grow(const nt_allocator *alloc, void **buf, size_t increment, size_t item_size,
                size_t item_align)
{
    if (item_size == 0 || increment == 0) {
        return 0;
    }

    size_t cur_cap = *buf ? nt_sb__header(*buf)->capacity : 0;
    size_t cur_count = *buf ? nt_sb__header(*buf)->count : 0;
    if (increment > SIZE_MAX - cur_count) {
        return 0;
    }

    size_t min_cap = cur_count + increment;
    size_t new_cap = cur_cap ? (cur_cap <= SIZE_MAX / 2 ? cur_cap * 2 : SIZE_MAX) : 8;
    if (new_cap < min_cap) {
        new_cap = min_cap;
    }

    if (new_cap > (SIZE_MAX - sizeof(NtBufferHeader)) / item_size) {
        return 0;
    }

    size_t align = item_align > _Alignof(NtBufferHeader) ? item_align : _Alignof(NtBufferHeader);
    size_t total_size = sizeof(NtBufferHeader) + new_cap * item_size;
    nt_allocator resolved = *buf ? nt_sb__header(*buf)->allocator : nt_allocator_resolve(alloc);

    NtBufferHeader *header = NULL;
    if (*buf) {
        size_t old_total = sizeof(NtBufferHeader) + cur_cap * item_size;
        header = (NtBufferHeader *)nt_realloc(&resolved, nt_sb__header(*buf), old_total, total_size,
                                              align);
    } else {
        header = (NtBufferHeader *)nt_alloc(&resolved, total_size, align);
        if (header) {
            header->allocator = resolved;
            header->count = 0;
        }
    }

    if (!header) {
        return 0;
    }

    header->capacity = new_cap;
    *buf = (char *)header + sizeof(NtBufferHeader);
    return 1;
}

void nt_sb__free_impl(void **buf, size_t item_size)
{
    if (!buf || !*buf) {
        return;
    }
    NtBufferHeader *header = nt_sb__header(*buf);
    nt_allocator alloc = header->allocator;
    size_t total_size = sizeof(NtBufferHeader) + header->capacity * item_size;
    nt_free(&alloc, header, total_size);
    *buf = NULL;
}

static uint32_t nt_fnv1a_bytes(const uint8_t *bytes, size_t len)
{
    uint32_t hash = NT_FNV_OFFSET_BASIS;
    for (size_t i = 0; i < len; ++i) {
        hash ^= bytes[i];
        hash *= NT_FNV_PRIME;
    }
    return hash;
}

static size_t nt_next_pow2(size_t n)
{
    size_t cap = 16u;
    while (cap < n) {
        if (cap > SIZE_MAX / 2u) {
            return 0u;
        }
        cap <<= 1u;
    }
    return cap;
}

NtHashMap nt_hash_map_create(const nt_allocator *alloc, size_t initial_capacity)
{
    NtHashMap map = {0};
    map.allocator = nt_allocator_resolve(alloc);
    size_t cap = nt_next_pow2(initial_capacity);
    if (cap == 0) {
        return map;
    }
    map.slots =
        (NtHashSlot *)nt_calloc(&map.allocator, cap, sizeof(NtHashSlot), _Alignof(NtHashSlot));
    if (map.slots) {
        map.capacity = cap;
    }
    return map;
}

void nt_hash_map_destroy(NtHashMap *map)
{
    if (!map) {
        return;
    }
    if (map->slots) {
        for (size_t i = 0; i < map->capacity; ++i) {
            if (map->slots[i].state == NT_SLOT_OCCUPIED && map->slots[i].key_bytes) {
                nt_free(&map->allocator, map->slots[i].key_bytes, map->slots[i].key_len + 1);
            }
        }
        nt_free(&map->allocator, map->slots, map->capacity * sizeof(NtHashSlot));
    }
    memset(map, 0, sizeof(*map));
}

static size_t nt_hash_find_slot(const NtHashSlot *slots, size_t capacity, NtString8 key,
                                uint32_t hash, bool *found)
{
    size_t mask = capacity - 1;
    size_t index = (size_t)hash & mask;
    size_t start = index;
    size_t tombstone_index = (size_t)-1;
    *found = false;

    for (;;) {
        NtSlotState state = slots[index].state;
        if (state == NT_SLOT_EMPTY) {
            return (tombstone_index != (size_t)-1) ? tombstone_index : index;
        }
        if (state == NT_SLOT_TOMBSTONE) {
            if (tombstone_index == (size_t)-1) {
                tombstone_index = index;
            }
        } else if (slots[index].hash == hash && slots[index].key_len == key.size &&
                   (key.size == 0 || memcmp(slots[index].key_bytes, key.str, key.size) == 0)) {
            *found = true;
            return index;
        }

        index = (index + 1) & mask;
        if (index == start) {
            return (tombstone_index != (size_t)-1) ? tombstone_index : (size_t)-1;
        }
    }
}

static bool nt_hash_map_resize(NtHashMap *map, size_t new_capacity)
{
    if (new_capacity == 0) {
        return false;
    }
    NtHashSlot *new_slots = (NtHashSlot *)nt_calloc(&map->allocator, new_capacity,
                                                    sizeof(NtHashSlot), _Alignof(NtHashSlot));
    if (!new_slots) {
        return false;
    }

    for (size_t i = 0; i < map->capacity; ++i) {
        if (map->slots[i].state == NT_SLOT_OCCUPIED) {
            NtString8 key = nt_str8(map->slots[i].key_bytes, map->slots[i].key_len);
            bool found = false;
            size_t target =
                nt_hash_find_slot(new_slots, new_capacity, key, map->slots[i].hash, &found);
            new_slots[target] = map->slots[i];
        }
    }

    nt_free(&map->allocator, map->slots, map->capacity * sizeof(NtHashSlot));
    map->slots = new_slots;
    map->capacity = new_capacity;
    map->tombstones = 0;
    return true;
}

bool nt_hash_map_set_bytes(NtHashMap *map, NtString8 key, uintptr_t value)
{
    if (!map || !map->slots || (key.size > 0 && !key.str)) {
        return false;
    }

    /* Check load >= 70% using integer arithmetic: (count + tombstones + 1) * 10 >= cap * 7 */
    size_t used = map->count + map->tombstones + 1;
    if (used > SIZE_MAX / 10 || map->capacity > SIZE_MAX / 7 || used * 10 >= map->capacity * 7) {
        if (map->capacity > SIZE_MAX / 2 || !nt_hash_map_resize(map, map->capacity * 2)) {
            return false;
        }
    }

    uint32_t hash = nt_fnv1a_bytes(key.str, key.size);
    bool found = false;
    size_t target = nt_hash_find_slot(map->slots, map->capacity, key, hash, &found);
    if (target == (size_t)-1) {
        return false;
    }

    if (found) {
        map->slots[target].value = value;
        return true;
    }

    if (key.size > SIZE_MAX - 1) {
        return false;
    }
    uint8_t *key_copy = (uint8_t *)nt_alloc(&map->allocator, key.size + 1, 1);
    if (!key_copy) {
        return false;
    }
    if (key.size > 0) {
        memcpy(key_copy, key.str, key.size);
    }
    key_copy[key.size] = '\0';

    if (map->slots[target].state == NT_SLOT_TOMBSTONE) {
        map->tombstones--;
    }

    map->slots[target].key_bytes = key_copy;
    map->slots[target].key_len = key.size;
    map->slots[target].hash = hash;
    map->slots[target].state = NT_SLOT_OCCUPIED;
    map->slots[target].value = value;
    map->count++;
    return true;
}

bool nt_hash_map_get_bytes(const NtHashMap *map, NtString8 key, uintptr_t *out_val)
{
    if (!map || !map->slots || (key.size > 0 && !key.str)) {
        return false;
    }
    uint32_t hash = nt_fnv1a_bytes(key.str, key.size);
    bool found = false;
    size_t index = nt_hash_find_slot(map->slots, map->capacity, key, hash, &found);
    if (!found) {
        return false;
    }
    if (out_val) {
        *out_val = map->slots[index].value;
    }
    return true;
}

bool nt_hash_map_delete_bytes(NtHashMap *map, NtString8 key)
{
    if (!map || !map->slots || (key.size > 0 && !key.str)) {
        return false;
    }
    uint32_t hash = nt_fnv1a_bytes(key.str, key.size);
    bool found = false;
    size_t index = nt_hash_find_slot(map->slots, map->capacity, key, hash, &found);
    if (!found) {
        return false;
    }
    nt_free(&map->allocator, map->slots[index].key_bytes, map->slots[index].key_len + 1);
    map->slots[index].key_bytes = NULL;
    map->slots[index].key_len = 0;
    map->slots[index].hash = 0;
    map->slots[index].state = NT_SLOT_TOMBSTONE;
    map->count--;
    map->tombstones++;
    return true;
}

NtRingBuffer nt_ring_buffer_create(const nt_allocator *alloc, size_t capacity)
{
    NtRingBuffer rb = {0};
    rb.allocator = nt_allocator_resolve(alloc);
    size_t cap = nt_next_pow2(capacity);
    if (cap == 0) {
        return rb;
    }
    rb.buffer = (uint8_t *)nt_alloc(&rb.allocator, cap, 1);
    if (rb.buffer) {
        rb.capacity = cap;
        rb.mask = cap - 1;
    }
    return rb;
}

void nt_ring_buffer_destroy(NtRingBuffer *rb)
{
    if (!rb) {
        return;
    }
    if (rb->buffer) {
        nt_free(&rb->allocator, rb->buffer, rb->capacity);
    }
    memset(rb, 0, sizeof(*rb));
}
