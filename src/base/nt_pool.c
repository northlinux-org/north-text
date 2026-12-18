#if defined(__linux__) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif

#include "base/nt_pool.h"

#include "base/nt_alloc.h"
#include "base/nt_thread.h"

#include <string.h>

typedef struct NtPoolTask {
    nt_task_fn fn;
    void *arg;
} NtPoolTask;

typedef struct NtWorkerContext {
    NtPool *pool;
    size_t worker_id;
} NtWorkerContext;

struct NtPool {
    nt_allocator allocator;
    NtThreadHandle *threads;
    NtWorkerContext *worker_contexts;
    size_t worker_count;
    size_t spawned_count;

    NtPoolTask *queue;
    size_t queue_capacity;
    size_t queue_head;
    size_t queue_tail;
    size_t queue_count;

    size_t active_tasks;
    bool shutdown;

    NtMutex lock;
    NtCondVar not_empty_cv;
    NtCondVar not_full_cv;
    NtCondVar all_done_cv;
};

#if defined(_WIN32)
static DWORD WINAPI nt_worker_thread_proc(LPVOID param)
#else
static void *nt_worker_thread_proc(void *param)
#endif
{
    NtWorkerContext *ctx = (NtWorkerContext *)param;
    NtPool *pool = ctx->pool;

    for (;;) {
        nt_mutex_lock(&pool->lock);

        while (pool->queue_count == 0 && !pool->shutdown) {
            nt_cond_wait(&pool->not_empty_cv, &pool->lock);
        }

        if (pool->shutdown && pool->queue_count == 0) {
            nt_mutex_unlock(&pool->lock);
            break;
        }

        NtPoolTask task = pool->queue[pool->queue_head];
        pool->queue_head = (pool->queue_head + 1) % pool->queue_capacity;
        pool->queue_count--;

        nt_cond_signal(&pool->not_full_cv);
        nt_mutex_unlock(&pool->lock);

        if (task.fn) {
            task.fn(task.arg);
        }

        nt_mutex_lock(&pool->lock);
        pool->active_tasks--;
        if (pool->active_tasks == 0) {
            nt_cond_broadcast(&pool->all_done_cv);
        }
        nt_mutex_unlock(&pool->lock);
    }

#if defined(_WIN32)
    return 0;
#else
    return NULL;
#endif
}

NtPool *nt_pool_create(const nt_allocator *alloc, size_t worker_count, size_t queue_capacity)
{
    if (worker_count == 0 || queue_capacity == 0) {
        return NULL;
    }

    nt_allocator resolved = nt_allocator_resolve(alloc);
    NtPool *pool = (NtPool *)nt_calloc(&resolved, 1, sizeof(NtPool), _Alignof(NtPool));
    if (!pool) {
        return NULL;
    }
    pool->allocator = resolved;
    pool->worker_count = worker_count;
    pool->queue_capacity = queue_capacity;

    pool->threads = (NtThreadHandle *)nt_calloc(&resolved, worker_count, sizeof(NtThreadHandle),
                                                _Alignof(NtThreadHandle));
    pool->worker_contexts = (NtWorkerContext *)nt_calloc(
        &resolved, worker_count, sizeof(NtWorkerContext), _Alignof(NtWorkerContext));
    pool->queue = (NtPoolTask *)nt_calloc(&resolved, queue_capacity, sizeof(NtPoolTask),
                                          _Alignof(NtPoolTask));

    if (!pool->threads || !pool->worker_contexts || !pool->queue) {
        nt_free(&resolved, (void *)pool->threads, worker_count * sizeof(NtThreadHandle));
        nt_free(&resolved, pool->worker_contexts, worker_count * sizeof(NtWorkerContext));
        nt_free(&resolved, pool->queue, queue_capacity * sizeof(NtPoolTask));
        nt_free(&resolved, pool, sizeof(NtPool));
        return NULL;
    }

    nt_mutex_init(&pool->lock);
    nt_cond_init(&pool->not_empty_cv);
    nt_cond_init(&pool->not_full_cv);
    nt_cond_init(&pool->all_done_cv);

    for (size_t i = 0; i < worker_count; ++i) {
        pool->worker_contexts[i].pool = pool;
        pool->worker_contexts[i].worker_id = i;

#if defined(_WIN32)
        pool->threads[i] =
            CreateThread(NULL, 0, nt_worker_thread_proc, &pool->worker_contexts[i], 0, NULL);
        if (!pool->threads[i]) {
            nt_pool_destroy(pool);
            return NULL;
        }
#else
        if (pthread_create(&pool->threads[i], NULL, nt_worker_thread_proc,
                           &pool->worker_contexts[i]) != 0) {
            nt_pool_destroy(pool);
            return NULL;
        }
#endif
        pool->spawned_count++;
    }

    return pool;
}

