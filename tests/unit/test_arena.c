#include "base/nt_arena.h"
#include "unity.h"

#include <stdint.h>
#include <string.h>

typedef struct TrackingAllocState {
    size_t alloc_count;
    size_t free_count;
    size_t live_bytes;
} TrackingAllocState;

static void *track_alloc(void *user, size_t size, size_t align)
{
    TrackingAllocState *st = (TrackingAllocState *)user;
    st->alloc_count++;
    st->live_bytes += size;
    nt_allocator std_a = nt_allocator_resolve(NULL);
    return std_a.alloc(std_a.user, size, align);
}

static void *track_realloc(void *user, void *ptr, size_t old_size, size_t new_size, size_t align)
{
    TrackingAllocState *st = (TrackingAllocState *)user;
    if (!ptr) {
        return track_alloc(user, new_size, align);
    }
    st->live_bytes = st->live_bytes - old_size + new_size;
    nt_allocator std_a = nt_allocator_resolve(NULL);
    return std_a.realloc(std_a.user, ptr, old_size, new_size, align);
}

static void track_free(void *user, void *ptr, size_t size)
{
    if (!ptr) {
        return;
    }
    TrackingAllocState *st = (TrackingAllocState *)user;
    st->free_count++;
    st->live_bytes -= size;
    nt_allocator std_a = nt_allocator_resolve(NULL);
    std_a.free(std_a.user, ptr, size);
}

void setUp(void) {}

void tearDown(void) {}

void test_arena_alignment_and_zero_init(void)
{
    TrackingAllocState st = {0};
    nt_allocator alloc = {track_alloc, track_realloc, track_free, &st};
    NtArena arena = nt_arena_create(&alloc, 1024, false);

    uint8_t *p1 = (uint8_t *)nt_arena_alloc(&arena, 3, 1);
    TEST_ASSERT_NOT_NULL(p1);
    p1[0] = 0xAA;

    uint64_t *p2 = (uint64_t *)nt_arena_alloc_zero(&arena, 64, 64);
    TEST_ASSERT_NOT_NULL(p2);
    TEST_ASSERT_EQUAL_UINT64(0, ((uintptr_t)p2) & 63u);
    for (int i = 0; i < 8; ++i) {
        TEST_ASSERT_EQUAL_UINT64(0, p2[i]);
    }

    nt_arena_destroy(&arena);
    TEST_ASSERT_EQUAL_size_t(0, st.live_bytes);
    TEST_ASSERT_EQUAL_size_t(st.alloc_count, st.free_count);
}

void test_arena_temp_rollback_and_overflow_blocks(void)
{
    TrackingAllocState st = {0};
    nt_allocator alloc = {track_alloc, track_realloc, track_free, &st};
    NtArena arena = nt_arena_create(&alloc, 128, true);

    void *base_ptr = nt_arena_alloc(&arena, 64, 8);
    TEST_ASSERT_NOT_NULL(base_ptr);

    NtArenaTemp tmp = nt_arena_temp_begin(&arena);
    void *big = nt_arena_alloc(&arena, 512, 16);
    TEST_ASSERT_NOT_NULL(big);
    TEST_ASSERT_TRUE(st.alloc_count > 1);

    nt_arena_temp_end(tmp);
    void *after = nt_arena_alloc(&arena, 32, 8);
    TEST_ASSERT_NOT_NULL(after);

    nt_arena_destroy(&arena);
    TEST_ASSERT_EQUAL_size_t(0, st.live_bytes);
    TEST_ASSERT_EQUAL_size_t(st.alloc_count, st.free_count);
}

void test_scratch_exhaustion_without_fallback(void)
{
    unsigned char buf[128];
    nt_scratch scratch = {buf, sizeof(buf)};
    NtArena arena = nt_arena_from_scratch(scratch, NULL);

    TEST_ASSERT_NOT_NULL(nt_arena_alloc(&arena, 64, 8));
    TEST_ASSERT_FALSE(nt_arena_is_exhausted(&arena));

    void *fail = nt_arena_alloc(&arena, 128, 8);
    TEST_ASSERT_NULL(fail);
    TEST_ASSERT_TRUE(nt_arena_is_exhausted(&arena));
    TEST_ASSERT_EQUAL_INT(NT_ERR_SCRATCH_EXHAUSTED, nt_arena_last_failure_status(&arena));

    nt_arena_reset(&arena);
    TEST_ASSERT_FALSE(nt_arena_is_exhausted(&arena));
    TEST_ASSERT_NOT_NULL(nt_arena_alloc(&arena, 64, 8));

    nt_arena_destroy(&arena);
}

void test_scratch_with_fallback_allocator(void)
{
    TrackingAllocState st = {0};
    nt_allocator alloc = {track_alloc, track_realloc, track_free, &st};
    unsigned char buf[64];
    nt_scratch scratch = {buf, sizeof(buf)};
    NtArena arena = nt_arena_from_scratch(scratch, &alloc);

    TEST_ASSERT_NOT_NULL(nt_arena_alloc(&arena, 32, 8));
    TEST_ASSERT_EQUAL_size_t(0, st.alloc_count);

    void *overflow = nt_arena_alloc(&arena, 256, 16);
    TEST_ASSERT_NOT_NULL(overflow);
    TEST_ASSERT_FALSE(nt_arena_is_exhausted(&arena));
    TEST_ASSERT_TRUE(st.alloc_count > 0);

    nt_arena_destroy(&arena);
    TEST_ASSERT_EQUAL_size_t(0, st.live_bytes);
    TEST_ASSERT_EQUAL_size_t(st.alloc_count, st.free_count);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_arena_alignment_and_zero_init);
    RUN_TEST(test_arena_temp_rollback_and_overflow_blocks);
    RUN_TEST(test_scratch_exhaustion_without_fallback);
    RUN_TEST(test_scratch_with_fallback_allocator);
    return UNITY_END();
}
