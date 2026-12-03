/*
 * test_dac_buf.c - host tests for Stage B4/C DAC buffer synthesis (D21, D25, D30, D43).
 */
#include "test.h"
#include "vectors.h"
#include "dac_buf.h"
#include "dac_map.h"

#include <math.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static int32_t ideal_sin_cb(int32_t angle_q31)
{
    uint32_t phase = (uint32_t)angle_q31;
    double s = sin((2.0 * M_PI * (double)phase) / 4294967296.0);
    double scaled = floor(s * 2147483648.0 + 0.5);
    if (scaled >= 2147483647.0) { return INT32_MAX; }
    if (scaled <= -2147483648.0) { return INT32_MIN; }
    return (int32_t)scaled;
}

/* 24-iteration q1.23 internal CORDIC matching STM32G4 PRECISION = 6. */
static int32_t sim_cordic_sin_cb(int32_t angle_q31)
{
    int64_t z = angle_q31;
    if (z > (INT64_C(1) << 30)) {
        z = (INT64_C(1) << 31) - z;
    } else if (z < -(INT64_C(1) << 30)) {
        z = -(INT64_C(1) << 31) - z;
    }
    int64_t x = llround((1.0 / 1.6467602581210656) * (double)(1 << 23));
    int64_t y = 0;
    int64_t z23 = z >> 8;
    for (int i = 0; i < 24; i++) {
        int64_t atan_i = llround((atan(ldexp(1.0, -i)) / M_PI) * (double)(1 << 23));
        int64_t dx = y >> i;
        int64_t dy = x >> i;
        if (z23 >= 0) { x -= dx; y += dy; z23 -= atan_i; }
        else          { x += dx; y -= dy; z23 += atan_i; }
    }
    int64_t s = y * INT64_C(256);
    if (s > INT32_MAX) { s = INT32_MAX; }
    if (s < INT32_MIN) { s = INT32_MIN; }
    return (int32_t)s;
}

static void check_against_dac_map_vector(void)
{
    /* sim/vectors/dac_map/config.json: f_ref = 1234.5 Hz, fs = 100000 Hz ->
     * delta = 53021371, phase0 = 1073741824, n_sweep = 4096, amp = 1600. */
    size_t n_dac = 0u;
    int32_t *expected = vec_read("dac_map", "dac", &n_dac);
    CHECK(n_dac == 4096u + 9u);

    /* Fill in 64-sample DMA half-buffers (Stage C ISR pattern) and check
     * bit-for-bit parity across all 4096 sweep samples. */
    nco_t n64;
    nco_init(&n64, 53021371u, 1073741824u);
    uint16_t half[DAC_BLOCK_LEN];
    size_t mismatches_64 = 0u;

    for (size_t base = 0u; base < 4096u; base += DAC_BLOCK_LEN) {
        if (!dac_buf_fill(half, DAC_BLOCK_LEN, &n64, DAC_AMP, ideal_sin_cb)) {
            mismatches_64 += DAC_BLOCK_LEN;
            continue;
        }
        for (size_t j = 0u; j < DAC_BLOCK_LEN; j++) {
            if (half[j] != (uint16_t)expected[base + j]) {
                mismatches_64++;
            }
        }
    }
    CHECK(mismatches_64 == 0u);

    /* Also fill in 128-sample full buffers and confirm identical end phase. */
    nco_t n128;
    nco_init(&n128, 53021371u, 1073741824u);
    uint16_t full[DAC_BUF_LEN];
    size_t mismatches_128 = 0u;
    for (size_t base = 0u; base < 4096u; base += DAC_BUF_LEN) {
        if (!dac_buf_fill(full, DAC_BUF_LEN, &n128, DAC_AMP, ideal_sin_cb)) {
            mismatches_128 += DAC_BUF_LEN;
            continue;
        }
        for (size_t j = 0u; j < DAC_BUF_LEN; j++) {
            if (full[j] != (uint16_t)expected[base + j]) {
                mismatches_128++;
            }
        }
    }
    CHECK(mismatches_128 == 0u);
    CHECK_EQ_U32(n128.phase, n64.phase);

    free(expected);
}

