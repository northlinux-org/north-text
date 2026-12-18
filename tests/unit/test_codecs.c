#include "font/nt_brotli.h"
#include "font/nt_inflate.h"
#include "unity.h"

void setUp(void) {}
void tearDown(void) {}

static void test_gzip_integrity_and_output_capacity(void)
{
    uint8_t data[] = {0x1f, 0x8b, 8,    0,    0,    0,    0,    0,    0,    0xff, 0xcb, 0xcb,
                      0x2f, 0x2a, 0xc9, 0xd0, 0x2d, 0x49, 0xad, 0x28, 0x51, 0xc8, 0x1b, 0x0a,
                      0x4c, 0,    0x14, 0xc5, 0x8d, 0x27, 0xb0, 0,    0,    0};
    uint8_t output[176];
    size_t length;
    nt_font_table_view view = {data, sizeof(data)};
    TEST_ASSERT_EQUAL_INT(NT_OK,
                          nt_inflate(view, NT_DEFLATE_GZIP, output, sizeof(output), &length));
    TEST_ASSERT_EQUAL_size_t(sizeof(output), length);
    for (size_t i = 0; i < sizeof(output); i += 11) {
        TEST_ASSERT_EQUAL_MEMORY("north-text ", output + i, 11);
    }
    TEST_ASSERT_EQUAL_INT(NT_ERR_BUFFER_TOO_SMALL,
                          nt_inflate(view, NT_DEFLATE_GZIP, output, sizeof(output) - 1, &length));
    data[sizeof(data) - 8] ^= 1u;
    TEST_ASSERT_EQUAL_INT(NT_ERR_INVALID_FONT,
                          nt_inflate(view, NT_DEFLATE_GZIP, output, sizeof(output), &length));
}

static void test_brotli_dictionary_words_and_uncompressed_block(void)
{
    const uint8_t compressed[] = {
        0x1b, 0x3d, 0x00, 0xe0, 0x1d, 0xa9, 0x53, 0x9f, 0x3b, 0x74, 0x29, 0xf4, 0x26,
        0x57, 0x74, 0x7a, 0x95, 0xc6, 0xd6, 0x93, 0x00, 0x13, 0x0c, 0x3c, 0x9a, 0x61,
        0x5a, 0xc5, 0x8c, 0xd3, 0xc8, 0xb8, 0xae, 0x4f, 0xb0, 0x22, 0x02,
    };
    const uint8_t stored[] = {0x0b, 0x00, 0x80, 'a', 3};
    const char expected[] = "Brotli dictionary compression transformed internationalization";
    uint8_t output[sizeof(expected) - 1];
    size_t length;
    TEST_ASSERT_EQUAL_INT(NT_OK,
                          nt_brotli(NULL, (nt_font_table_view){compressed, sizeof(compressed)},
                                    output, sizeof(output), &length));
    TEST_ASSERT_EQUAL_size_t(sizeof(output), length);
    TEST_ASSERT_EQUAL_MEMORY(expected, output, length);
    TEST_ASSERT_EQUAL_INT(
        NT_OK, nt_brotli(NULL, (nt_font_table_view){stored, sizeof(stored)}, output, 1, &length));
    TEST_ASSERT_EQUAL_size_t(1, length);
    TEST_ASSERT_EQUAL_UINT8('a', output[0]);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_gzip_integrity_and_output_capacity);
    RUN_TEST(test_brotli_dictionary_words_and_uncompressed_block);
    return UNITY_END();
}
