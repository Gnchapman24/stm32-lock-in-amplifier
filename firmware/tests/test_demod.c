/*
 * test_demod.c - demod.c stage behaviour: argument checks, block-size
 * independence and the sync-filter state machine edge cases (Q31-RULES
 * sections 4-7). Bit-exactness against the model is test_pipeline.c.
 */
#include "test.h"
#include "demod.h"
#include "q31.h"

static void check_boxcar(void)
{
    boxcar_t b;
    CHECK(!boxcar_init(&b, 0));
    CHECK(!boxcar_init(&b, 3));
    CHECK(!boxcar_init(&b, 128));
    for (uint32_t m = 1; m <= 64u; m <<= 1) {
        CHECK(boxcar_init(&b, m));
    }

    /* M = 4: windows {1,2,3,4} -> 10/4 = 2.5 -> 3; {-1,-2,-3,-4} -> -2.5 -> -2. */
    const int32_t in[8] = {1, 2, 3, 4, -1, -2, -3, -4};
    int32_t out[9];
    CHECK(boxcar_init(&b, 4));
    CHECK(boxcar_process(&b, in, 3, out) == 0u);   /* partial window carried */
    CHECK(boxcar_process(&b, in + 3, 5, out) == 2u);
    CHECK_EQ_I32(out[0], 3);
    CHECK_EQ_I32(out[1], -2);

    /* M = 1 is the identity. */
    CHECK(boxcar_init(&b, 1));
    CHECK(boxcar_process(&b, in, 8, out) == 8u);
    for (int k = 0; k < 8; k++) {
        CHECK_EQ_I32(out[k], in[k]);
    }

    /* M = 64 of -0.5 stays -0.5 (largest magnitude sum). */
    int32_t neg[64];
    for (int k = 0; k < 64; k++) {
        neg[k] = -(1 << 30);
    }
    CHECK(boxcar_init(&b, 64));
    CHECK(boxcar_process(&b, neg, 64, out) == 1u);
    CHECK_EQ_I32(out[0], -(1 << 30));
}

static void check_sync(void)
{
    /* phase0 = 0: sample 0 is not a wrap (no previous phase), the first wrap
     * arms the filter, the second emits. */
    const uint32_t ph[10] = {0, 0x60000000u, 0xC0000000u, 0x20000000u, 0x80000000u,
                             0xE0000000u, 0x40000000u, 0xA0000000u, 0x00000000u, 0x60000000u};
    const int32_t x[10] = {100, 100, 100, 1, 2, 4, 7, 8, 9, 9};
    int32_t out[10];
    sync_t s;

    sync_init(&s);
    size_t n = sync_process(&s, x, ph, 10, out);
    /* periods start at 3 and 6, 8: [1,2,4] -> 7/3 = 2.33 -> 2; [7,8] -> 7.5 -> 8 */
    CHECK(n == 2u);
    CHECK_EQ_I32(out[0], 2);
    CHECK_EQ_I32(out[1], 8);

    /* Same data one sample at a time. */
    sync_init(&s);
    size_t got = 0;
    for (size_t k = 0; k < 10; k++) {
        got += sync_process(&s, x + k, ph + k, 1, out + got);
    }
    CHECK(got == 2u);
    CHECK_EQ_I32(out[0], 2);
    CHECK_EQ_I32(out[1], 8);

    /* Negative half rounds away from zero: [-7, -8] -> -7.5 -> -8. */
    const int32_t xn[10] = {0, 0, 0, 0, 0, 0, -7, -8, 0, 0};
    sync_init(&s);
    n = sync_process(&s, xn, ph, 10, out);
    CHECK(n == 2u);
    CHECK_EQ_I32(out[1], -8);
}

static void check_iir(void)
{
    iir_t f;
    CHECK(!iir_init(&f, 1000, 0));
    CHECK(!iir_init(&f, 1000, 5));
    CHECK(!iir_init(&f, 0, 1));
    CHECK(iir_init(&f, Q31_MAX, 4));

    /* No dead band: with alpha = 2^-20 the output reaches a constant input
     * to within 0.5 LSB, where a 32-bit state stalls 1 ADC LSB short (E5). */
    CHECK(iir_init(&f, 1 << 11, 1));
    const int32_t target = 1 << 19;   /* 1 ADC LSB */
    int32_t y = 0;
    for (int k = 0; k < 40 * (1 << 20); k += 1) {
        iir_process(&f, &target, 1, &y);
        if (y == target) {
            break;
        }
    }
    CHECK_EQ_I32(y, target);

    /* Block-size independence: 4 poles, in-place, 64 vs 7-sample blocks. */
    int32_t a[256], b2[256];
    for (int k = 0; k < 256; k++) {
        a[k] = b2[k] = (int32_t)((k * 7919) % 2001 - 1000) * (1 << 19);
    }
    iir_t f1, f2;
    CHECK(iir_init(&f1, 84204038, 4));
    CHECK(iir_init(&f2, 84204038, 4));
    for (int k = 0; k < 256; k += 64) {
        iir_process(&f1, a + k, 64, a + k);
    }
    for (int k = 0; k < 256; k += 7) {
        size_t len = (256 - k) < 7 ? (size_t)(256 - k) : 7u;
        iir_process(&f2, b2 + k, len, b2 + k);
    }
    int mism = 0;
    for (int k = 0; k < 256; k++) {
        mism += a[k] != b2[k];
    }
    CHECK(mism == 0);
}

static void check_mix(void)
{
    const int32_t x[3] = {-(1 << 30), (1 << 30) - (1 << 19), 0};
    const int32_t s[3] = {Q31_MIN, Q31_MIN, Q31_MAX};
    const int32_t c[3] = {Q31_MAX, Q31_MAX, Q31_MIN};
    int32_t i[3], q[3];
    demod_mix(x, s, c, i, q, 3);
    CHECK_EQ_I32(i[0], 1 << 30);             /* (-0.5)(-1) = +0.5 */
    CHECK_EQ_I32(q[0], q31_mul(x[0], Q31_MAX));
    CHECK_EQ_I32(i[1], -((1 << 30) - (1 << 19)));
    CHECK_EQ_I32(i[2], 0);
    CHECK_EQ_I32(q[2], 0);
}

int main(void)
{
    check_mix();
    check_boxcar();
    check_sync();
    check_iir();
    return TEST_SUMMARY();
}