static void check_all_periodic_modes(void)
{
    for (uint32_t k = DAC_B4_K_MIN; k <= DAC_B4_K_MAX; k++) {
        uint32_t delta = 0u;
        CHECK(dac_b4_k_to_delta(k, &delta));
        CHECK_EQ_U32(delta, k << 25);
        CHECK(dac_b4_delta_ok(delta));

        uint16_t preload_ideal[DAC_BUF_LEN];
        uint16_t preload_cordic[DAC_BUF_LEN];
        const uint32_t phase0 = 0x13579BDFu;

        CHECK(dac_b4_preload(preload_ideal,  delta, phase0, DAC_AMP, ideal_sin_cb));
        CHECK(dac_b4_preload(preload_cordic, delta, phase0, DAC_AMP, sim_cordic_sin_cb));

        /* Two consecutive 128-sample fills from a running NCO must produce
         * byte-identical buffers, proving circular DMA wraps with zero glitch. */
        nco_t n;
        nco_init(&n, delta, phase0);
        uint16_t pass1[DAC_BUF_LEN], pass2[DAC_BUF_LEN];
        CHECK(dac_buf_fill(pass1, DAC_BUF_LEN, &n, DAC_AMP, ideal_sin_cb));
        CHECK_EQ_U32(n.phase, phase0);
        CHECK(dac_buf_fill(pass2, DAC_BUF_LEN, &n, DAC_AMP, ideal_sin_cb));
        CHECK_EQ_U32(n.phase, phase0);
        CHECK(memcmp(preload_ideal, pass1, sizeof pass1) == 0);
        CHECK(memcmp(pass1, pass2, sizeof pass1) == 0);

        /* Every sample stays inside the linear window [248..3847], and CORDIC
         * codes stay within +-1 LSB of ideal codes (D30). */
        bool in_window = true;
        bool within_1_code = true;
        for (size_t i = 0u; i < DAC_BUF_LEN; i++) {
            if (preload_cordic[i] < DAC_CODE_MIN || preload_cordic[i] > DAC_CODE_MAX) {
                in_window = false;
            }
            uint16_t a = preload_ideal[i], b = preload_cordic[i];
            uint16_t diff = (a >= b) ? (uint16_t)(a - b) : (uint16_t)(b - a);
            if (diff > 1u) {
                within_1_code = false;
            }
        }
        CHECK(in_window);
        CHECK(within_1_code);
    }
}

