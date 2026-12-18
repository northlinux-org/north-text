#ifndef NT_BASE_NT_FIXED_H
#define NT_BASE_NT_FIXED_H

#include <stdbool.h>
#include <stdint.h>

/* Fixed-point types for deterministic layout and rasterization. */
typedef int32_t nt_f26d6;  /* 26.6 signed (1/64 px) */
typedef int32_t nt_f16d16; /* 16.16 signed */
typedef int16_t nt_f2d14;  /* 2.14 signed (OpenType F2Dot14) */
typedef int32_t nt_f24d8;  /* 24.8 signed (sub-pixel raster edges) */

#define NT_F26D6_ONE ((nt_f26d6)64)
#define NT_F16D16_ONE ((nt_f16d16)65536)
#define NT_F2D14_ONE ((nt_f2d14)16384)
#define NT_F24D8_ONE ((nt_f24d8)256)

typedef struct NtMatrixFixed {
    nt_f16d16 xx;
    nt_f16d16 xy;
    nt_f16d16 yx;
    nt_f16d16 yy;
    nt_f16d16 tx;
    nt_f16d16 ty;
} NtMatrixFixed;

static inline NtMatrixFixed nt_matrix_fixed_identity(void)
{
    return (NtMatrixFixed){NT_F16D16_ONE, 0, 0, NT_F16D16_ONE, 0, 0};
}

static inline int32_t nt_clamp_i64_to_i32(int64_t v)
{
    if (v > (int64_t)INT32_MAX) {
        return INT32_MAX;
    }
    if (v < (int64_t)INT32_MIN) {
        return INT32_MIN;
    }
    return (int32_t)v;
}

static inline bool nt_mul_div_i64(int64_t a, int64_t b, int64_t c, int64_t *out)
{
    if (c == 0 || !out) {
        return false;
    }

    int sign = 1;
    uint64_t ua = 0;
    uint64_t ub = 0;
    uint64_t uc = 0;

    if (a < 0) {
        sign = -sign;
        ua = (uint64_t)(-(a + 1)) + 1u;
    } else {
        ua = (uint64_t)a;
    }
    if (b < 0) {
        sign = -sign;
        ub = (uint64_t)(-(b + 1)) + 1u;
    } else {
        ub = (uint64_t)b;
    }
    if (c < 0) {
        sign = -sign;
        uc = (uint64_t)(-(c + 1)) + 1u;
    } else {
        uc = (uint64_t)c;
    }

    /* 128-bit product via two 64-bit halves: ua = a_hi*2^32 + a_lo, etc. */
    uint64_t a_lo = ua & 0xFFFFFFFFu;
    uint64_t a_hi = ua >> 32;
    uint64_t b_lo = ub & 0xFFFFFFFFu;
    uint64_t b_hi = ub >> 32;

    uint64_t p0 = a_lo * b_lo;
    uint64_t p1 = a_lo * b_hi;
    uint64_t p2 = a_hi * b_lo;
    uint64_t p3 = a_hi * b_hi;

    uint64_t mid = (p0 >> 32) + (p1 & 0xFFFFFFFFu) + (p2 & 0xFFFFFFFFu);
    uint64_t lo = (p0 & 0xFFFFFFFFu) | (mid << 32);
    uint64_t hi = p3 + (p1 >> 32) + (p2 >> 32) + (mid >> 32);

    /* Add uc / 2 for round-half-away-from-zero. */
    uint64_t half = uc >> 1;
    uint64_t new_lo = lo + half;
    if (new_lo < lo) {
        hi++;
    }
    lo = new_lo;

    if (hi >= uc) {
        return false;
    }

    /* Binary long division of 128-bit (hi:lo) by uc. */
    uint64_t rem = hi;
    uint64_t quot = 0;
    for (int i = 63; i >= 0; --i) {
        int carry = (int)((rem >> 63) & 1u);
        rem = (rem << 1) | ((lo >> i) & 1u);
        if (carry || rem >= uc) {
            rem -= uc;
            quot |= (1ULL << i);
        }
    }

    if (sign > 0) {
        if (quot > (uint64_t)INT64_MAX) {
            return false;
        }
        *out = (int64_t)quot;
    } else {
        uint64_t max_neg = (uint64_t)INT64_MAX + 1u;
        if (quot > max_neg) {
            return false;
        }
        if (quot == max_neg) {
            *out = INT64_MIN;
        } else {
            *out = -(int64_t)quot;
        }
    }
    return true;
}

