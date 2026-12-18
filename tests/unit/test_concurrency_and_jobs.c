#include "base/nt_context_internal.h"
#include "base/nt_pool.h"
#include "base/nt_refcount.h"
#include "nt_base.h"
#include "unity.h"

#include <stdatomic.h>

typedef struct DepCounter {
    NtRefCount rc;
    atomic_int released;
} DepCounter;

static void release_dep(void *obj)
{
    DepCounter *dep = (DepCounter *)obj;
    if (nt_ref_release(&dep->rc)) {
        atomic_store_explicit(&dep->released, 1, memory_order_release);
    }
}

typedef struct JobTaskArg {
    atomic_int *counter;
    DepCounter *dep;
} JobTaskArg;

static void job_task_fn(void *user)
{
    JobTaskArg *arg = (JobTaskArg *)user;
    if (arg->dep) {
        /* Dependency must remain alive during task execution. */
        TEST_ASSERT_EQUAL_INT(0, atomic_load_explicit(&arg->dep->released, memory_order_acquire));
    }
    atomic_fetch_add_explicit(arg->counter, 1, memory_order_relaxed);
}

static void parallel_for_fn(void *user, size_t index)
{
    int *arr = (int *)user;
    arr[index] = (int)(index * 2 + 1);
}

typedef struct ExtSchedState {
    int submit_calls;
    int parallel_calls;
    int wait_calls;
} ExtSchedState;

static nt_status ext_submit(void *user, nt_task_fn fn, void *task_user, nt_job **out_job)
{
    ExtSchedState *st = (ExtSchedState *)user;
    st->submit_calls++;
    nt_job *job = nt_job_create_internal(NULL, NULL, 0);
    if (!job) {
        return NT_ERR_OUT_OF_MEMORY;
    }
    if (fn) {
        fn(task_user);
    }
    nt_job_finish_internal(job, NT_OK);
    if (out_job) {
        *out_job = job;
    } else {
        nt_job_release(job);
    }
    return NT_OK;
}

static nt_status ext_parallel_for(void *user, size_t count, nt_parallel_for_fn fn, void *task_user)
{
    ExtSchedState *st = (ExtSchedState *)user;
    st->parallel_calls++;
    for (size_t i = 0; i < count; ++i) {
        fn(task_user, i);
    }
    return NT_OK;
}

static void ext_wait_idle(void *user)
{
    ExtSchedState *st = (ExtSchedState *)user;
    st->wait_calls++;
}

static void refcount_worker(void *user, size_t index)
{
    (void)index;
    NtRefCount *rc = (NtRefCount *)user;
    for (int i = 0; i < 500; ++i) {
        nt_ref_retain(rc);
        TEST_ASSERT_FALSE(nt_ref_release(rc));
    }
}

void setUp(void) {}

void tearDown(void) {}

void test_sync_and_pool_jobs_retain_dependencies(void)
{
    nt_context_desc desc = nt_context_desc_default();
    desc.worker_threads = 4;
    nt_context *ctx = NULL;
    TEST_ASSERT_EQUAL_INT(NT_OK, nt_context_create(&desc, &ctx, NULL));

    DepCounter dep = {0};
    nt_ref_init(&dep.rc);
    atomic_init(&dep.released, 0);

    atomic_int counter = 0;
    JobTaskArg arg = {.counter = &counter, .dep = &dep};

    nt_ref_retain(&dep.rc);
    NtJobDep deps[1] = {{.obj = &dep, .release_fn = release_dep}};
    nt_job *job = NULL;
    TEST_ASSERT_EQUAL_INT(NT_OK, nt_context_submit_job(ctx, job_task_fn, &arg, deps, 1, &job));
    TEST_ASSERT_NOT_NULL(job);

    /* Caller drops its own reference before waiting; job keeps dep alive until completion. */
    TEST_ASSERT_FALSE(nt_ref_release(&dep.rc));

    TEST_ASSERT_EQUAL_INT(NT_OK, nt_job_wait(job));
    TEST_ASSERT_TRUE(nt_job_is_done(job));
    TEST_ASSERT_EQUAL_INT(1, atomic_load(&counter));
    TEST_ASSERT_EQUAL_INT(1, atomic_load_explicit(&dep.released, memory_order_acquire));

    nt_job_release(job);
    nt_context_release(ctx);
}

