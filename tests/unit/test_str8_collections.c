#include "base/nt_collections.h"
#include "base/nt_str8.h"
#include "unity.h"

#include <stdio.h>
#include <string.h>

void setUp(void) {}

void tearDown(void) {}

void test_str8_slicing_and_building(void)
{
    NtArena arena = nt_arena_create(NULL, 4096, true);

    NtString8 full = nt_str8_lit("north-text/base/str8");
    TEST_ASSERT_TRUE(nt_str8_equal(nt_str8_prefix(full, 10), nt_str8_lit("north-text")));
    TEST_ASSERT_TRUE(nt_str8_equal(nt_str8_skip(full, 11), nt_str8_lit("base/str8")));
    TEST_ASSERT_TRUE(nt_str8_equal(nt_str8_chop(full, 5), nt_str8_lit("north-text/base")));

    NtString8List list = nt_str8_split(&arena, full, '/');
    TEST_ASSERT_EQUAL_size_t(3, list.node_count);

    NtString8 rejoined = nt_str8_join(&arena, &list, nt_str8_lit("::"));
    TEST_ASSERT_TRUE(nt_str8_equal(rejoined, nt_str8_lit("north-text::base::str8")));

    NtString8 fmt = nt_str8_pushf(&arena, "v%d.%d", 1, 2);
    TEST_ASSERT_TRUE(nt_str8_equal(fmt, nt_str8_lit("v1.2")));

    nt_arena_destroy(&arena);
}

void test_str8_utf8_codec(void)
{
    uint8_t enc[4];
    size_t n = nt_utf8_encode(enc, 0x1F680u);
    TEST_ASSERT_EQUAL_size_t(4, n);

    NtDecodedCodepoint dec = nt_utf8_decode(enc, n);
    TEST_ASSERT_EQUAL_UINT32(0x1F680u, dec.codepoint);
    TEST_ASSERT_EQUAL_size_t(4, dec.advance);

    uint8_t overlong[] = {0xC0u, 0xAFu};
    TEST_ASSERT_FALSE(nt_str8_is_valid_utf8(nt_str8(overlong, sizeof(overlong))));

    uint8_t surrogate[] = {0xEDu, 0xA0u, 0x80u};
    TEST_ASSERT_FALSE(nt_str8_is_valid_utf8(nt_str8(surrogate, sizeof(surrogate))));
}

void test_stretchy_buffer_and_ring_buffer(void)
{
    int *arr = NULL;
    for (int i = 0; i < 200; ++i) {
        TEST_ASSERT_EQUAL_INT(1, nt_sb_push(NULL, arr, i * 3));
    }
    TEST_ASSERT_EQUAL_size_t(200, nt_sb_count(arr));
    TEST_ASSERT_EQUAL_INT(597, nt_sb_last(arr));
    TEST_ASSERT_EQUAL_INT(597, nt_sb_pop(arr));
    TEST_ASSERT_EQUAL_size_t(199, nt_sb_count(arr));
    nt_sb_free(arr);
    TEST_ASSERT_NULL(arr);

    NtRingBuffer rb = nt_ring_buffer_create(NULL, 16);
    for (uint8_t i = 0; i < 16; ++i) {
        TEST_ASSERT_TRUE(nt_ring_buffer_push(&rb, i));
    }
    TEST_ASSERT_FALSE(nt_ring_buffer_push(&rb, 99));
    for (uint8_t i = 0; i < 8; ++i) {
        uint8_t out = 0;
        TEST_ASSERT_TRUE(nt_ring_buffer_pop(&rb, &out));
        TEST_ASSERT_EQUAL_UINT8(i, out);
    }
    for (uint8_t i = 100; i < 108; ++i) {
        TEST_ASSERT_TRUE(nt_ring_buffer_push(&rb, i));
    }
    TEST_ASSERT_EQUAL_size_t(16, nt_ring_buffer_count(&rb));
    nt_ring_buffer_destroy(&rb);
}

void test_hash_map_crud_tombstones_and_resize(void)
{
    NtHashMap map = nt_hash_map_create(NULL, 16);
    char key[32];

    for (uintptr_t i = 0; i < 100; ++i) {
        snprintf(key, sizeof(key), "key_%zu", (size_t)i);
        TEST_ASSERT_TRUE(nt_hash_map_set(&map, key, i + 1000u));
    }
    TEST_ASSERT_EQUAL_size_t(100, map.count);

    for (uintptr_t i = 0; i < 50; ++i) {
        snprintf(key, sizeof(key), "key_%zu", (size_t)i);
        TEST_ASSERT_TRUE(nt_hash_map_delete(&map, key));
    }
    TEST_ASSERT_EQUAL_size_t(50, map.count);

    for (uintptr_t i = 50; i < 100; ++i) {
        snprintf(key, sizeof(key), "key_%zu", (size_t)i);
        uintptr_t val = 0;
        TEST_ASSERT_TRUE(nt_hash_map_get(&map, key, &val));
        TEST_ASSERT_EQUAL_UINT64((uint64_t)(i + 1000u), (uint64_t)val);
    }

    TEST_ASSERT_TRUE(nt_hash_map_set(&map, "key_75", 4242u));
    uintptr_t overwritten = 0;
    TEST_ASSERT_TRUE(nt_hash_map_get(&map, "key_75", &overwritten));
    TEST_ASSERT_EQUAL_UINT64(4242u, (uint64_t)overwritten);

    nt_hash_map_destroy(&map);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_str8_slicing_and_building);
    RUN_TEST(test_str8_utf8_codec);
    RUN_TEST(test_stretchy_buffer_and_ring_buffer);
    RUN_TEST(test_hash_map_crud_tombstones_and_resize);
    return UNITY_END();
}
