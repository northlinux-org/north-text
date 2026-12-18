#include "font/nt_gvar.h"
#include "nt_font.h"
#include "nt_outline.h"
#include "unity.h"

void setUp(void) {}
void tearDown(void) {}

static void test_optical_sizing_precedence(void)
{
    nt_font *font;
    nt_font_face *face;
    TEST_ASSERT_EQUAL_INT(NT_OK, nt_font_from_file(NULL, "synth_vf_ttf.ttf", &font, NULL));
    TEST_ASSERT_EQUAL_INT(NT_OK, nt_font_face_create(font, 0, &face, NULL));
    nt_font_release(font);
    TEST_ASSERT_EQUAL_size_t(2, nt_font_face_axis_count(face));
    TEST_ASSERT_EQUAL_size_t(1, nt_font_face_named_instance_count(face));
    nt_font_instance_desc desc = nt_font_instance_desc_default();
    desc.size_16d16 = 32 * 65536;
    const int32_t expected[] = {24 * 65536, 24 * 65536, 48 * 65536, 12 * 65536};
    const int16_t optical_normalized[] = {3277, 3277, 9830, 0};
    for (size_t i = 0; i < 4; ++i) {
        if (i == 1) {
            desc.named_instance_index = 0;
            desc.size_16d16 = 16 * 65536;
        } else if (i == 2) {
            desc.optical_sizing = NT_OPTICAL_SIZING_MANUAL;
            desc.optical_size_pt_16d16 = 48 * 65536;
        } else if (i == 3) {
            desc.named_instance_index = NT_NAMED_INSTANCE_NONE;
            desc.optical_sizing = NT_OPTICAL_SIZING_NONE;
        }
        nt_font_instance *instance;
        TEST_ASSERT_EQUAL_INT(NT_OK, nt_font_instance_create(face, &desc, &instance, NULL));
        int32_t optical;
        TEST_ASSERT_EQUAL_INT(NT_OK, nt_font_instance_resolved_opsz(instance, &optical));
        TEST_ASSERT_EQUAL_INT32(expected[i], optical);
        int16_t coords[2];
        size_t count;
        TEST_ASSERT_EQUAL_INT(NT_OK,
                              nt_font_instance_normalized_coords(instance, coords, 2, &count));
        TEST_ASSERT_EQUAL_size_t(2, count);
        TEST_ASSERT_EQUAL_INT16(optical_normalized[i], coords[1]);
        nt_font_instance_release(instance);
    }
    nt_font_face_release(face);
}

static void test_cvar_applies_control_value_deltas(void)
{
    nt_font *font;
    nt_font_face *face;
    nt_font_instance *inst;
    TEST_ASSERT_EQUAL_INT(NT_OK, nt_font_from_file(NULL, "synth_vf_ttf.ttf", &font, NULL));
    TEST_ASSERT_EQUAL_INT(NT_OK, nt_font_face_create(font, 0, &face, NULL));
    nt_font_release(font);
    nt_font_instance_desc desc = nt_font_instance_desc_default();
    nt_variation_coord weight = {NT_TAG('w', 'g', 'h', 't'), 900 * 65536};
    desc.coords = &weight;
    desc.coord_count = 1;
    TEST_ASSERT_EQUAL_INT(NT_OK, nt_font_instance_create(face, &desc, &inst, NULL));
    nt_font_face_release(face);
    uint64_t scratch[256];
    NtArena arena = nt_arena_from_scratch((nt_scratch){scratch, sizeof(scratch)}, NULL);
    int32_t cvt[2];
    size_t count;
    nt_status status = nt_font_control_values(inst, &arena, cvt, 2, &count);
    nt_arena_destroy(&arena);
    nt_font_instance_release(inst);
    TEST_ASSERT_EQUAL_INT(NT_OK, status);
    TEST_ASSERT_EQUAL_size_t(2, count);
    TEST_ASSERT_EQUAL_INT32(14 * 64, cvt[0]);
    TEST_ASSERT_EQUAL_INT32(20 * 64, cvt[1]);
}

