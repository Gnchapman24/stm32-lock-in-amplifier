/*
 * q31.h - Q31 fixed-point primitives (D5-D7), the C side of sim/lockin/q31.py.
 *
 * A Q31 value is an int32_t read as value / 2^31, range [-1, 1). Every rule
 * here is specified in sim/Q31-RULES.md and checked bit-exactly against the
 * model's vectors by tests/test_q31.c and tests/test_pipeline.c (D13).
 *
 * Header-only: each function is a handful of instructions and is called per
 * sample in the DMA ISR (Phase 2.2).
 *
 * Arithmetic right shift of a negative int64_t is implementation-defined in
 * C; GCC (host and arm-none-eabi) defines it as an arithmetic shift (floor),
 * which is what Q31-RULES section 1 relies on for round-half-up.
 */
#ifndef Q31_H
#define Q31_H

#include <stdint.h>

#define Q31_MAX INT32_MAX
#define Q31_MIN INT32_MIN

/* Saturate an int64_t to the int32_t range. */
static inline int32_t q31_sat64(int64_t v)
{
    if (v > (int64_t)Q31_MAX) {
        return Q31_MAX;
    }
    if (v < (int64_t)Q31_MIN) {
        return Q31_MIN;
    }
    return (int32_t)v;
}

/*
 * Q31 x Q31 -> Q31, round half up, saturating (Q31-RULES section 1, D6):
 *     SSAT32(((int64_t)a * b + 2^30) >> 31)
 * The product is SMULL; the only overflow is (-1)*(-1) -> +1, which
 * saturates to Q31_MAX. The SSAT instruction only takes a 32-bit operand, so
 * saturating the 64-bit shifted product is written as a portable compare on
 * every build (the 33-bit result has no single-instruction saturation).
 */
static inline int32_t q31_mul(int32_t a, int32_t b)
{
    int64_t p = (int64_t)a * (int64_t)b + (INT64_C(1) << 30);
    return q31_sat64(p >> 31);
}

/* 12-bit unsigned ADC code -> Q31 in [-0.5, 0.5): (code - 2048) << 19 (D7).
 * Written as a multiply so a negative operand is never left-shifted (UB). */
static inline int32_t q31_adc_from_code(uint16_t code)
{
    return ((int32_t)code - 2048) * (INT32_C(1) << 19);
}

/* Arithmetic shift right by sh (0..62) with round half up; sh == 0 is the
 * identity (Q31-RULES section 4). */
static inline int64_t q31_shr_round(int64_t x, unsigned sh)
{
    if (sh == 0u) {
        return x;
    }
    return (x + (INT64_C(1) << (sh - 1u))) >> sh;
}

/* num / den rounded to nearest, halves away from zero, den > 0
 * (Q31-RULES section 7). C '/' truncates, so only non-negative values are
 * divided. Returns 0 for den == 0 (never happens in the sync filter). */
static inline int64_t q31_div_round(int64_t num, uint32_t den)
{
    if (den == 0u) {
        return 0;
    }
    int64_t d = (int64_t)den;
    if (num >= 0) {
        return (num + d / 2) / d;
    }
    return -((-num + d / 2) / d);
}

#endif /* Q31_H */
