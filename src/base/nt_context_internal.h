#ifndef NT_BASE_NT_CONTEXT_INTERNAL_H
#define NT_BASE_NT_CONTEXT_INTERNAL_H

#include "base/nt_alloc.h"
#include "base/nt_arena.h"
#include "base/nt_diag.h"
#include "base/nt_pool.h"
#include "base/nt_refcount.h"
#include "base/nt_thread.h"
#include "nt_base.h"

#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct nt_context {
    NtRefCount refcount;
    nt_allocator allocator;
    NtDiag diag;
    NtPool *pool;
    nt_scheduler scheduler;
    bool has_scheduler;
    uint32_t flags;
};

typedef struct NtJobDep {
    void *obj;
    void (*release_fn)(void *obj);
} NtJobDep;

/* Internal helpers for context-owned scratch, diagnostics, and job dispatch. */
NtArena nt_context_make_scratch_arena(const nt_context *ctx, nt_scratch caller_scratch,
                                      size_t default_cap);

nt_status nt_context_submit_job(nt_context *ctx, nt_task_fn fn, void *task_user,
                                const NtJobDep *deps, size_t dep_count, nt_job **out_job);

nt_status nt_context_parallel_for(nt_context *ctx, size_t count, nt_parallel_for_fn fn,
                                  void *task_user);

void nt_context_wait_idle(nt_context *ctx);

/* Helper for external schedulers or internal tests to allocate/complete a tracked job. */
nt_job *nt_job_create_internal(const nt_allocator *alloc, const NtJobDep *deps, size_t dep_count);
void nt_job_finish_internal(nt_job *job, nt_status status);

#endif