static void test_cross_axis_mapping_and_variation_metrics(void)
{
    nt_font *font;
    nt_font_face *face;
    nt_font_instance *inst;
    TEST_ASSERT_EQUAL_INT(NT_OK, nt_font_from_file(NULL, "synth_var_metrics.ttf", &font, NULL));
    TEST_ASSERT_EQUAL_INT(NT_OK, nt_font_face_create(font, 0, &face, NULL));
    nt_font_release(font);
    nt_variation_coord weight = {NT_TAG('w', 'g', 'h', 't'), 900 * 65536};
    nt_font_instance_desc desc = nt_font_instance_desc_default();
    desc.size_16d16 = 20 * 65536;
    desc.optical_sizing = NT_OPTICAL_SIZING_NONE;
    desc.coords = &weight;
    desc.coord_count = 1;
    TEST_ASSERT_EQUAL_INT(NT_OK, nt_font_instance_create(face, &desc, &inst, NULL));
    nt_font_face_release(face);
    int16_t coords[2];
    size_t count;
    TEST_ASSERT_EQUAL_INT(NT_OK, nt_font_instance_normalized_coords(inst, coords, 2, &count));
    TEST_ASSERT_EQUAL_size_t(2, count);
    TEST_ASSERT_EQUAL_INT16(16384, coords[0]);
    TEST_ASSERT_EQUAL_INT16(4096, coords[1]);
    int32_t advance;
    int32_t bearing;
    int32_t origin;
    TEST_ASSERT_EQUAL_INT(NT_OK, nt_font_instance_glyph_hmetrics(inst, 1, &advance, &bearing));
    TEST_ASSERT_EQUAL_INT32(845, advance);
    TEST_ASSERT_EQUAL_INT32(51, bearing);
    TEST_ASSERT_EQUAL_INT(NT_OK,
                          nt_font_instance_glyph_vmetrics(inst, 1, &advance, &bearing, &origin));
    TEST_ASSERT_EQUAL_INT32(1382, advance);
    TEST_ASSERT_EQUAL_INT32(141, bearing);
    TEST_ASSERT_EQUAL_INT32(653, origin);
    nt_font_scaled_metrics metrics;
    TEST_ASSERT_EQUAL_INT(NT_OK, nt_font_instance_metrics(inst, &metrics));
    TEST_ASSERT_EQUAL_INT32(1152, metrics.ascent);
    nt_font_instance_release(inst);
}

static void test_cff2_blends_path_coordinates(void)
{
    nt_font *font;
    nt_font_face *face;
    TEST_ASSERT_EQUAL_INT(NT_OK, nt_font_from_file(NULL, "synth_cff2.otf", &font, NULL));
    TEST_ASSERT_EQUAL_INT(NT_OK, nt_font_face_create(font, 0, &face, NULL));
    nt_font_release(font);
    nt_font_instance_desc desc = nt_font_instance_desc_default();
    nt_variation_coord weight = {NT_TAG('w', 'g', 'h', 't'), 400 * 65536};
    desc.coords = &weight;
    desc.coord_count = 1;
    for (int32_t i = 0; i < 3; ++i) {
        weight.value_16d16 = (400 + 250 * i) * 65536;
        nt_font_instance *inst;
        TEST_ASSERT_EQUAL_INT(NT_OK, nt_font_instance_create(face, &desc, &inst, NULL));
        nt_path path = {0};
        TEST_ASSERT_EQUAL_INT(NT_OK, nt_outline_extract_path(inst, 1, NT_OUTLINE_FLAG_UNSCALED,
                                                             (nt_scratch){0}, &path, NULL, NULL));
        TEST_ASSERT_EQUAL_size_t(3, path.point_count);
        TEST_ASSERT_EQUAL_INT32((100 + i * 25) * 64, path.points[1].x);
        TEST_ASSERT_EQUAL_INT32(200 * 64, path.points[2].y);
        nt_path_destroy(&path);
        nt_font_instance_release(inst);
    }
    nt_font_face_release(face);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_optical_sizing_precedence);
    RUN_TEST(test_cvar_applies_control_value_deltas);
    RUN_TEST(test_cross_axis_mapping_and_variation_metrics);
    RUN_TEST(test_cff2_blends_path_coordinates);
    return UNITY_END();
}
