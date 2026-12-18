#include "nt_unicode.h"
#include "unity.h"

void setUp(void) {}
void tearDown(void) {}

static void test_properties_and_defaults(void)
{
    nt_ucd_props latin = nt_unicode_props('A');
    TEST_ASSERT_EQUAL_INT(NT_GC_LU, latin.general_category);
    TEST_ASSERT_EQUAL_INT(NT_SCRIPT_LATN, latin.script);
    TEST_ASSERT_EQUAL_INT(NT_BIDI_L, latin.bidi_class);
    TEST_ASSERT_EQUAL_INT(NT_SCRIPT_ZZZZ, nt_unicode_props(0x110000).script);
    TEST_ASSERT_EQUAL_INT(NT_BIDI_L, nt_unicode_props(0x110000).bidi_class);
    TEST_ASSERT_EQUAL_INT(NT_BIDI_R, nt_unicode_props(0x0590).bidi_class);
    TEST_ASSERT_EQUAL_UINT(230, nt_unicode_props(0x0300).canonical_combining_class);
    TEST_ASSERT_BITS_HIGH(NT_UCD_EXTENDED_PICTOGRAPHIC, nt_unicode_props(0x1F642).flags);
}

static void test_side_tables(void)
{
    TEST_ASSERT_EQUAL_HEX32(')', nt_unicode_bidi_mirror('('));
    TEST_ASSERT_EQUAL_HEX32('A', nt_unicode_bidi_mirror('A'));
    nt_bidi_bracket bracket = nt_unicode_bidi_bracket('(');
    TEST_ASSERT_EQUAL_INT(NT_BRACKET_OPEN, bracket.type);
    TEST_ASSERT_EQUAL_HEX32(')', bracket.paired);
    const nt_script *scripts;
    TEST_ASSERT_EQUAL_UINT(2, nt_unicode_script_extensions(0x30FC, &scripts));
    TEST_ASSERT_EQUAL_INT(NT_SCRIPT_HIRA, scripts[0]);
    TEST_ASSERT_EQUAL_INT(NT_SCRIPT_KANA, scripts[1]);
    uint32_t folding[3];
    TEST_ASSERT_EQUAL_UINT(2, nt_unicode_case_fold(0x00DF, folding));
    TEST_ASSERT_EQUAL_HEX32('s', folding[0]);
    TEST_ASSERT_EQUAL_HEX32('s', folding[1]);
}

static void test_indic_properties_and_composition_exclusions(void)
{
    nt_indic_props indic = nt_unicode_indic_props(0x094D);
    TEST_ASSERT_EQUAL_INT(NT_INSC_VIRAMA, indic.syllabic_category);
    TEST_ASSERT_EQUAL_INT(NT_INPC_BOTTOM, indic.positional_category);
    TEST_ASSERT_BITS_HIGH(NT_UCD_COMPOSITION_EXCLUSION, nt_unicode_props(0x0958).flags);
    TEST_ASSERT_BITS_LOW(NT_UCD_COMPOSITION_EXCLUSION, nt_unicode_props(0x0340).flags);
    TEST_ASSERT_BITS_HIGH(NT_UCD_FULL_COMPOSITION_EXCLUSION, nt_unicode_props(0x0340).flags);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_properties_and_defaults);
    RUN_TEST(test_side_tables);
    RUN_TEST(test_indic_properties_and_composition_exclusions);
    return UNITY_END();
}
