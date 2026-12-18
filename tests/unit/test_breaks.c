#include "nt_unicode.h"
#include "unity.h"

void setUp(void) {}
void tearDown(void) {}

static void test_soft_hyphen_and_crlf(void)
{
    const char text[] = "ab\xC2\xAD"
                        "cd\r\nx";
    nt_line_break_iter it;
    nt_line_break_iter_init(&it, text, sizeof(text) - 1, NT_UTF_STRICT, NULL, NULL);
    const size_t offsets[] = {4, 8, 9};
    const nt_line_break_kind kinds[] = {NT_LINE_BREAK_HYPHEN, NT_LINE_BREAK_MANDATORY,
                                        NT_LINE_BREAK_MANDATORY};
    size_t offset;
    nt_line_break_kind kind;
    nt_status status;
    for (size_t i = 0; i < 3; ++i) {
        TEST_ASSERT_TRUE(nt_line_break_iter_next(&it, &offset, &kind, &status));
        TEST_ASSERT_EQUAL_size_t(offsets[i], offset);
        TEST_ASSERT_EQUAL_INT(kinds[i], kind);
    }
    TEST_ASSERT_FALSE(nt_line_break_iter_next(&it, &offset, &kind, &status));
    TEST_ASSERT_EQUAL_INT(NT_OK, status);
}

static nt_line_break_kind tailor(void *user, size_t offset, nt_line_break_kind kind)
{
    const size_t *selected = user;
    return offset == *selected ? NT_LINE_BREAK_ALLOW : kind;
}

static void test_tailoring_preserves_non_tailorable_positions(void)
{
    const char text[] = "ab\r\n";
    size_t selected = 3;
    nt_line_break_iter it;
    nt_line_break_iter_init(&it, text, sizeof(text) - 1, NT_UTF_STRICT, tailor, &selected);
    size_t offset;
    nt_line_break_kind kind;
    TEST_ASSERT_TRUE(nt_line_break_iter_next(&it, &offset, &kind, NULL));
    TEST_ASSERT_EQUAL_size_t(4, offset);
    TEST_ASSERT_EQUAL_INT(NT_LINE_BREAK_MANDATORY, kind);
    selected = 1;
    nt_line_break_iter_init(&it, text, sizeof(text) - 1, NT_UTF_STRICT, tailor, &selected);
    TEST_ASSERT_TRUE(nt_line_break_iter_next(&it, &offset, &kind, NULL));
    TEST_ASSERT_EQUAL_size_t(1, offset);
    TEST_ASSERT_EQUAL_INT(NT_LINE_BREAK_ALLOW, kind);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_soft_hyphen_and_crlf);
    RUN_TEST(test_tailoring_preserves_non_tailorable_positions);
    return UNITY_END();
}
