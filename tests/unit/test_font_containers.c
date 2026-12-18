#include "nt_font.h"
#include "unity.h"

#include <stdio.h>

void setUp(void) {}
void tearDown(void) {}

static size_t read_fixture(const char *path, uint8_t *out, size_t cap)
{
#ifdef _WIN32
    FILE *file = NULL;
    TEST_ASSERT_EQUAL_INT(0, fopen_s(&file, path, "rb"));
#else
    FILE *file = fopen(path, "rb");
#endif
    TEST_ASSERT_NOT_NULL(file);
    size_t size = fread(out, 1, cap, file);
    TEST_ASSERT_EQUAL_INT(0, fclose(file));
    TEST_ASSERT_TRUE(size < cap);
    return size;
}

static void release_bytes(void *user, const void *data, size_t length)
{
    (void)data;
    *(size_t *)user = length;
}

static void test_external_collection_survives_parent_release(void)
{
    uint8_t data[2048];
    size_t size = read_fixture("synth_ttc.ttc", data, sizeof(data));
    size_t released = 0;
    nt_font *font;
    TEST_ASSERT_EQUAL_INT(NT_OK, nt_font_from_memory_external(NULL, data, size, release_bytes,
                                                              &released, &font, NULL));
    TEST_ASSERT_EQUAL_INT(NT_FONT_FORMAT_TTC, nt_font_format_get(font));
    TEST_ASSERT_EQUAL_UINT32(2, nt_font_face_count(font));
    nt_font_face *face;
    TEST_ASSERT_EQUAL_INT(NT_OK, nt_font_face_create(font, 1, &face, NULL));
    nt_font_release(font);
    TEST_ASSERT_EQUAL_size_t(0, released);
    nt_font_table_view view;
    TEST_ASSERT_EQUAL_INT(NT_OK, nt_font_face_find_table(face, NT_TAG('h', 'e', 'a', 'd'), &view));
    TEST_ASSERT_TRUE(view.data >= data && view.data < data + size);
    TEST_ASSERT_EQUAL_UINT32(1, nt_font_face_map_codepoint(face, 'A'));
    nt_font_face_release(face);
    TEST_ASSERT_EQUAL_size_t(size, released);
}

static void test_copied_raw_font_and_metrics(void)
{
    uint8_t data[2048];
    size_t size = read_fixture("synth_ttf.ttf", data, sizeof(data));
    nt_font *font;
    TEST_ASSERT_EQUAL_INT(NT_OK, nt_font_from_memory(NULL, data, size, &font, NULL));
    for (size_t i = 0; i < size; ++i) {
        data[i] = 0;
    }
    nt_font_face *face;
    TEST_ASSERT_EQUAL_INT(NT_OK, nt_font_face_create(font, 0, &face, NULL));
    nt_font_face_metrics metrics;
    TEST_ASSERT_EQUAL_INT(NT_OK, nt_font_face_info(face, &metrics));
    TEST_ASSERT_EQUAL_UINT32(2, metrics.glyph_count);
    TEST_ASSERT_EQUAL_UINT16(1000, metrics.units_per_em);
    TEST_ASSERT_EQUAL_INT(800, metrics.ascent);
    TEST_ASSERT_EQUAL_UINT32(1, nt_font_face_map_codepoint(face, 'A'));
    TEST_ASSERT_EQUAL_UINT32(0, nt_font_face_map_codepoint(face, 'B'));
    nt_font_face_release(face);
    nt_font_release(font);
}

static void test_otc_has_cff_faces(void)
{
    nt_font *font;
    TEST_ASSERT_EQUAL_INT(NT_OK, nt_font_from_file(NULL, "synth_cff.otc", &font, NULL));
    TEST_ASSERT_EQUAL_INT(NT_FONT_FORMAT_OTC, nt_font_format_get(font));
    TEST_ASSERT_EQUAL_UINT32(2, nt_font_face_count(font));
    nt_font_face *face;
    TEST_ASSERT_EQUAL_INT(NT_OK, nt_font_face_create(font, 1, &face, NULL));
    nt_font_release(font);
    nt_font_face_metrics metrics;
    TEST_ASSERT_EQUAL_INT(NT_OK, nt_font_face_info(face, &metrics));
    TEST_ASSERT_EQUAL_INT(NT_OUTLINE_CFF, metrics.outline_kind);
    nt_font_face_release(face);
}

