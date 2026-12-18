#include "base/nt_fixed.h"
#include "unity.h"

void setUp(void) {}

void tearDown(void) {}

void test_mul_div_large_intermediates_and_overflow(void)
{
    int32_t out = 0;
    TEST_ASSERT_TRUE(nt_mul_div_i32(1000000, 1000000, 500000, &out));
    TEST_ASSERT_EQUAL_INT32(2000000, out);

    TEST_ASSERT_TRUE(nt_mul_div_i32(-1000000, 1000000, 500000, &out));
    TEST_ASSERT_EQUAL_INT32(-2000000, out);

    /* Divide by zero returns false. */
    TEST_ASSERT_FALSE(nt_mul_div_i32(10, 20, 0, &out));

    /* Result exceeds INT32_MAX returns false. */
    TEST_ASSERT_FALSE(nt_mul_div_i32(INT32_MAX, 2, 1, &out));

    /* 64-bit product exceeding 2^63 still fits when divided back down. */
    int64_t out64 = 0;
    TEST_ASSERT_TRUE(nt_mul_div_i64(INT64_MAX / 2, 4, 2, &out64));
    TEST_ASSERT_EQUAL_INT64((INT64_MAX / 2) * 2, out64);
}

void test_fixed_point_conversions_and_rounding(void)
{
    TEST_ASSERT_EQUAL_INT32(640, nt_f26d6_from_px(10));
    TEST_ASSERT_EQUAL_INT32(10, nt_f26d6_round_px(640));
    TEST_ASSERT_EQUAL_INT32(10, nt_f26d6_round_px(640 + 31));
    TEST_ASSERT_EQUAL_INT32(11, nt_f26d6_round_px(640 + 32));
    TEST_ASSERT_EQUAL_INT32(-11, nt_f26d6_round_px(-(640 + 32)));

    TEST_ASSERT_EQUAL_INT32(10, nt_f26d6_floor_px(640 + 63));
    TEST_ASSERT_EQUAL_INT32(11, nt_f26d6_ceil_px(640 + 1));
    TEST_ASSERT_EQUAL_INT32(-11, nt_f26d6_floor_px(-(640 + 1)));
    TEST_ASSERT_EQUAL_INT32(-10, nt_f26d6_ceil_px(-(640 + 1)));

    nt_f16d16 a = nt_f16d16_from_px(3) / 2; /* 1.5 */
    nt_f16d16 b = nt_f16d16_from_px(4);
    TEST_ASSERT_EQUAL_INT32(nt_f16d16_from_px(6), nt_f16d16_mul_sat(a, b));
    TEST_ASSERT_EQUAL_INT32(nt_f16d16_from_px(1) / 2,
                            nt_f16d16_div_sat(nt_f16d16_from_px(1), 2 * NT_F16D16_ONE));

    TEST_ASSERT_EQUAL_INT32(NT_F16D16_ONE, nt_f2d14_to_f16d16(NT_F2D14_ONE));
    TEST_ASSERT_EQUAL_INT32(NT_F26D6_ONE, nt_f16d16_to_f26d6(NT_F16D16_ONE));
    TEST_ASSERT_EQUAL_INT32(NT_F16D16_ONE, nt_f26d6_to_f16d16(NT_F26D6_ONE));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_mul_div_large_intermediates_and_overflow);
    RUN_TEST(test_fixed_point_conversions_and_rounding);
    return UNITY_END();
}
