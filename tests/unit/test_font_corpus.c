#include "nt_outline.h"
#include "unity.h"

void setUp(void) {}
void tearDown(void) {}

static nt_font_instance *load_instance(const char *path)
{
    nt_font *font;
    nt_font_face *face;
    nt_font_instance *inst;
    nt_error error;
    nt_status status = nt_font_from_file(NULL, path, &font, &error);
    TEST_ASSERT_EQUAL_INT_MESSAGE(NT_OK, status, error.message);
    status = nt_font_face_create(font, 0, &face, &error);
    nt_font_release(font);
    TEST_ASSERT_EQUAL_INT_MESSAGE(NT_OK, status, error.message);
    nt_font_instance_desc desc = nt_font_instance_desc_default();
    nt_variation_coord weight = {NT_TAG('w', 'g', 'h', 't'), 700 * 65536};
    desc.coords = &weight;
    desc.coord_count = 1;
    status = nt_font_instance_create(face, &desc, &inst, &error);
    nt_font_face_release(face);
    TEST_ASSERT_EQUAL_INT_MESSAGE(NT_OK, status, error.message);
    return inst;
}

static void compare_fonts(const char *sfnt, const char *woff)
{
    nt_font_instance *original = load_instance(sfnt);
    nt_font_instance *decoded = load_instance(woff);
    const uint32_t characters[] = {'A', 'g', 0x00E9, 0x03A9};
    for (size_t i = 0; i < sizeof(characters) / sizeof(characters[0]); ++i) {
        uint32_t glyph = nt_font_face_map_codepoint(nt_font_instance_face(original), characters[i]);
        TEST_ASSERT_NOT_EQUAL(0, glyph);
        TEST_ASSERT_EQUAL_UINT32(
            glyph, nt_font_face_map_codepoint(nt_font_instance_face(decoded), characters[i]));
        uint64_t memory[16384];
        nt_scratch scratch = {memory, sizeof(memory)};
        nt_path left = {0};
        nt_path right = {0};
        nt_glyph_outline_metrics left_metrics;
        nt_glyph_outline_metrics right_metrics;
        TEST_ASSERT_EQUAL_INT(NT_OK, nt_outline_extract_path(original, glyph, 0, scratch, &left,
                                                             &left_metrics, NULL));
        TEST_ASSERT_EQUAL_INT(NT_OK, nt_outline_extract_path(decoded, glyph, 0, scratch, &right,
                                                             &right_metrics, NULL));
        TEST_ASSERT_EQUAL_INT32(left_metrics.h_advance, right_metrics.h_advance);
        TEST_ASSERT_EQUAL_size_t(left.verb_count, right.verb_count);
        TEST_ASSERT_EQUAL_size_t(left.point_count, right.point_count);
        TEST_ASSERT_EQUAL_MEMORY(left.verbs, right.verbs, left.verb_count);
        for (size_t j = 0; j < left.point_count; ++j) {
            TEST_ASSERT_EQUAL_INT32(left.points[j].x, right.points[j].x);
            TEST_ASSERT_EQUAL_INT32(left.points[j].y, right.points[j].y);
        }
        nt_path_destroy(&left);
        nt_path_destroy(&right);
    }
    nt_font_instance_release(original);
    nt_font_instance_release(decoded);
}

static void test_inter_variable_woff2_matches_raw(void)
{
    compare_fonts("InterVariable.ttf", "InterVariable.woff2");
}

static void test_cff2_variable_woff2_matches_raw(void)
{
    compare_fonts("SourceSans3VF-Upright.otf", "SourceSans3VF-Upright.woff2");
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_inter_variable_woff2_matches_raw);
    RUN_TEST(test_cff2_variable_woff2_matches_raw);
    return UNITY_END();
}