static void test_truncated_directory_reports_an_error(void)
{
    uint8_t data[2048];
    read_fixture("synth_ttf.ttf", data, sizeof(data));
    nt_font *font;
    nt_error error;
    TEST_ASSERT_EQUAL_INT(NT_ERR_INVALID_FONT, nt_font_from_memory(NULL, data, 23, &font, &error));
    TEST_ASSERT_NULL(font);
    TEST_ASSERT_EQUAL_INT(NT_ERR_INVALID_FONT, error.status);
}

static void test_woff_reconstructs_raw_tables_and_releases_input(void)
{
    uint8_t data[2048];
    size_t size = read_fixture("synth_ttf.woff", data, sizeof(data));
    size_t released = 0;
    nt_font *font;
    TEST_ASSERT_EQUAL_INT(NT_OK, nt_font_from_memory_external(NULL, data, size, release_bytes,
                                                              &released, &font, NULL));
    TEST_ASSERT_EQUAL_INT(NT_FONT_FORMAT_WOFF1, nt_font_format_get(font));
    TEST_ASSERT_EQUAL_size_t(size, released);
    nt_font *raw;
    TEST_ASSERT_EQUAL_INT(NT_OK, nt_font_from_file(NULL, "synth_ttf.ttf", &raw, NULL));
    nt_font_face *decoded;
    nt_font_face *expected;
    TEST_ASSERT_EQUAL_INT(NT_OK, nt_font_face_create(font, 0, &decoded, NULL));
    TEST_ASSERT_EQUAL_INT(NT_OK, nt_font_face_create(raw, 0, &expected, NULL));
    size_t count = nt_font_face_table_count(expected);
    TEST_ASSERT_EQUAL_size_t(count, nt_font_face_table_count(decoded));
    for (size_t i = 0; i < count; ++i) {
        nt_font_table_info entry;
        nt_font_table_view want;
        nt_font_table_view actual;
        TEST_ASSERT_EQUAL_INT(NT_OK, nt_font_face_table_at(expected, i, &entry));
        TEST_ASSERT_EQUAL_INT(NT_OK, nt_font_face_find_table(expected, entry.tag, &want));
        TEST_ASSERT_EQUAL_INT(NT_OK, nt_font_face_find_table(decoded, entry.tag, &actual));
        TEST_ASSERT_EQUAL_size_t(want.size, actual.size);
        TEST_ASSERT_EQUAL_MEMORY(want.data, actual.data, want.size);
    }
    nt_font_face_release(decoded);
    nt_font_face_release(expected);
    nt_font_release(font);
    nt_font_release(raw);
}

static void test_woff2_reconstructs_transformed_tables_and_shared_collection(void)
{
    const char *sources[] = {"synth_ttf.woff2", "synth_ttc.woff2", "synth_cff.woff2"};
    const uint32_t counts[] = {1, 2, 1};
    for (size_t i = 0; i < 3; ++i) {
        nt_font *font;
        TEST_ASSERT_EQUAL_INT(NT_OK, nt_font_from_file(NULL, sources[i], &font, NULL));
        TEST_ASSERT_EQUAL_INT(NT_FONT_FORMAT_WOFF2, nt_font_format_get(font));
        TEST_ASSERT_EQUAL_UINT32(counts[i], nt_font_face_count(font));
        nt_font_face *face;
        TEST_ASSERT_EQUAL_INT(NT_OK, nt_font_face_create(font, counts[i] - 1, &face, NULL));
        TEST_ASSERT_EQUAL_UINT32(1, nt_font_face_map_codepoint(face, 'A'));
        if (i < 2) {
            nt_font_table_view hmtx;
            const uint8_t expected[] = {1, 244, 0, 0, 2, 88, 0, 0};
            TEST_ASSERT_EQUAL_INT(NT_OK,
                                  nt_font_face_find_table(face, NT_TAG('h', 'm', 't', 'x'), &hmtx));
            TEST_ASSERT_EQUAL_size_t(sizeof(expected), hmtx.size);
            TEST_ASSERT_EQUAL_MEMORY(expected, hmtx.data, hmtx.size);
        }
        nt_font_face_release(face);
        nt_font_release(font);
    }
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_external_collection_survives_parent_release);
    RUN_TEST(test_copied_raw_font_and_metrics);
    RUN_TEST(test_otc_has_cff_faces);
    RUN_TEST(test_truncated_directory_reports_an_error);
    RUN_TEST(test_woff_reconstructs_raw_tables_and_releases_input);
    RUN_TEST(test_woff2_reconstructs_transformed_tables_and_shared_collection);
    return UNITY_END();
}
