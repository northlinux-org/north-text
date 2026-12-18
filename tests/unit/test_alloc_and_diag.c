#include "base/nt_alloc.h"
#include "base/nt_context_internal.h"
#include "base/nt_diag.h"
#include "base/nt_status_internal.h"
#include "nt_base.h"
#include "nt_unicode.h"
#include "unity.h"

#include <string.h>

typedef struct FaultAllocState {
    size_t fail_on_call;
    size_t call_index;
    size_t live_allocs;
    size_t live_bytes;
} FaultAllocState;

static void *fault_alloc(void *user, size_t size, size_t align)
{
    FaultAllocState *st = (FaultAllocState *)user;
    st->call_index++;
    if (st->fail_on_call != 0 && st->call_index == st->fail_on_call) {
        return NULL;
    }
    nt_allocator std_a = nt_allocator_resolve(NULL);
    void *p = std_a.alloc(std_a.user, size, align);
    if (p) {
        st->live_allocs++;
        st->live_bytes += size;
    }
    return p;
}

static void *fault_realloc(void *user, void *ptr, size_t old_size, size_t new_size, size_t align)
{
    FaultAllocState *st = (FaultAllocState *)user;
    if (!ptr) {
        return fault_alloc(user, new_size, align);
    }
    st->call_index++;
    if (st->fail_on_call != 0 && st->call_index == st->fail_on_call) {
        return NULL;
    }
    nt_allocator std_a = nt_allocator_resolve(NULL);
    void *p = std_a.realloc(std_a.user, ptr, old_size, new_size, align);
    if (p) {
        st->live_bytes = st->live_bytes - old_size + new_size;
    }
    return p;
}

static void fault_free(void *user, void *ptr, size_t size)
{
    if (!ptr) {
        return;
    }
    FaultAllocState *st = (FaultAllocState *)user;
    st->live_allocs--;
    st->live_bytes -= size;
    nt_allocator std_a = nt_allocator_resolve(NULL);
    std_a.free(std_a.user, ptr, size);
}

typedef struct DiagCapture {
    int count;
    nt_diag_level last_level;
    char last_subsys[64];
    char last_msg[256];
} DiagCapture;

static void capture_diag(void *user, nt_diag_level level, const char *subsystem,
                         const char *message)
{
    DiagCapture *cap = (DiagCapture *)user;
    cap->count++;
    cap->last_level = level;
    snprintf(cap->last_subsys, sizeof(cap->last_subsys), "%s", subsystem ? subsystem : "");
    snprintf(cap->last_msg, sizeof(cap->last_msg), "%s", message ? message : "");
}

static NtIntResult inner_failing_step(void)
{
    return NT_RESULT_ERR(NtInt, NT_ERR_CREATE_FONT(NT_ERR_INVALID_FONT, NT_SUBSYSTEM_FONT,
                                                   0x68656164u, 42u, "bad head checksum"));
}

static NtIntResult outer_step(void)
{
    NtErrorTrace err = {0};
    int val = 0;
    NT_TRY_ASSIGN(NtIntResult, val, inner_failing_step(), err, cleanup);
    return NT_RESULT_OK(NtInt, val);
cleanup:
    return NT_RESULT_ERR(NtInt, err);
}

void setUp(void) {}

void tearDown(void) {}

void test_context_fault_injection_unwinds_cleanly(void)
{
    for (size_t fail_idx = 1; fail_idx <= 6; ++fail_idx) {
        FaultAllocState st = {.fail_on_call = fail_idx};
        nt_context_desc desc = nt_context_desc_default();
        desc.allocator = (nt_allocator){fault_alloc, fault_realloc, fault_free, &st};
        desc.flags = NT_CONTEXT_FLAG_DIAG_RING;
        desc.diag_ring_capacity = 512;
        desc.worker_threads = 2;

        nt_context *ctx = NULL;
        nt_error err = {0};
        nt_status status = nt_context_create(&desc, &ctx, &err);
        if (status == NT_OK) {
            nt_context_release(ctx);
        } else {
            TEST_ASSERT_NULL(ctx);
            TEST_ASSERT_EQUAL_INT(NT_ERR_OUT_OF_MEMORY, status);
            TEST_ASSERT_EQUAL_INT(NT_ERR_OUT_OF_MEMORY, err.status);
        }
        TEST_ASSERT_EQUAL_size_t(0, st.live_allocs);
        TEST_ASSERT_EQUAL_size_t(0, st.live_bytes);
    }
}