static inline bool nt_mul_div_i32(int32_t a, int32_t b, int32_t c, int32_t *out)
{
    int64_t q = 0;
    if (!nt_mul_div_i64((int64_t)a, (int64_t)b, (int64_t)c, &q)) {
        return false;
    }
    if (q > (int64_t)INT32_MAX || q < (int64_t)INT32_MIN) {
        return false;
    }
    if (out) {
        *out = (int32_t)q;
    }
    return true;
}

static inline nt_f16d16 nt_f16d16_mul_sat(nt_f16d16 a, nt_f16d16 b)
{
    int64_t q = 0;
    if (!nt_mul_div_i64((int64_t)a, (int64_t)b, (int64_t)NT_F16D16_ONE, &q)) {
        bool neg = (a < 0) != (b < 0);
        return neg ? INT32_MIN : INT32_MAX;
    }
    return nt_clamp_i64_to_i32(q);
}

static inline nt_f16d16 nt_f16d16_div_sat(nt_f16d16 a, nt_f16d16 b)
{
    if (b == 0) {
        return (a < 0) ? INT32_MIN : INT32_MAX;
    }
    int64_t q = 0;
    if (!nt_mul_div_i64((int64_t)a, (int64_t)NT_F16D16_ONE, (int64_t)b, &q)) {
        bool neg = (a < 0) != (b < 0);
        return neg ? INT32_MIN : INT32_MAX;
    }
    return nt_clamp_i64_to_i32(q);
}

static inline nt_f26d6 nt_f26d6_from_px(int32_t px)
{
    int64_t v = (int64_t)px * 64;
    return nt_clamp_i64_to_i32(v);
}

static inline nt_f16d16 nt_f16d16_from_px(int32_t px)
{
    int64_t v = (int64_t)px * 65536;
    return nt_clamp_i64_to_i32(v);
}

static inline nt_f26d6 nt_f16d16_to_f26d6(nt_f16d16 v)
{
    /* Divide by 1024 with round-half-away-from-zero. */
    if (v >= 0) {
        return (nt_f26d6)(((int64_t)v + 512) >> 10);
    }
    return (nt_f26d6)(-((-(int64_t)v + 512) >> 10));
}

static inline nt_f16d16 nt_f26d6_to_f16d16(nt_f26d6 v)
{
    int64_t r = (int64_t)v * 1024;
    return nt_clamp_i64_to_i32(r);
}

static inline int32_t nt_f26d6_round_px(nt_f26d6 v)
{
    if (v >= 0) {
        return (int32_t)(((int64_t)v + 32) >> 6);
    }
    return (int32_t)(-((-(int64_t)v + 32) >> 6));
}

static inline int32_t nt_f26d6_floor_px(nt_f26d6 v)
{
    if (v >= 0) {
        return (int32_t)(v >> 6);
    }
    return (int32_t)(-((-(int64_t)v + 63) >> 6));
}

static inline int32_t nt_f26d6_ceil_px(nt_f26d6 v)
{
    if (v >= 0) {
        return (int32_t)(((int64_t)v + 63) >> 6);
    }
    return (int32_t)(-((-(int64_t)v) >> 6));
}

static inline nt_f16d16 nt_f2d14_to_f16d16(nt_f2d14 v) { return (nt_f16d16)((int32_t)v * 4); }

#endif
