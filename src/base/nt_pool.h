#ifndef NT_BASE_NT_POOL_H
#define NT_BASE_NT_POOL_H

#include "nt_base.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct NtPool NtPool;

NtPool *nt_pool_create(const nt_allocator *alloc, size_t worker_count, size_t queue_capacity);
void nt_pool_destroy(NtPool *pool);

bool nt_pool_submit(NtPool *pool, nt_task_fn fn, void *arg);
void nt_pool_wait(NtPool *pool);
bool nt_pool_parallel_for(NtPool *pool, size_t count, nt_parallel_for_fn fn, void *arg);

size_t nt_pool_worker_count(const NtPool *pool);
void nt_pool_set_affinity(NtPool *pool, size_t worker_index, uint64_t cpu_mask);

#endif
