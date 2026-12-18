#include "nt_unicode.h"
#include "unity.h"

void setUp(void) {}
void tearDown(void) {}

static void test_maximal_subparts(void)
{
    const char input[] = "\xF0\x90\x80"
                         "A"
                         "\xED\xA0\x80"
                         "\xEF\xBF\xBD";
    const uint32_t expected[] = {0xFFFD, 'A', 0xFFFD, 0xFFFD, 0xFFFD, 0xFFFD};
    const uint32_t offsets[] = {0, 3, 4, 5, 6, 7};
    uint32_t output[6];
    uint32_t map[6];
    size_t length = 0;
    TEST_ASSERT_EQUAL_INT(
        NT_OK, nt_utf8_to_utf32(input, sizeof(input) - 1, NT_UTF_REPLACE, output, 6, &length, map));
    TEST_ASSERT_EQUAL_UINT(6, length);
    TEST_ASSERT_EQUAL_UINT32_ARRAY(expected, output, 6);
    TEST_ASSERT_EQUAL_UINT32_ARRAY(offsets, map, 6);
    TEST_ASSERT_EQUAL_INT(NT_ERR_MALFORMED_UTF8,
                          nt_utf8_validate(input, sizeof(input) - 1, &length));
    TEST_ASSERT_EQUAL_UINT(0, length);
}

static void test_utf16_round_trip_with_nul(void)
{
    const char input[] = "A\0\xF0\x9F\x99\x82";
    const uint16_t expected[] = {'A', 0, 0xD83D, 0xDE42};
    const uint32_t offsets[] = {0, 1, 2, 2};
    uint16_t units[4];
    uint32_t map[6];
    char output[sizeof(input) - 1];
    size_t length = 0;
    TEST_ASSERT_EQUAL_INT(
        NT_OK, nt_utf8_to_utf16(input, sizeof(input) - 1, NT_UTF_STRICT, NULL, 0, &length, NULL));
    TEST_ASSERT_EQUAL_UINT(4, length);
    TEST_ASSERT_EQUAL_INT(
        NT_OK, nt_utf8_to_utf16(input, sizeof(input) - 1, NT_UTF_STRICT, units, 4, &length, map));
    TEST_ASSERT_EQUAL_UINT16_ARRAY(expected, units, 4);
    TEST_ASSERT_EQUAL_UINT32_ARRAY(offsets, map, 4);
    TEST_ASSERT_EQUAL_INT(
        NT_OK, nt_utf16_to_utf8(units, 4, NT_UTF_STRICT, output, sizeof(output), &length, map));
    TEST_ASSERT_EQUAL_UINT(sizeof(output), length);
    TEST_ASSERT_EQUAL_MEMORY(input, output, sizeof(output));
    const uint32_t byte_map[] = {0, 1, 2, 2, 2, 2};
    TEST_ASSERT_EQUAL_UINT32_ARRAY(byte_map, map, 6);
}

static void test_invalid_scalar_and_short_output(void)
{
    const uint32_t input[] = {0x110000, 'X'};
    const uint16_t unpaired[] = {0xD800, 'X', 0xDC00};
    char output[8] = {0};
    size_t length = 0;
    TEST_ASSERT_EQUAL_INT(NT_ERR_MALFORMED_UTF32,
                          nt_utf32_to_utf8(input, 2, NT_UTF_STRICT, NULL, 0, &length));
    TEST_ASSERT_EQUAL_INT(NT_ERR_MALFORMED_UTF16,
                          nt_utf16_to_utf8(unpaired, 3, NT_UTF_STRICT, NULL, 0, &length, NULL));
    TEST_ASSERT_EQUAL_INT(NT_ERR_BUFFER_TOO_SMALL,
                          nt_utf32_to_utf8(input, 2, NT_UTF_REPLACE, output, 3, &length));
    TEST_ASSERT_EQUAL_UINT(4, length);
    TEST_ASSERT_EQUAL_INT(0, output[0]);
    TEST_ASSERT_EQUAL_INT(NT_OK, nt_utf32_to_utf8(input, 2, NT_UTF_REPLACE, output, 4, &length));
    TEST_ASSERT_EQUAL_MEMORY("\xEF\xBF\xBD"
                             "X",
                             output, 4);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_maximal_subparts);
    RUN_TEST(test_utf16_round_trip_with_nul);
    RUN_TEST(test_invalid_scalar_and_short_output);
    return UNITY_END();
}