void test_parallel_for_and_refcount_contention(void)
{
    nt_context_desc desc = nt_context_desc_default();
    desc.worker_threads = 4;
    nt_context *ctx = NULL;
    TEST_ASSERT_EQUAL_INT(NT_OK, nt_context_create(&desc, &ctx, NULL));

    int arr[256] = {0};
    TEST_ASSERT_EQUAL_INT(NT_OK, nt_context_parallel_for(ctx, 256, parallel_for_fn, arr));
    for (size_t i = 0; i < 256; ++i) {
        TEST_ASSERT_EQUAL_INT((int)(i * 2 + 1), arr[i]);
    }

    NtRefCount shared_rc;
    nt_ref_init(&shared_rc);
    TEST_ASSERT_EQUAL_INT(NT_OK, nt_context_parallel_for(ctx, 16, refcount_worker, &shared_rc));
    TEST_ASSERT_EQUAL_UINT32(1u, nt_ref_count_load(&shared_rc));
    TEST_ASSERT_TRUE(nt_ref_release(&shared_rc));

    nt_context_release(ctx);
}

void test_external_scheduler_and_sync_mode(void)
{
    ExtSchedState st = {0};
    nt_scheduler sched = {
        .struct_size = sizeof(nt_scheduler),
        .user = &st,
        .submit = ext_submit,
        .parallel_for = ext_parallel_for,
        .wait_idle = ext_wait_idle,
    };

    nt_context_desc desc = nt_context_desc_default();
    desc.scheduler = &sched;
    nt_context *ctx = NULL;
    TEST_ASSERT_EQUAL_INT(NT_OK, nt_context_create(&desc, &ctx, NULL));

    atomic_int counter = 0;
    JobTaskArg arg = {.counter = &counter, .dep = NULL};
    nt_job *job = NULL;
    TEST_ASSERT_EQUAL_INT(NT_OK, nt_context_submit_job(ctx, job_task_fn, &arg, NULL, 0, &job));
    TEST_ASSERT_EQUAL_INT(NT_OK, nt_job_wait(job));
    nt_job_release(job);

    int arr[8] = {0};
    TEST_ASSERT_EQUAL_INT(NT_OK, nt_context_parallel_for(ctx, 8, parallel_for_fn, arr));
    nt_context_wait_idle(ctx);

    TEST_ASSERT_EQUAL_INT(1, st.submit_calls);
    TEST_ASSERT_EQUAL_INT(1, st.parallel_calls);
    TEST_ASSERT_EQUAL_INT(1, st.wait_calls);
    TEST_ASSERT_EQUAL_INT(1, atomic_load(&counter));
    TEST_ASSERT_EQUAL_INT(15, arr[7]);

    nt_context_release(ctx);

    /* Pure synchronous mode (worker_threads = 0, scheduler = NULL). */
    nt_context *sync_ctx = NULL;
    TEST_ASSERT_EQUAL_INT(NT_OK, nt_context_create(NULL, &sync_ctx, NULL));
    nt_job *sync_job = NULL;
    TEST_ASSERT_EQUAL_INT(NT_OK,
                          nt_context_submit_job(sync_ctx, job_task_fn, &arg, NULL, 0, &sync_job));
    TEST_ASSERT_TRUE(nt_job_is_done(sync_job));
    TEST_ASSERT_EQUAL_INT(2, atomic_load(&counter));
    nt_job_release(sync_job);
    nt_context_release(sync_ctx);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_sync_and_pool_jobs_retain_dependencies);
    RUN_TEST(test_parallel_for_and_refcount_contention);
    RUN_TEST(test_external_scheduler_and_sync_mode);
    return UNITY_END();
}
