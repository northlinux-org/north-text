#include "nt_unicode.h"
#include "unity.h"

void setUp(void) {}
void tearDown(void) {}

static void test_paired_brackets_use_the_enclosing_script(void)
{
    const char text[] = "a(\xCE\xB3)b";
    uint64_t memory[64];
    nt_scratch scratch = {memory, sizeof(memory)};
    nt_script_run runs[3];
    size_t count;
    TEST_ASSERT_EQUAL_INT(NT_OK, nt_script_itemize(NULL, scratch, text, sizeof(text) - 1,
                                                   NT_UTF_STRICT, runs, 3, &count));
    TEST_ASSERT_EQUAL_UINT(3, count);
    TEST_ASSERT_EQUAL_INT(NT_SCRIPT_LATN, runs[0].script);
    TEST_ASSERT_EQUAL_UINT(2, runs[0].byte_end);
    TEST_ASSERT_EQUAL_INT(NT_SCRIPT_GREK, runs[1].script);
    TEST_ASSERT_EQUAL_UINT(4, runs[1].byte_end);
    TEST_ASSERT_EQUAL_INT(NT_SCRIPT_LATN, runs[2].script);
    TEST_ASSERT_EQUAL_UINT(6, runs[2].byte_end);
}

static void test_script_extensions_intersect_without_splitting_marks(void)
{
    const char text[] = "\xE3\x83\xBC\xE3\x82\xA2"
                        "x\xD6\xB0";
    uint64_t memory[64];
    nt_scratch scratch = {memory, sizeof(memory)};
    nt_script_run runs[2];
    size_t count;
    TEST_ASSERT_EQUAL_INT(NT_OK, nt_script_itemize(NULL, scratch, text, sizeof(text) - 1,
                                                   NT_UTF_STRICT, runs, 2, &count));
    TEST_ASSERT_EQUAL_UINT(2, count);
    TEST_ASSERT_EQUAL_INT(NT_SCRIPT_KANA, runs[0].script);
    TEST_ASSERT_EQUAL_UINT(6, runs[0].byte_end);
    TEST_ASSERT_EQUAL_INT(NT_SCRIPT_LATN, runs[1].script);
    TEST_ASSERT_EQUAL_UINT(9, runs[1].byte_end);
}

static void test_vertical_runs_keep_enclosing_marks_and_transforms(void)
{
    const char text[] = "A\xE2\x83\x9D"
                        "B"
                        "\xE3\x80\x81";
    nt_vert_run runs[3];
    size_t count;
    TEST_ASSERT_EQUAL_INT(NT_OK,
                          nt_vert_itemize(text, sizeof(text) - 1, NT_UTF_STRICT, runs, 3, &count));
    TEST_ASSERT_EQUAL_UINT(3, count);
    TEST_ASSERT_EQUAL_INT(NT_VO_U, runs[0].orientation);
    TEST_ASSERT_EQUAL_UINT(4, runs[0].byte_end);
    TEST_ASSERT_EQUAL_INT(NT_VO_R, runs[1].orientation);
    TEST_ASSERT_EQUAL_INT(NT_VO_TU, runs[2].orientation);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_paired_brackets_use_the_enclosing_script);
    RUN_TEST(test_script_extensions_intersect_without_splitting_marks);
    RUN_TEST(test_vertical_runs_keep_enclosing_marks_and_transforms);
    return UNITY_END();
}