void test_diag_callback_and_ring_dump(void)
{
    DiagCapture cap = {0};
    FaultAllocState st = {0};
    nt_context_desc desc = nt_context_desc_default();
    desc.allocator = (nt_allocator){fault_alloc, fault_realloc, fault_free, &st};
    desc.diag = capture_diag;
    desc.diag_user = &cap;
    desc.diag_min_level = NT_DIAG_INFO;
    desc.flags = NT_CONTEXT_FLAG_DIAG_RING;
    desc.diag_ring_capacity = 256;

    nt_context *ctx = NULL;
    TEST_ASSERT_EQUAL_INT(NT_OK, nt_context_create(&desc, &ctx, NULL));

    nt_diag_emit(&ctx->diag, NT_DIAG_DEBUG, "base", "ignored debug %d", 1);
    TEST_ASSERT_EQUAL_INT(0, cap.count);

    nt_diag_emit(&ctx->diag, NT_DIAG_WARN, "font", "bad table %s", "cmap");
    TEST_ASSERT_EQUAL_INT(1, cap.count);
    TEST_ASSERT_EQUAL_INT(NT_DIAG_WARN, cap.last_level);
    TEST_ASSERT_EQUAL_STRING("font", cap.last_subsys);
    TEST_ASSERT_EQUAL_STRING("bad table cmap", cap.last_msg);

    char dump[256];
    size_t written = 0;
    TEST_ASSERT_EQUAL_INT(NT_OK, nt_context_diag_dump(ctx, dump, sizeof(dump), &written));
    TEST_ASSERT_TRUE(written > 0);
    TEST_ASSERT_NOT_NULL(strstr(dump, "bad table cmap"));

    nt_context_release(ctx);
    TEST_ASSERT_EQUAL_size_t(0, st.live_allocs);
}

void test_error_breadcrumbs_and_public_translation(void)
{
    NtIntResult res = outer_step();
    TEST_ASSERT_FALSE(res.ok);
    TEST_ASSERT_EQUAL_INT(NT_ERR_INVALID_FONT, res.err.status);
    TEST_ASSERT_EQUAL_size_t(2, res.err.depth);
    TEST_ASSERT_EQUAL_UINT32(0x68656164u, res.err.table_tag);
    TEST_ASSERT_EQUAL_UINT64(42u, res.err.byte_offset);

    nt_error pub = {0};
    nt_err_to_public(&res.err, &pub);
    TEST_ASSERT_EQUAL_INT(NT_ERR_INVALID_FONT, pub.status);
    TEST_ASSERT_EQUAL_UINT32(NT_SUBSYSTEM_FONT, pub.subsystem);
    TEST_ASSERT_EQUAL_STRING("bad head checksum", pub.message);
}

void test_context_scratch_respects_fallback_flag(void)
{
    nt_context_desc no_fb_desc = nt_context_desc_default();
    nt_context *no_fb_ctx = NULL;
    TEST_ASSERT_EQUAL_INT(NT_OK, nt_context_create(&no_fb_desc, &no_fb_ctx, NULL));

    uint8_t buf[32];
    nt_scratch sc = {buf, sizeof(buf)};
    NtArena a1 = nt_context_make_scratch_arena(no_fb_ctx, sc, 0);
    TEST_ASSERT_NULL(nt_arena_alloc(&a1, 64, 8));
    TEST_ASSERT_EQUAL_INT(NT_ERR_SCRATCH_EXHAUSTED, nt_arena_last_failure_status(&a1));
    nt_arena_destroy(&a1);
    nt_context_release(no_fb_ctx);

    nt_context_desc fb_desc = nt_context_desc_default();
    fb_desc.flags = NT_CONTEXT_FLAG_SCRATCH_FALLBACK;
    nt_context *fb_ctx = NULL;
    TEST_ASSERT_EQUAL_INT(NT_OK, nt_context_create(&fb_desc, &fb_ctx, NULL));

    NtArena a2 = nt_context_make_scratch_arena(fb_ctx, sc, 0);
    TEST_ASSERT_NOT_NULL(nt_arena_alloc(&a2, 64, 8));
    nt_arena_destroy(&a2);
    nt_context_release(fb_ctx);
}

static void test_unicode_fallback_fault_releases_overflow_block(void)
{
    FaultAllocState allocator = {0};
    nt_context_desc desc = nt_context_desc_default();
    desc.flags = NT_CONTEXT_FLAG_SCRATCH_FALLBACK;
    desc.allocator = (nt_allocator){fault_alloc, fault_realloc, fault_free, &allocator};
    nt_context *ctx = NULL;
    TEST_ASSERT_EQUAL_INT(NT_OK, nt_context_create(&desc, &ctx, NULL));
    allocator.fail_on_call = allocator.call_index + 2;
    uint64_t memory = 0;
    char output[4] = {0};
    size_t length;
    nt_status status = nt_unicode_normalize_utf8(ctx, (nt_scratch){&memory, sizeof(memory)},
                                                 NT_NORM_NFD, NT_UTF_STRICT, "\xC3\xA9", 2, output,
                                                 sizeof(output), &length, NULL, 0);
    nt_context_release(ctx);
    TEST_ASSERT_EQUAL_INT(NT_ERR_OUT_OF_MEMORY, status);
    TEST_ASSERT_EQUAL_INT(0, output[0]);
    TEST_ASSERT_EQUAL_size_t(0, allocator.live_allocs);
    TEST_ASSERT_EQUAL_size_t(0, allocator.live_bytes);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_context_fault_injection_unwinds_cleanly);
    RUN_TEST(test_diag_callback_and_ring_dump);
    RUN_TEST(test_error_breadcrumbs_and_public_translation);
    RUN_TEST(test_context_scratch_respects_fallback_flag);
    RUN_TEST(test_unicode_fallback_fault_releases_overflow_block);
    return UNITY_END();
}
