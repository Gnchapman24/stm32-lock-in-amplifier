/*
 * test_q31.c - Q31 primitives follow sim/Q31-RULES.md (D5-D7) at the edges.
 * The full-length bit-exact comparison against the model is test_pipeline.c.
 */
#include "test.h"
#include "q31.h"

static void check_mul(void)
{
    /* (-1)*(-1) = +1 saturates; the only overflow (Q31-RULES section 1). */
    CHECK_EQ_I32(q31_mul(Q31_MIN, Q31_MIN), Q31_MAX);
    CHECK_EQ_I32(q31_mul(Q31_MIN, Q31_MAX), -Q31_MAX);
    CHECK_EQ_I32(q31_mul(Q31_MAX, Q31_MAX), Q31_MAX - 1);
    CHECK_EQ_I32(q31_mul(0, Q31_MIN), 0);
    /* 0.5 * 0.5 = 0.25 exactly */
    CHECK_EQ_I32(q31_mul(1 << 30, 1 << 30), 1 << 29);
    /* Halves round up: 1 * 2^30 / 2^31 = +0.5 -> 1, -0.5 -> 0. */
    CHECK_EQ_I32(q31_mul(1, 1 << 30), 1);
    CHECK_EQ_I32(q31_mul(-1, 1 << 30), 0);
    CHECK_EQ_I32(q31_mul(3, 1 << 30), 2);     /* 1.5 -> 2 */
    CHECK_EQ_I32(q31_mul(-3, 1 << 30), -1);   /* -1.5 -> -1 */
    CHECK_EQ_I32(q31_mul(1, (1 << 30) - 1), 0);
    CHECK_EQ_I32(q31_mul(-1, (1 << 30) + 1), -1);
    /* Multiplying by -1 negates (Q31_MIN is exactly -1.0). */
    CHECK_EQ_I32(q31_mul(12345, Q31_MIN), -12345);
}

static void check_adc(void)
{
    CHECK_EQ_I32(q31_adc_from_code(2048), 0);
    CHECK_EQ_I32(q31_adc_from_code(0), -(1 << 30));
    CHECK_EQ_I32(q31_adc_from_code(4095), (1 << 30) - (1 << 19));
    CHECK_EQ_I32(q31_adc_from_code(2047), -(1 << 19));
}

static void check_shr_round(void)
{
    CHECK_EQ_I64(q31_shr_round(5, 0), 5);
    CHECK_EQ_I64(q31_shr_round(-5, 0), -5);
    CHECK_EQ_I64(q31_shr_round(3, 1), 2);     /* 1.5 -> 2 */
    CHECK_EQ_I64(q31_shr_round(-3, 1), -1);   /* -1.5 -> -1 (half up) */
    CHECK_EQ_I64(q31_shr_round(-5, 2), -1);   /* -1.25 -> -1 */
    CHECK_EQ_I64(q31_shr_round(-6, 2), -1);   /* -1.5 -> -1 */
    CHECK_EQ_I64(q31_shr_round(-7, 2), -2);   /* -1.75 -> -2 */
    /* 64 * (-2^30) / 64 */
    CHECK_EQ_I64(q31_shr_round(-(INT64_C(1) << 36), 6), -(INT64_C(1) << 30));
}

static void check_div_round(void)
{
    CHECK_EQ_I64(q31_div_round(7, 2), 4);     /* 3.5 -> 4 */
    CHECK_EQ_I64(q31_div_round(-7, 2), -4);   /* -3.5 -> -4 (away from zero) */
    CHECK_EQ_I64(q31_div_round(5, 3), 2);
    CHECK_EQ_I64(q31_div_round(-5, 3), -2);
    CHECK_EQ_I64(q31_div_round(4, 3), 1);
    CHECK_EQ_I64(q31_div_round(-4, 3), -1);
    CHECK_EQ_I64(q31_div_round(0, 97), 0);
    CHECK_EQ_I64(q31_div_round(-(INT64_C(1) << 30) * 100, 100), -(INT64_C(1) << 30));
    CHECK_EQ_I64(q31_div_round(1, 0), 0);
}

int main(void)
{
    check_mul();
    check_adc();
    check_shr_round();
    check_div_round();
    return TEST_SUMMARY();
}
