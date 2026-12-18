#include "nt_outline.h"
#include "unity.h"

void setUp(void) {}
void tearDown(void) {}

static void test_extracts_triangle_and_scales_advance(void)
{
    nt_font *font;
    nt_font_face *face;
    nt_font_instance *instance;
    TEST_ASSERT_EQUAL_INT(NT_OK, nt_font_from_file(NULL, "synth_ttf.ttf", &font, NULL));
    TEST_ASSERT_EQUAL_INT(NT_OK, nt_font_face_create(font, 0, &face, NULL));
    nt_font_release(font);
    nt_font_instance_desc desc = nt_font_instance_desc_default();
    desc.size_16d16 = 20 * 65536;
    TEST_ASSERT_EQUAL_INT(NT_OK, nt_font_instance_create(face, &desc, &instance, NULL));
    nt_font_face_release(face);
    uint64_t memory[512];
    nt_path path = {0};
    nt_glyph_outline_metrics metrics;
    TEST_ASSERT_EQUAL_INT(NT_OK, nt_outline_extract_path(instance, 1, NT_OUTLINE_FLAG_Y_DOWN,
                                                         (nt_scratch){memory, sizeof(memory)},
                                                         &path, &metrics, NULL));
    const uint8_t verbs[] = {NT_PATH_MOVE, NT_PATH_LINE, NT_PATH_LINE, NT_PATH_CLOSE};
    TEST_ASSERT_EQUAL_size_t(4, path.verb_count);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(verbs, path.verbs, 4);
    TEST_ASSERT_EQUAL_size_t(3, path.point_count);
    TEST_ASSERT_EQUAL_INT32(384, path.points[1].x);
    TEST_ASSERT_EQUAL_INT32(-512, path.points[2].y);
    TEST_ASSERT_EQUAL_INT32(768, metrics.h_advance);
    TEST_ASSERT_EQUAL_INT32(-512, metrics.bounds.min_y);
    nt_path_destroy(&path);
    nt_font_instance_release(instance);
}

static void test_cff_cubic_from_global_subroutine(void)
{
    nt_font *font;
    nt_font_face *face;
    nt_font_instance *instance;
    TEST_ASSERT_EQUAL_INT(NT_OK, nt_font_from_file(NULL, "synth_cff.otf", &font, NULL));
    TEST_ASSERT_EQUAL_INT(NT_OK, nt_font_face_create(font, 0, &face, NULL));
    nt_font_release(font);
    nt_font_instance_desc desc = nt_font_instance_desc_default();
    TEST_ASSERT_EQUAL_INT(NT_OK, nt_font_instance_create(face, &desc, &instance, NULL));
    nt_font_face_release(face);
    nt_path path = {0};
    TEST_ASSERT_EQUAL_INT(NT_OK, nt_outline_extract_path(instance, 1, NT_OUTLINE_FLAG_UNSCALED,
                                                         (nt_scratch){0}, &path, NULL, NULL));
    const uint8_t verbs[] = {NT_PATH_MOVE, NT_PATH_CUBIC, NT_PATH_CLOSE};
    TEST_ASSERT_EQUAL_size_t(3, path.verb_count);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(verbs, path.verbs, 3);
    TEST_ASSERT_EQUAL_size_t(4, path.point_count);
    TEST_ASSERT_EQUAL_INT32(6400, path.points[3].x);
    TEST_ASSERT_EQUAL_INT32(12800, path.points[3].y);
    nt_path_destroy(&path);
    nt_font_instance_release(instance);
}

static void test_cff_font_matrix_transforms_the_path(void)
{
    nt_font *font;
    nt_font_face *face;
    nt_font_instance *instance;
    TEST_ASSERT_EQUAL_INT(NT_OK, nt_font_from_file(NULL, "synth_cff_matrix.otf", &font, NULL));
    TEST_ASSERT_EQUAL_INT(NT_OK, nt_font_face_create(font, 0, &face, NULL));
    nt_font_release(font);
    nt_font_instance_desc desc = nt_font_instance_desc_default();
    TEST_ASSERT_EQUAL_INT(NT_OK, nt_font_instance_create(face, &desc, &instance, NULL));
    nt_font_face_release(face);
    nt_path path = {0};
    TEST_ASSERT_EQUAL_INT(NT_OK, nt_outline_extract_path(instance, 1, NT_OUTLINE_FLAG_UNSCALED,
                                                         (nt_scratch){0}, &path, NULL, NULL));
    TEST_ASSERT_EQUAL_size_t(4, path.point_count);
    TEST_ASSERT_EQUAL_INT32(10 * 64, path.points[0].x);
    TEST_ASSERT_EQUAL_INT32(-20 * 64, path.points[0].y);
    TEST_ASSERT_EQUAL_INT32(210 * 64, path.points[3].x);
    TEST_ASSERT_EQUAL_INT32(180 * 64, path.points[3].y);
    nt_path_destroy(&path);
    nt_font_instance_release(instance);
}

