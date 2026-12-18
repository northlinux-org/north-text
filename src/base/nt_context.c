#include "base/nt_context_internal.h"
#include "base/nt_status_internal.h"

#include <string.h>

#define NT_DEFAULT_QUEUE_CAPACITY 256u
#define NT_JOB_INLINE_DEPS 4u

enum { NT_JOB_STATE_PENDING = 0, NT_JOB_STATE_RUNNING = 1, NT_JOB_STATE_DONE = 2 };

struct nt_job {
    NtRefCount refcount;
    nt_allocator allocator;
    NtMutex lock;
    NtCondVar done_cv;
    bool sync_init;

    atomic_int state;
    atomic_bool cancelled;
    nt_status status;

    nt_task_fn fn;
    void *task_user;

    NtJobDep inline_deps[NT_JOB_INLINE_DEPS];
    NtJobDep *deps;
    size_t dep_count;
    bool deps_released;
};

static void nt_job_release_deps_locked(nt_job *job)
{
    if (job->deps_released) {
        return;
    }
    job->deps_released = true;
    for (size_t i = 0; i < job->dep_count; ++i) {
        if (job->deps[i].obj && job->deps[i].release_fn) {
            job->deps[i].release_fn(job->deps[i].obj);
        }
    }
}

nt_job *nt_job_create_internal(const nt_allocator *alloc, const NtJobDep *deps, size_t dep_count)
{
    nt_allocator resolved = nt_allocator_resolve(alloc);
    nt_job *job = (nt_job *)nt_calloc(&resolved, 1, sizeof(nt_job), _Alignof(nt_job));
    if (!job) {
        return NULL;
    }
    nt_ref_init(&job->refcount);
    job->allocator = resolved;
    nt_mutex_init(&job->lock);
    nt_cond_init(&job->done_cv);
    job->sync_init = true;
    atomic_init(&job->state, NT_JOB_STATE_PENDING);
    atomic_init(&job->cancelled, false);
    job->status = NT_OK;

    if (dep_count > 0 && deps) {
        if (dep_count <= NT_JOB_INLINE_DEPS) {
            job->deps = job->inline_deps;
        } else {
            job->deps =
                (NtJobDep *)nt_calloc(&resolved, dep_count, sizeof(NtJobDep), _Alignof(NtJobDep));
            if (!job->deps) {
                nt_cond_destroy(&job->done_cv);
                nt_mutex_destroy(&job->lock);
                nt_free(&resolved, job, sizeof(nt_job));
                return NULL;
            }
        }
        memcpy(job->deps, deps, dep_count * sizeof(NtJobDep));
        job->dep_count = dep_count;
    }
    return job;
}

void nt_job_finish_internal(nt_job *job, nt_status status)
{
    if (!job) {
        return;
    }
    nt_mutex_lock(&job->lock);
    job->status =
        atomic_load_explicit(&job->cancelled, memory_order_acquire) ? NT_ERR_CANCELLED : status;
    atomic_store_explicit(&job->state, NT_JOB_STATE_DONE, memory_order_release);
    nt_job_release_deps_locked(job);
    nt_cond_broadcast(&job->done_cv);
    nt_mutex_unlock(&job->lock);
}

nt_job *nt_job_retain(nt_job *job)
{
    if (!job) {
        return NULL;
    }
    nt_ref_retain(&job->refcount);
    return job;
}

void nt_job_release(nt_job *job)
{
    if (!job) {
        return;
    }
    if (nt_ref_release(&job->refcount)) {
        if (job->sync_init) {
            nt_mutex_lock(&job->lock);
            nt_job_release_deps_locked(job);
            nt_mutex_unlock(&job->lock);
            nt_cond_destroy(&job->done_cv);
            nt_mutex_destroy(&job->lock);
        }
        if (job->deps && job->deps != job->inline_deps) {
            nt_free(&job->allocator, job->deps, job->dep_count * sizeof(NtJobDep));
        }
        nt_allocator resolved = job->allocator;
        nt_free(&resolved, job, sizeof(nt_job));
    }
}

nt_status nt_job_wait(nt_job *job)
{
    if (!job) {
        return NT_ERR_INVALID_ARGUMENT;
    }
    nt_mutex_lock(&job->lock);
    while (atomic_load_explicit(&job->state, memory_order_acquire) != NT_JOB_STATE_DONE) {
        nt_cond_wait(&job->done_cv, &job->lock);
    }
    nt_status status = job->status;
    nt_mutex_unlock(&job->lock);
    return status;
}

bool nt_job_is_done(const nt_job *job)
{
    if (!job) {
        return true;
    }
    return atomic_load_explicit(&job->state, memory_order_acquire) == NT_JOB_STATE_DONE;
}