void nt_pool_destroy(NtPool *pool)
{
    if (!pool) {
        return;
    }

    nt_mutex_lock(&pool->lock);
    pool->shutdown = true;
    nt_cond_broadcast(&pool->not_empty_cv);
    nt_cond_broadcast(&pool->not_full_cv);
    nt_mutex_unlock(&pool->lock);

    for (size_t i = 0; i < pool->spawned_count; ++i) {
#if defined(_WIN32)
        WaitForSingleObject(pool->threads[i], INFINITE);
        CloseHandle(pool->threads[i]);
#else
        pthread_join(pool->threads[i], NULL);
#endif
    }

    nt_mutex_destroy(&pool->lock);
    nt_cond_destroy(&pool->not_empty_cv);
    nt_cond_destroy(&pool->not_full_cv);
    nt_cond_destroy(&pool->all_done_cv);

    nt_allocator resolved = pool->allocator;
    nt_free(&resolved, (void *)pool->threads, pool->worker_count * sizeof(NtThreadHandle));
    nt_free(&resolved, pool->worker_contexts, pool->worker_count * sizeof(NtWorkerContext));
    nt_free(&resolved, pool->queue, pool->queue_capacity * sizeof(NtPoolTask));
    nt_free(&resolved, pool, sizeof(NtPool));
}

bool nt_pool_submit(NtPool *pool, nt_task_fn fn, void *arg)
{
    if (!pool || !fn) {
        return false;
    }

    nt_mutex_lock(&pool->lock);

    while (pool->queue_count == pool->queue_capacity && !pool->shutdown) {
        nt_cond_wait(&pool->not_full_cv, &pool->lock);
    }

    if (pool->shutdown) {
        nt_mutex_unlock(&pool->lock);
        return false;
    }

    pool->queue[pool->queue_tail] = (NtPoolTask){.fn = fn, .arg = arg};
    pool->queue_tail = (pool->queue_tail + 1) % pool->queue_capacity;
    pool->queue_count++;
    pool->active_tasks++;

    nt_cond_signal(&pool->not_empty_cv);
    nt_mutex_unlock(&pool->lock);
    return true;
}

void nt_pool_wait(NtPool *pool)
{
    if (!pool) {
        return;
    }

    nt_mutex_lock(&pool->lock);
    while (pool->active_tasks > 0) {
        nt_cond_wait(&pool->all_done_cv, &pool->lock);
    }
    nt_mutex_unlock(&pool->lock);
}

typedef struct NtParallelForChunk {
    nt_parallel_for_fn fn;
    void *arg;
    size_t start;
    size_t end;
} NtParallelForChunk;

static void nt_parallel_for_task_stub(void *chunk_arg)
{
    NtParallelForChunk *chunk = (NtParallelForChunk *)chunk_arg;
    for (size_t i = chunk->start; i < chunk->end; ++i) {
        chunk->fn(chunk->arg, i);
    }
}

bool nt_pool_parallel_for(NtPool *pool, size_t count, nt_parallel_for_fn fn, void *arg)
{
    if (!pool || !fn || count == 0) {
        return count == 0;
    }

    size_t num_chunks = pool->worker_count;
    if (num_chunks > count) {
        num_chunks = count;
    }

    NtParallelForChunk *chunks = (NtParallelForChunk *)nt_calloc(
        &pool->allocator, num_chunks, sizeof(NtParallelForChunk), _Alignof(NtParallelForChunk));
    if (!chunks) {
        return false;
    }

    size_t chunk_size = count / num_chunks;
    size_t remainder = count % num_chunks;
    size_t current_start = 0;

    for (size_t i = 0; i < num_chunks; ++i) {
        size_t current_chunk = chunk_size + (i < remainder ? 1 : 0);
        chunks[i].fn = fn;
        chunks[i].arg = arg;
        chunks[i].start = current_start;
        chunks[i].end = current_start + current_chunk;
        current_start += current_chunk;

        if (!nt_pool_submit(pool, nt_parallel_for_task_stub, &chunks[i])) {
            nt_parallel_for_task_stub(&chunks[i]);
        }
    }

    nt_pool_wait(pool);
    nt_free(&pool->allocator, chunks, num_chunks * sizeof(NtParallelForChunk));
    return true;
}

size_t nt_pool_worker_count(const NtPool *pool) { return pool ? pool->worker_count : 0; }

void nt_pool_set_affinity(NtPool *pool, size_t worker_index, uint64_t cpu_mask)
{
    if (!pool || worker_index >= pool->spawned_count) {
        return;
    }

#if defined(_WIN32)
    SetThreadAffinityMask(pool->threads[worker_index], (DWORD_PTR)cpu_mask);
#elif defined(__linux__)
    cpu_set_t cpuset;
    CPU_ZERO(&cpuset);
    for (int i = 0; i < 64; ++i) {
        if (cpu_mask & (1ULL << i)) {
            CPU_SET(i, &cpuset);
        }
    }
    pthread_setaffinity_np(pool->threads[worker_index], sizeof(cpu_set_t), &cpuset);
#else
    (void)cpu_mask;
#endif
}