static void test_gvar_applies_deltas_to_points_and_advance(void)
{
    nt_font *font;
    nt_font_face *face;
    nt_font_instance *instance;
    TEST_ASSERT_EQUAL_INT(NT_OK, nt_font_from_file(NULL, "synth_vf_ttf.ttf", &font, NULL));
    TEST_ASSERT_EQUAL_INT(NT_OK, nt_font_face_create(font, 0, &face, NULL));
    nt_font_release(font);
    nt_font_instance_desc desc = nt_font_instance_desc_default();
    desc.size_16d16 = 20 * 65536;
    nt_variation_coord coord = {NT_TAG('w', 'g', 'h', 't'), 900 * 65536};
    desc.coords = &coord;
    desc.coord_count = 1;
    TEST_ASSERT_EQUAL_INT(NT_OK, nt_font_instance_create(face, &desc, &instance, NULL));
    nt_font_face_release(face);
    uint64_t memory[1024];
    nt_path path = {0};
    nt_glyph_outline_metrics metrics;
    TEST_ASSERT_EQUAL_INT(NT_OK, nt_outline_extract_path(instance, 1, NT_OUTLINE_FLAG_UNSCALED,
                                                         (nt_scratch){memory, sizeof(memory)},
                                                         &path, &metrics, NULL));
    TEST_ASSERT_EQUAL_INT32(340 * 64, path.points[1].x);
    TEST_ASSERT_EQUAL_INT32(650 * 64, metrics.h_advance);
    int32_t advance;
    TEST_ASSERT_EQUAL_INT(NT_OK, nt_font_instance_glyph_hmetrics(instance, 1, &advance, NULL));
    TEST_ASSERT_EQUAL_INT32(832, advance);
    nt_path_destroy(&path);
    nt_font_instance_release(instance);
}

static void test_composite_matrix_overlap_and_implied_points(void)
{
    nt_font *font;
    nt_font_face *face;
    nt_font_instance *instance;
    TEST_ASSERT_EQUAL_INT(NT_OK, nt_font_from_file(NULL, "synth_composite.ttf", &font, NULL));
    TEST_ASSERT_EQUAL_INT(NT_OK, nt_font_face_create(font, 0, &face, NULL));
    nt_font_release(font);
    nt_font_instance_desc desc = nt_font_instance_desc_default();
    TEST_ASSERT_EQUAL_INT(NT_OK, nt_font_instance_create(face, &desc, &instance, NULL));
    nt_font_face_release(face);
    uint64_t memory[1024];
    nt_scratch scratch = {memory, sizeof(memory)};
    nt_path path = {0};
    nt_glyph_outline_metrics metrics;
    TEST_ASSERT_EQUAL_INT(NT_OK, nt_outline_extract_path(instance, 2, NT_OUTLINE_FLAG_UNSCALED,
                                                         scratch, &path, &metrics, NULL));
    TEST_ASSERT_EQUAL_size_t(3, path.point_count);
    TEST_ASSERT_EQUAL_INT32(500 * 64, path.points[0].x);
    TEST_ASSERT_EQUAL_INT32(350 * 64, path.points[1].y);
    TEST_ASSERT_EQUAL_INT32(100 * 64, path.points[2].x);
    TEST_ASSERT_EQUAL_INT32(600 * 64, metrics.h_advance);
    TEST_ASSERT_TRUE(metrics.has_overlap);
    nt_path_destroy(&path);
    TEST_ASSERT_EQUAL_INT(NT_OK,
                          nt_outline_extract_path(instance, 2, 0, scratch, &path, &metrics, NULL));
    TEST_ASSERT_EQUAL_INT32(51, path.points[0].y);
    int32_t advance = metrics.h_advance;
    nt_path_destroy(&path);
    TEST_ASSERT_EQUAL_INT(NT_OK,
                          nt_outline_extract_path(instance, 2, NT_OUTLINE_FLAG_GRID_FIT_COMPOSITES,
                                                  scratch, &path, &metrics, NULL));
    TEST_ASSERT_EQUAL_INT32(64, path.points[0].y);
    TEST_ASSERT_EQUAL_INT32(advance, metrics.h_advance);
    nt_path_destroy(&path);
    TEST_ASSERT_EQUAL_INT(NT_OK, nt_outline_extract_path(instance, 3, NT_OUTLINE_FLAG_UNSCALED,
                                                         scratch, &path, &metrics, NULL));
    const uint8_t verbs[] = {NT_PATH_MOVE, NT_PATH_QUAD, NT_PATH_QUAD, NT_PATH_QUAD, NT_PATH_CLOSE};
    TEST_ASSERT_EQUAL_size_t(5, path.verb_count);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(verbs, path.verbs, 5);
    TEST_ASSERT_EQUAL_INT32(75 * 64, path.points[0].x);
    TEST_ASSERT_EQUAL_INT32(200 * 64, path.points[0].y);
    TEST_ASSERT_TRUE(metrics.has_overlap);
    nt_path_destroy(&path);
    nt_font_instance_release(instance);
}