void nt_job_cancel(nt_job *job)
{
    if (!job) {
        return;
    }
    atomic_store_explicit(&job->cancelled, true, memory_order_release);
}

bool nt_job_is_cancelled(const nt_job *job)
{
    if (!job) {
        return false;
    }
    return atomic_load_explicit(&job->cancelled, memory_order_acquire);
}

nt_status nt_job_status(const nt_job *job)
{
    if (!job) {
        return NT_ERR_INVALID_ARGUMENT;
    }
    if (!nt_job_is_done(job)) {
        return NT_OK;
    }
    return job->status;
}

nt_status nt_context_create(const nt_context_desc *desc, nt_context **out_ctx, nt_error *out_err)
{
    if (out_err) {
        memset(out_err, 0, sizeof(*out_err));
    }
    if (!out_ctx) {
        NtErrorTrace err =
            NT_ERR_CREATE(NT_ERR_INVALID_ARGUMENT, NT_SUBSYSTEM_BASE, "out_ctx is NULL");
        nt_err_to_public(&err, out_err);
        return NT_ERR_INVALID_ARGUMENT;
    }
    *out_ctx = NULL;

    nt_context_desc local_desc = nt_context_desc_default();
    if (desc) {
        if (desc->struct_size != sizeof(nt_context_desc)) {
            NtErrorTrace err = NT_ERR_CREATE(NT_ERR_INVALID_ARGUMENT, NT_SUBSYSTEM_BASE,
                                             "nt_context_desc.struct_size mismatch");
            nt_err_to_public(&err, out_err);
            return NT_ERR_INVALID_ARGUMENT;
        }
        if ((desc->allocator.alloc && !desc->allocator.free) ||
            (!desc->allocator.alloc && desc->allocator.free)) {
            NtErrorTrace err = NT_ERR_CREATE(NT_ERR_INVALID_ARGUMENT, NT_SUBSYSTEM_BASE,
                                             "allocator must provide both alloc and free");
            nt_err_to_public(&err, out_err);
            return NT_ERR_INVALID_ARGUMENT;
        }
        if (desc->scheduler && desc->scheduler->struct_size != sizeof(nt_scheduler)) {
            NtErrorTrace err = NT_ERR_CREATE(NT_ERR_INVALID_ARGUMENT, NT_SUBSYSTEM_BASE,
                                             "nt_scheduler.struct_size mismatch");
            nt_err_to_public(&err, out_err);
            return NT_ERR_INVALID_ARGUMENT;
        }
        local_desc = *desc;
    }

    nt_allocator resolved = nt_allocator_resolve(desc ? &local_desc.allocator : NULL);
    nt_context *ctx =
        (nt_context *)nt_calloc(&resolved, 1, sizeof(nt_context), _Alignof(nt_context));
    if (!ctx) {
        NtErrorTrace err =
            NT_ERR_CREATE(NT_ERR_OUT_OF_MEMORY, NT_SUBSYSTEM_BASE, "failed to allocate nt_context");
        nt_err_to_public(&err, out_err);
        return NT_ERR_OUT_OF_MEMORY;
    }

    nt_ref_init(&ctx->refcount);
    ctx->allocator = resolved;
    ctx->flags = local_desc.flags;

    size_t ring_cap = 0;
    if ((local_desc.flags & NT_CONTEXT_FLAG_DIAG_RING) != 0u) {
        ring_cap = local_desc.diag_ring_capacity ? local_desc.diag_ring_capacity : 4096u;
    }
    nt_diag_init(&ctx->diag, &ctx->allocator, local_desc.diag, local_desc.diag_user,
                 local_desc.diag_min_level, ring_cap);

    if (local_desc.scheduler) {
        ctx->scheduler = *local_desc.scheduler;
        ctx->has_scheduler = true;
    } else if (local_desc.worker_threads > 0) {
        uint32_t qcap = local_desc.task_queue_capacity ? local_desc.task_queue_capacity
                                                       : NT_DEFAULT_QUEUE_CAPACITY;
        ctx->pool = nt_pool_create(&ctx->allocator, local_desc.worker_threads, qcap);
        if (!ctx->pool) {
            nt_diag_destroy(&ctx->diag);
            nt_free(&resolved, ctx, sizeof(nt_context));
            NtErrorTrace err = NT_ERR_CREATE(NT_ERR_OUT_OF_MEMORY, NT_SUBSYSTEM_BASE,
                                             "failed to create worker thread pool");
            nt_err_to_public(&err, out_err);
            return NT_ERR_OUT_OF_MEMORY;
        }
    }

    *out_ctx = ctx;
    return NT_OK;
}

