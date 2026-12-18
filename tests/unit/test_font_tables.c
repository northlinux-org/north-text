#include "nt_font.h"
#include "unity.h"

#include <string.h>

static nt_font_face *face;

void setUp(void)
{
    nt_font *font;
    TEST_ASSERT_EQUAL_INT(NT_OK, nt_font_from_file(NULL, "synth_ttf.ttf", &font, NULL));
    TEST_ASSERT_EQUAL_INT(NT_OK, nt_font_face_create(font, 0, &face, NULL));
    nt_font_release(font);
}

void tearDown(void)
{
    nt_font_face_release(face);
    face = NULL;
}

static void test_name_and_custom_post_glyph(void)
{
    char data[32] = {0};
    size_t length;
    TEST_ASSERT_EQUAL_size_t(1, nt_font_face_name_count(face));
    TEST_ASSERT_EQUAL_INT(NT_OK,
                          nt_font_face_name_utf8(face, 1, "en-US", data, sizeof(data), &length));
    TEST_ASSERT_EQUAL_size_t(strlen("North Fixture"), length);
    TEST_ASSERT_EQUAL_STRING("North Fixture", data);
    TEST_ASSERT_EQUAL_INT(NT_OK, nt_font_face_glyph_name(face, 1, data, sizeof(data), &length));
    TEST_ASSERT_EQUAL_STRING("north", data);
    TEST_ASSERT_EQUAL_size_t(5, length);
}

static void test_coverage_reports_mapped_scalars(void)
{
    nt_codepoint_range range;
    size_t count;
    TEST_ASSERT_EQUAL_INT(NT_OK, nt_font_face_codepoint_ranges(face, &range, 1, &count));
    TEST_ASSERT_EQUAL_size_t(1, count);
    TEST_ASSERT_EQUAL_UINT32('A', range.first);
    TEST_ASSERT_EQUAL_UINT32('A', range.last);
}

static void test_cmap_formats_and_selectors(void)
{
    const struct {
        const char *path;
        uint32_t cp;
    } samples[] = {{"synth_cmap0.ttf", 0x00E9},   {"synth_cmap2.ttf", 0x8140},
                   {"synth_cmap4.ttf", 'A'},      {"synth_cmap6.ttf", 'A'},
                   {"synth_cmap10.ttf", 0x10000}, {"synth_cmap13.ttf", 0x10000}};
    for (size_t i = 0; i < sizeof(samples) / sizeof(samples[0]); ++i) {
        nt_font *font;
        nt_font_face *legacy;
        TEST_ASSERT_EQUAL_INT(NT_OK, nt_font_from_file(NULL, samples[i].path, &font, NULL));
        TEST_ASSERT_EQUAL_INT(NT_OK, nt_font_face_create(font, 0, &legacy, NULL));
        nt_font_release(font);
        TEST_ASSERT_EQUAL_UINT32(1, nt_font_face_map_codepoint(legacy, samples[i].cp));
        TEST_ASSERT_EQUAL_UINT32(0, nt_font_face_map_codepoint(legacy, '@'));
        nt_font_face_release(legacy);
    }
    TEST_ASSERT_EQUAL_UINT32(1, nt_font_face_map_variation(face, 'A', 0xFE0F));
    TEST_ASSERT_EQUAL_UINT32(1, nt_font_face_map_variation(face, 'B', 0xFE0F));
    TEST_ASSERT_EQUAL_UINT32(0, nt_font_face_map_variation(face, 'A', 0xFE0E));
}

static void test_macintosh_name_encodings(void)
{
    const uint8_t japanese[] = {0x82, 0xA0};
    const uint8_t cyrillic[] = {0x80};
    const struct {
        uint16_t encoding;
        uint16_t language;
        nt_font_table_view bytes;
        const char *expected;
    } samples[] = {
        {1, 11, {japanese, sizeof(japanese)}, "\xE3\x81\x82"},
        {7, 32, {cyrillic, sizeof(cyrillic)}, "\xD0\x90"},
    };
    for (size_t i = 0; i < sizeof(samples) / sizeof(samples[0]); ++i) {
        nt_font_name_record record = {1, samples[i].encoding, samples[i].language, 1,
                                      samples[i].bytes};
        char text[16];
        size_t len;
        TEST_ASSERT_EQUAL_INT(NT_OK, nt_font_name_record_utf8(&record, text, sizeof(text), &len));
        TEST_ASSERT_EQUAL_STRING(samples[i].expected, text);
        TEST_ASSERT_EQUAL_size_t(strlen(samples[i].expected), len);
    }
}

static void test_stat_baseline_and_layout_inspection(void)
{
    TEST_ASSERT_EQUAL_size_t(1, nt_font_face_stat_axis_count(face));
    TEST_ASSERT_EQUAL_size_t(1, nt_font_face_stat_value_count(face));
    nt_font_stat_axis axis;
    TEST_ASSERT_EQUAL_INT(NT_OK, nt_font_face_stat_axis_at(face, 0, &axis));
    TEST_ASSERT_EQUAL_HEX32(NT_TAG('w', 'g', 'h', 't'), axis.tag);
    nt_font_stat_value value;
    nt_font_stat_coord coord;
    size_t count;
    TEST_ASSERT_EQUAL_INT(NT_OK, nt_font_face_stat_value_at(face, 0, &value, &coord, 1, &count));
    TEST_ASSERT_EQUAL_size_t(1, count);
    TEST_ASSERT_EQUAL_INT32(400 * 65536, coord.value_16d16);
    int32_t baseline;
    TEST_ASSERT_EQUAL_INT(NT_OK, nt_font_face_baseline(face, false, NT_TAG('l', 'a', 't', 'n'),
                                                       NT_TAG('r', 'o', 'm', 'n'), &baseline));
    TEST_ASSERT_EQUAL_INT32(-8, baseline);
    uint32_t tag;
    uint32_t gsub = NT_TAG('G', 'S', 'U', 'B');
    uint32_t latn = NT_TAG('l', 'a', 't', 'n');
    TEST_ASSERT_EQUAL_INT(NT_OK, nt_font_face_ot_scripts(face, gsub, &tag, 1, &count));
    TEST_ASSERT_EQUAL_HEX32(latn, tag);
    TEST_ASSERT_EQUAL_INT(NT_OK, nt_font_face_ot_languages(face, gsub, latn, &tag, 1, &count));
    TEST_ASSERT_EQUAL_HEX32(NT_TAG('E', 'N', 'G', ' '), tag);
    TEST_ASSERT_EQUAL_INT(NT_OK, nt_font_face_ot_features(face, gsub, latn, 0, &tag, 1, &count));
    TEST_ASSERT_EQUAL_HEX32(NT_TAG('l', 'i', 'g', 'a'), tag);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_name_and_custom_post_glyph);
    RUN_TEST(test_coverage_reports_mapped_scalars);
    RUN_TEST(test_cmap_formats_and_selectors);
    RUN_TEST(test_macintosh_name_encodings);
    RUN_TEST(test_stat_baseline_and_layout_inspection);
    return UNITY_END();
}