static void test_gvar_interpolates_untouched_contour_points(void)
{
    nt_font *font;
    nt_font_face *face;
    nt_font_instance *instance;
    TEST_ASSERT_EQUAL_INT(NT_OK, nt_font_from_file(NULL, "synth_iup.ttf", &font, NULL));
    TEST_ASSERT_EQUAL_INT(NT_OK, nt_font_face_create(font, 0, &face, NULL));
    nt_font_release(font);
    nt_font_instance_desc desc = nt_font_instance_desc_default();
    nt_variation_coord weight = {NT_TAG('w', 'g', 'h', 't'), 900 * 65536};
    desc.coords = &weight;
    desc.coord_count = 1;
    TEST_ASSERT_EQUAL_INT(NT_OK, nt_font_instance_create(face, &desc, &instance, NULL));
    nt_font_face_release(face);
    uint64_t memory[1024];
    nt_path path = {0};
    nt_glyph_outline_metrics metrics;
    TEST_ASSERT_EQUAL_INT(NT_OK, nt_outline_extract_path(instance, 1, NT_OUTLINE_FLAG_UNSCALED,
                                                         (nt_scratch){memory, sizeof(memory)},
                                                         &path, &metrics, NULL));
    TEST_ASSERT_EQUAL_INT32(40 * 64, path.points[0].x);
    TEST_ASSERT_EQUAL_INT32(340 * 64, path.points[1].x);
    TEST_ASSERT_EQUAL_INT32(190 * 64, path.points[2].x);
    TEST_ASSERT_EQUAL_INT32(600 * 64, metrics.h_advance);
    nt_path_destroy(&path);
    nt_font_instance_release(instance);
}

static void test_outline_scratch_fallback_requires_opt_in(void)
{
    const uint32_t flags[] = {NT_CONTEXT_FLAG_NONE, NT_CONTEXT_FLAG_SCRATCH_FALLBACK};
    const nt_status expected[] = {NT_ERR_SCRATCH_EXHAUSTED, NT_OK};
    for (size_t i = 0; i < 2; ++i) {
        nt_context_desc context_desc = nt_context_desc_default();
        context_desc.flags = flags[i];
        nt_context *context;
        nt_font *font;
        nt_font_face *face;
        nt_font_instance *instance;
        TEST_ASSERT_EQUAL_INT(NT_OK, nt_context_create(&context_desc, &context, NULL));
        TEST_ASSERT_EQUAL_INT(NT_OK, nt_font_from_file(context, "synth_ttf.ttf", &font, NULL));
        nt_context_release(context);
        TEST_ASSERT_EQUAL_INT(NT_OK, nt_font_face_create(font, 0, &face, NULL));
        nt_font_release(font);
        nt_font_instance_desc desc = nt_font_instance_desc_default();
        TEST_ASSERT_EQUAL_INT(NT_OK, nt_font_instance_create(face, &desc, &instance, NULL));
        nt_font_face_release(face);
        nt_path path = {0};
        nt_status status =
            nt_outline_extract_path(instance, 1, 0, (nt_scratch){0}, &path, NULL, NULL);
        nt_font_instance_release(instance);
        TEST_ASSERT_EQUAL_INT(expected[i], status);
        TEST_ASSERT_EQUAL_size_t(i ? 3 : 0, path.point_count);
        nt_path_destroy(&path);
    }
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_extracts_triangle_and_scales_advance);
    RUN_TEST(test_cff_cubic_from_global_subroutine);
    RUN_TEST(test_cff_font_matrix_transforms_the_path);
    RUN_TEST(test_gvar_applies_deltas_to_points_and_advance);
    RUN_TEST(test_composite_matrix_overlap_and_implied_points);
    RUN_TEST(test_gvar_interpolates_untouched_contour_points);
    RUN_TEST(test_outline_scratch_fallback_requires_opt_in);
    return UNITY_END();
}