nt_context *nt_context_retain(nt_context *ctx)
{
    if (!ctx) {
        return NULL;
    }
    nt_ref_retain(&ctx->refcount);
    return ctx;
}

void nt_context_release(nt_context *ctx)
{
    if (!ctx) {
        return;
    }
    if (nt_ref_release(&ctx->refcount)) {
        if (ctx->pool) {
            nt_pool_destroy(ctx->pool);
            ctx->pool = NULL;
        }
        nt_diag_destroy(&ctx->diag);
        nt_allocator resolved = ctx->allocator;
        nt_free(&resolved, ctx, sizeof(nt_context));
    }
}

nt_status nt_context_diag_dump(const nt_context *ctx, char *buf, size_t buf_size,
                               size_t *out_written)
{
    if (!ctx) {
        return NT_ERR_INVALID_ARGUMENT;
    }
    /* Safe cast: nt_diag_dump acquires an internal mutex without altering logical state. */
    return nt_diag_dump((NtDiag *)&ctx->diag, buf, buf_size, out_written);
}

NtArena nt_context_make_scratch_arena(const nt_context *ctx, nt_scratch caller_scratch,
                                      size_t default_cap)
{
    const nt_allocator *alloc = ctx ? &ctx->allocator : NULL;
    bool fallback = ctx && ((ctx->flags & NT_CONTEXT_FLAG_SCRATCH_FALLBACK) != 0u);
    if (caller_scratch.data && caller_scratch.size > 0) {
        return nt_arena_from_scratch(caller_scratch, fallback ? alloc : NULL);
    }
    return nt_arena_create(alloc, default_cap, true);
}

static void nt_pool_job_runner(void *arg)
{
    nt_job *job = (nt_job *)arg;
    if (!job) {
        return;
    }
    if (!atomic_load_explicit(&job->cancelled, memory_order_acquire)) {
        atomic_store_explicit(&job->state, NT_JOB_STATE_RUNNING, memory_order_release);
        if (job->fn) {
            job->fn(job->task_user);
        }
        nt_job_finish_internal(job, NT_OK);
    } else {
        nt_job_finish_internal(job, NT_ERR_CANCELLED);
    }
    nt_job_release(job);
}

nt_status nt_context_submit_job(nt_context *ctx, nt_task_fn fn, void *task_user,
                                const NtJobDep *deps, size_t dep_count, nt_job **out_job)
{
    if (!ctx || !fn) {
        return NT_ERR_INVALID_ARGUMENT;
    }
    if (out_job) {
        *out_job = NULL;
    }

    if (ctx->has_scheduler && ctx->scheduler.submit) {
        /* Note: external scheduler takes ownership of executing fn(task_user). */
        return ctx->scheduler.submit(ctx->scheduler.user, fn, task_user, out_job);
    }

    nt_job *job = nt_job_create_internal(&ctx->allocator, deps, dep_count);
    if (!job) {
        return NT_ERR_OUT_OF_MEMORY;
    }
    job->fn = fn;
    job->task_user = task_user;

    if (ctx->pool) {
        nt_job_retain(job);
        if (!nt_pool_submit(ctx->pool, nt_pool_job_runner, job)) {
            nt_job_release(job);
            nt_job_release(job);
            return NT_ERR_INTERNAL;
        }
    } else {
        atomic_store_explicit(&job->state, NT_JOB_STATE_RUNNING, memory_order_release);
        fn(task_user);
        nt_job_finish_internal(job, NT_OK);
    }

    if (out_job) {
        *out_job = job;
    } else {
        nt_job_release(job);
    }
    return NT_OK;
}

nt_status nt_context_parallel_for(nt_context *ctx, size_t count, nt_parallel_for_fn fn,
                                  void *task_user)
{
    if (!ctx || (!fn && count > 0)) {
        return NT_ERR_INVALID_ARGUMENT;
    }
    if (count == 0) {
        return NT_OK;
    }
    if (ctx->has_scheduler && ctx->scheduler.parallel_for) {
        return ctx->scheduler.parallel_for(ctx->scheduler.user, count, fn, task_user);
    }
    if (ctx->pool) {
        if (!nt_pool_parallel_for(ctx->pool, count, fn, task_user)) {
            return NT_ERR_OUT_OF_MEMORY;
        }
        return NT_OK;
    }
    for (size_t i = 0; i < count; ++i) {
        fn(task_user, i);
    }
    return NT_OK;
}

void nt_context_wait_idle(nt_context *ctx)
{
    if (!ctx) {
        return;
    }
    if (ctx->has_scheduler && ctx->scheduler.wait_idle) {
        ctx->scheduler.wait_idle(ctx->scheduler.user);
        return;
    }
    if (ctx->pool) {
        nt_pool_wait(ctx->pool);
    }
}
