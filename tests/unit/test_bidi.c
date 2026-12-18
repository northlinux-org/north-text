#include "nt_unicode.h"
#include "unity.h"

void setUp(void) {}
void tearDown(void) {}

static void test_line_resets_its_trailing_whitespace(void)
{
    const char text[] = "A\xD7\x90 \xD7\x91";
    uint8_t levels[4];
    size_t count;
    uint64_t memory[128];
    nt_scratch scratch = {memory, sizeof(memory)};
    nt_bidi_dir dir;
    TEST_ASSERT_EQUAL_INT(NT_OK,
                          nt_bidi_resolve(NULL, scratch, text, sizeof(text) - 1, NT_UTF_STRICT,
                                          NT_BIDI_AUTO, &dir, levels, 4, NULL, 0, &count, NULL));
    TEST_ASSERT_EQUAL_INT(NT_BIDI_LTR, dir);
    TEST_ASSERT_EQUAL_UINT8(1, levels[2]);
    nt_bidi_run visual[3];
    TEST_ASSERT_EQUAL_INT(NT_OK,
                          nt_bidi_reorder_line(NULL, scratch, text, sizeof(text) - 1, 1, 4,
                                               NT_UTF_STRICT, dir, levels, 4, visual, 3, &count));
    TEST_ASSERT_EQUAL_size_t(2, count);
    TEST_ASSERT_EQUAL_UINT8(1, visual[0].level);
    TEST_ASSERT_EQUAL_size_t(1, visual[0].byte_start);
    TEST_ASSERT_EQUAL_UINT8(0, visual[1].level);
    TEST_ASSERT_EQUAL_size_t(3, visual[1].byte_start);
    TEST_ASSERT_EQUAL_INT(NT_ERR_INVALID_ARGUMENT,
                          nt_bidi_reorder_line(NULL, scratch, text, sizeof(text) - 1, 2, 4,
                                               NT_UTF_STRICT, dir, levels, 4, visual, 3, &count));
}

static void test_bidi_reports_first_invalid_byte(void)
{
    const char text[] = "a\xF0\x90";
    uint64_t memory[128];
    nt_scratch scratch = {memory, sizeof(memory)};
    size_t count;
    nt_error error;
    TEST_ASSERT_EQUAL_INT(NT_ERR_MALFORMED_UTF8,
                          nt_bidi_resolve(NULL, scratch, text, sizeof(text) - 1, NT_UTF_STRICT,
                                          NT_BIDI_AUTO, NULL, NULL, 0, NULL, 0, &count, &error));
    TEST_ASSERT_EQUAL_UINT64(1, error.byte_offset);
    TEST_ASSERT_EQUAL_UINT32(NT_SUBSYSTEM_UNICODE, error.subsystem);
}

static void test_bidi_accepts_a_trailing_crlf(void)
{
    const char text[] = "\xD7\x90\r\n";
    uint64_t memory[128];
    nt_scratch scratch = {memory, sizeof(memory)};
    uint8_t levels[3];
    nt_bidi_dir dir;
    size_t count;
    TEST_ASSERT_EQUAL_INT(NT_OK,
                          nt_bidi_resolve(NULL, scratch, text, sizeof(text) - 1, NT_UTF_STRICT,
                                          NT_BIDI_AUTO, &dir, levels, 3, NULL, 0, &count, NULL));
    TEST_ASSERT_EQUAL_INT(NT_BIDI_RTL, dir);
    const uint8_t expected[] = {1, 1, 1};
    TEST_ASSERT_EQUAL_UINT8_ARRAY(expected, levels, 3);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_line_resets_its_trailing_whitespace);
    RUN_TEST(test_bidi_reports_first_invalid_byte);
    RUN_TEST(test_bidi_accepts_a_trailing_crlf);
    return UNITY_END();
}