static void check_helpers_and_rejections(void)
{
    uint32_t d = 0xDEADBEEFu;

    /* Out-of-range harmonic indices: k = 0 is DC, k = 64 is Nyquist (D25). */
    CHECK(!dac_b4_k_to_delta(0u, &d));
    CHECK(!dac_b4_k_to_delta(64u, &d));
    CHECK(!dac_b4_k_to_delta(100u, &d));
    CHECK(!dac_b4_k_to_delta(1u, NULL));

    /* Delta validation: rejects DC, Nyquist (even though 64*2^25 wraps in 128),
     * above-Nyquist, and non-periodic increments. */
    CHECK(!dac_b4_delta_ok(0u));
    CHECK(!dac_b4_delta_ok(UINT32_C(1) << 31));      /* k = 64: Nyquist */
    CHECK(!dac_b4_delta_ok(63u * (UINT32_C(1) << 25) + 1u));
    CHECK(!dac_b4_delta_ok(UINT32_C(65) << 25));     /* > Nyquist */
    CHECK(!dac_b4_delta_ok(42949673u));              /* 1000 Hz: not periodic in 128 */
    CHECK(!dac_b4_delta_ok(UINT32_C(1) << 24));      /* half cycle in 128 */

    /* Exact centi-Hz frequencies at f_s = 100 kHz. */
    CHECK_EQ_U32(dac_b4_freq_centihz(1u,  100000u),   78125u);   /*   781.25 Hz */
    CHECK_EQ_U32(dac_b4_freq_centihz(2u,  100000u),  156250u);   /*  1562.50 Hz */
    CHECK_EQ_U32(dac_b4_freq_centihz(13u, 100000u), 1015625u);   /* 10156.25 Hz */
    CHECK_EQ_U32(dac_b4_freq_centihz(63u, 100000u), 4921875u);   /* 49218.75 Hz */

    /* Nearest-k rounding and clamping at f_s = 100 kHz (step = 781.25 Hz). */
    CHECK_EQ_U32(dac_b4_nearest_k(1000u,   0u),      0u);
    CHECK_EQ_U32(dac_b4_nearest_k(0u,      100000u), 1u);
    CHECK_EQ_U32(dac_b4_nearest_k(781u,    100000u), 1u);
    CHECK_EQ_U32(dac_b4_nearest_k(1000u,   100000u), 1u);
    CHECK_EQ_U32(dac_b4_nearest_k(1171u,   100000u), 1u);        /* < 1.5 * 781.25 */
    CHECK_EQ_U32(dac_b4_nearest_k(1172u,   100000u), 2u);        /* > 1.5 * 781.25 */
    CHECK_EQ_U32(dac_b4_nearest_k(10000u,  100000u), 13u);       /* 10156.25 Hz */
    CHECK_EQ_U32(dac_b4_nearest_k(100000u, 100000u), 63u);       /* clamped below Nyquist */

    /* Invalid fill / preload calls leave buffer and NCO state untouched. */
    uint16_t buf[DAC_BUF_LEN];
    for (size_t i = 0u; i < DAC_BUF_LEN; i++) { buf[i] = 0xBEEFu; }
    nco_t n;
    nco_init(&n, DAC_B4_DELTA_UNIT, 0xCAFEBABEu);

    CHECK(!dac_buf_fill(NULL, DAC_BLOCK_LEN, &n, DAC_AMP, ideal_sin_cb));
    CHECK(!dac_buf_fill(buf,  DAC_BLOCK_LEN, NULL, DAC_AMP, ideal_sin_cb));
    CHECK(!dac_buf_fill(buf,  DAC_BLOCK_LEN, &n, DAC_AMP, NULL));
    CHECK(!dac_buf_fill(buf,  DAC_BLOCK_LEN, &n, -1, ideal_sin_cb));
    CHECK(!dac_buf_fill(buf,  DAC_BLOCK_LEN, &n, 1800, ideal_sin_cb));
    CHECK_EQ_U32(n.phase, 0xCAFEBABEu);
    CHECK_EQ_U32(buf[0], 0xBEEFu);

    /* Zero-length fill with valid state is a clean no-op. */
    CHECK(dac_buf_fill(NULL, 0u, &n, DAC_AMP, ideal_sin_cb));
    CHECK_EQ_U32(n.phase, 0xCAFEBABEu);

    CHECK(!dac_b4_preload(NULL, DAC_B4_DELTA_UNIT, 0u, DAC_AMP, ideal_sin_cb));
    CHECK(!dac_b4_preload(buf,  42949673u,         0u, DAC_AMP, ideal_sin_cb));
    CHECK(!dac_b4_preload(buf,  DAC_B4_DELTA_UNIT, 0u, 1800,    ideal_sin_cb));
    CHECK(!dac_b4_preload(buf,  DAC_B4_DELTA_UNIT, 0u, DAC_AMP, NULL));
    CHECK_EQ_U32(buf[0], 0xBEEFu);
}

int main(void)
{
    check_against_dac_map_vector();
    check_all_periodic_modes();
    check_helpers_and_rejections();
    return TEST_SUMMARY();
}
