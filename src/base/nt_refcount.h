#ifndef NT_BASE_NT_REFCOUNT_H
#define NT_BASE_NT_REFCOUNT_H

#include <assert.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>

typedef struct NtRefCount {
    atomic_uint_fast32_t value;
} NtRefCount;

static inline void nt_ref_init(NtRefCount *rc) { atomic_init(&rc->value, 1u); }

static inline void nt_ref_retain(NtRefCount *rc)
{
    uint32_t prev = atomic_fetch_add_explicit(&rc->value, 1u, memory_order_relaxed);
    assert(prev > 0u);
    (void)prev;
}

static inline bool nt_ref_release(NtRefCount *rc)
{
    uint32_t prev = atomic_fetch_sub_explicit(&rc->value, 1u, memory_order_acq_rel);
    assert(prev > 0u);
    return prev == 1u;
}

static inline uint32_t nt_ref_count_load(const NtRefCount *rc)
{
    return atomic_load_explicit(&rc->value, memory_order_acquire);
}

#endif
