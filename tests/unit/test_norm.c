#include "nt_unicode.h"
#include "unity.h"

void setUp(void) {}
void tearDown(void) {}

static void test_reorder_and_compose_preserve_offsets(void)
{
    const char input[] = "a\xCC\x95\xCC\x80";
    char output[8];
    uint32_t offsets[8];
    uint32_t expected[] = {0, 0, 1, 1};
    size_t length;
    uint64_t memory[64];
    nt_scratch scratch = {memory, sizeof(memory)};
    TEST_ASSERT_EQUAL_INT(NT_OK,
                          nt_unicode_normalize_utf8(NULL, scratch, NT_NORM_NFC, NT_UTF_STRICT,
                                                    input, sizeof(input) - 1, output,
                                                    sizeof(output), &length, offsets, 8));
    TEST_ASSERT_EQUAL_UINT(4, length);
    TEST_ASSERT_EQUAL_MEMORY("\xC3\xA0\xCC\x95", output, 4);
    TEST_ASSERT_EQUAL_UINT32_ARRAY(expected, offsets, 4);
}

static void test_normalizing_requires_scratch_for_decomposition(void)
{
    const char input[] = "\xEF\xAC\x83";
    char output[4] = {0};
    size_t length;
    nt_scratch empty = {0};
    TEST_ASSERT_EQUAL_INT(NT_ERR_SCRATCH_EXHAUSTED,
                          nt_unicode_normalize_utf8(NULL, empty, NT_NORM_NFKD, NT_UTF_STRICT, input,
                                                    sizeof(input) - 1, output, sizeof(output),
                                                    &length, NULL, 0));
    TEST_ASSERT_EQUAL_INT(0, output[0]);
    nt_context_desc desc = nt_context_desc_default();
    desc.flags = NT_CONTEXT_FLAG_SCRATCH_FALLBACK;
    nt_context *ctx;
    TEST_ASSERT_EQUAL_INT(NT_OK, nt_context_create(&desc, &ctx, NULL));
    nt_status status =
        nt_unicode_normalize_utf8(ctx, empty, NT_NORM_NFKD, NT_UTF_STRICT, input, sizeof(input) - 1,
                                  output, sizeof(output), &length, NULL, 0);
    nt_context_release(ctx);
    TEST_ASSERT_EQUAL_INT(NT_OK, status);
    TEST_ASSERT_EQUAL_UINT(3, length);
    TEST_ASSERT_EQUAL_MEMORY("ffi", output, 3);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_reorder_and_compose_preserve_offsets);
    RUN_TEST(test_normalizing_requires_scratch_for_decomposition);
    return UNITY_END();
}
