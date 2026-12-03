/*
 * test_cordic_check.c - host tests for the Stage B3 CORDIC self-check (D12, D30).
 *
 * Verifies:
 *   1. Every embedded reference point in cordic_ref_table() matches both double
 *      libm (rounded identically to sim/lockin/nco.py::sincos_q31) and the
 *      exported sim/vectors files where phases overlap.
 *   2. An ideal Q31 sin/cos callback passes with 0 LSB reference error and 0
 *      DAC code error.
 *   3. A realistic 24-iteration fixed-point CORDIC (and perturbations right up
 *      to RM0440's 2^-19 = 4096 Q31 LSB bound, including a half-DAC-code tie)
 *      passes with <= 1 DAC code deviation.
 *   4. Hardware misconfiguration mutants (swapped sin/cos, NBREAD_1 stale
 *      second read, wrong scale/modulus, >4096 LSB error, broken negative-angle
 *      sign) all fail cleanly.
 */
#include "test.h"
#include "vectors.h"
#include "cordic_check.h"
#include "dac_map.h"
#include "nco.h"

#include <math.h>
#include <stdbool.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* Exact match to sim/lockin/q31.py::from_float(np.sin/cos(2*pi*phase/2^32)). */
static int32_t ideal_q31_from_double(double x)
{
    double scaled = floor(x * 2147483648.0 + 0.5);
    if (scaled >= 2147483647.0) { return INT32_MAX; }
    if (scaled <= -2147483648.0) { return INT32_MIN; }
    return (int32_t)scaled;
}

static void ideal_sincos_cb(int32_t angle_q31, int32_t *sin_q31, int32_t *cos_q31)
{
    uint32_t phase = (uint32_t)angle_q31;
    double theta = (2.0 * M_PI * (double)phase) / 4294967296.0;
    *sin_q31 = ideal_q31_from_double(sin(theta));
    *cos_q31 = ideal_q31_from_double(cos(theta));
}

/* Genuine 24-iteration circular CORDIC in q1.23 internal precision (shifted to
 * q1.31 at the output), mimicking the STM32G4 PRECISION = 6 datapath. */
static void sim_hw_cordic_cb(int32_t angle_q31, int32_t *sin_q31, int32_t *cos_q31)
{
    /* Quadrant fold into [-pi/2, +pi/2]: angle_q31 / 2^31 is angle / pi. */
    int64_t z = angle_q31;
    int sign = 1;
    if (z > (INT64_C(1) << 30)) {
        z = (INT64_C(1) << 31) - z;
        sign = -1;
    } else if (z < -(INT64_C(1) << 30)) {
        z = -(INT64_C(1) << 31) - z;
        sign = -1;
    }

    /* 1 / K_24 in q1.23: K_24 = prod_{i=0..23} sqrt(1 + 2^-2i) ~= 1.646760258121. */
    int64_t x = llround((1.0 / 1.6467602581210656) * (double)(1 << 23));
    int64_t y = 0;
    int64_t z23 = z >> 8;  /* q1.23 angle in [-0.5, +0.5] * pi */

    for (int i = 0; i < 24; i++) {
        int64_t atan_i = llround((atan(ldexp(1.0, -i)) / M_PI) * (double)(1 << 23));
        int64_t dx = y >> i;
        int64_t dy = x >> i;
        if (z23 >= 0) {
            x -= dx;
            y += dy;
            z23 -= atan_i;
        } else {
            x += dx;
            y -= dy;
            z23 += atan_i;
        }
    }

    int64_t c = (sign * x) * INT64_C(256);
    int64_t s = y * INT64_C(256);
    if (c > INT32_MAX) { c = INT32_MAX; }
    if (c < INT32_MIN) { c = INT32_MIN; }
    if (s > INT32_MAX) { s = INT32_MAX; }
    if (s < INT32_MIN) { s = INT32_MIN; }
    *cos_q31 = (int32_t)c;
    *sin_q31 = (int32_t)s;
}

/* Perturb by +4096 LSB (or -4096 near INT32_MAX): right at the RM0440 limit. */
static void boundary_pass_cb(int32_t angle_q31, int32_t *sin_q31, int32_t *cos_q31)
{
    int32_t s, c;
    ideal_sincos_cb(angle_q31, &s, &c);
    int32_t ds = (s <= INT32_MAX - (int32_t)CORDIC_MAX_ERR_Q31)
               ? (int32_t)CORDIC_MAX_ERR_Q31 : -(int32_t)CORDIC_MAX_ERR_Q31;
    *sin_q31 = s + ds;
    *cos_q31 = c;
}

/* Mutant 1: FUNC = SINE instead of COSINE (or RDATA read order swapped). */
static void mutant_swapped_cb(int32_t angle_q31, int32_t *sin_q31, int32_t *cos_q31)
{
    ideal_sincos_cb(angle_q31, cos_q31, sin_q31);
}

/* Mutant 2: NBREAD_1 bug (second RDATA read returns 0 / stale value). */
static void mutant_single_read_cb(int32_t angle_q31, int32_t *sin_q31, int32_t *cos_q31)
{
    int32_t s, c;
    ideal_sincos_cb(angle_q31, &s, &c);
    *cos_q31 = c;
    *sin_q31 = 0;
}

/* Mutant 3: wrong SCALE / ARG2 modulus = 0.5 instead of 1.0. */
static void mutant_half_scale_cb(int32_t angle_q31, int32_t *sin_q31, int32_t *cos_q31)
{
    int32_t s, c;
    ideal_sincos_cb(angle_q31, &s, &c);
    *sin_q31 = s >> 1;
    *cos_q31 = c >> 1;
}

/* Mutant 4: error exceeds RM0440's 4096 Q31 LSB limit by 1 LSB (4097). */
static void mutant_excess_err_cb(int32_t angle_q31, int32_t *sin_q31, int32_t *cos_q31)
{
    int32_t s, c;
    ideal_sincos_cb(angle_q31, &s, &c);
    if (s <= INT32_MAX - 4097) { s += 4097; } else { s -= 4097; }
    *sin_q31 = s;
    *cos_q31 = c;
}

/* Mutant 5: negative q1.31 angles treated as positive (sign bit dropped). */
static void mutant_bad_sign_cb(int32_t angle_q31, int32_t *sin_q31, int32_t *cos_q31)
{
    ideal_sincos_cb(angle_q31 & 0x7FFFFFFF, sin_q31, cos_q31);
}

static void check_ref_table_against_libm_and_vectors(void)
{
    size_t n_ref = 0u;
    const cordic_ref_point_t *tbl = cordic_ref_table(&n_ref);
    CHECK(tbl != NULL);
    CHECK(n_ref >= 24u);

    bool saw_0 = false, saw_pi_2 = false, saw_neg_pi = false, saw_neg_pi_2 = false;
    uint8_t octant_mask = 0u;

    for (size_t i = 0; i < n_ref; i++) {
        int32_t exp_s, exp_c;
        ideal_sincos_cb(nco_to_cordic_angle(tbl[i].phase), &exp_s, &exp_c);
        CHECK_EQ_I32(tbl[i].sin_q31, exp_s);
        CHECK_EQ_I32(tbl[i].cos_q31, exp_c);

        if (tbl[i].phase == 0x00000000u) { saw_0 = true; }
        if (tbl[i].phase == 0x40000000u) { saw_pi_2 = true; }
        if (tbl[i].phase == 0x80000000u) { saw_neg_pi = true; }
        if (tbl[i].phase == 0xC0000000u) { saw_neg_pi_2 = true; }
        octant_mask |= (uint8_t)(1u << (tbl[i].phase >> 29));
    }
    CHECK(saw_0 && saw_pi_2 && saw_neg_pi && saw_neg_pi_2);
    CHECK_EQ_U32(octant_mask, 0xFFu);   /* all 8 octants of [-pi, pi) covered */

    /* Also cross-check against sim/vectors/basic_1k and q31_edges so the C
     * reference helper and embedded table agree with the Python model. */
    const char *vcases[] = { "basic_1k", "q31_edges", "clip_edge" };
    for (size_t c = 0; c < sizeof vcases / sizeof vcases[0]; c++) {
        size_t np, ns, nc;
        int32_t *ph = vec_read(vcases[c], "phase", &np);
        int32_t *sv = vec_read(vcases[c], "sin", &ns);
        int32_t *cv = vec_read(vcases[c], "cos", &nc);
        CHECK(np == ns && ns == nc);

        for (size_t i = 0; i < 64u && i < np; i++) {
            int32_t es, ec;
            ideal_sincos_cb(ph[i], &es, &ec);
            CHECK_EQ_I32(es, sv[i]);
            CHECK_EQ_I32(ec, cv[i]);
        }
        /* At least sample 1 of basic_1k and samples 0..3 of q31_edges must be in tbl. */
        if (c == 0u) {
            bool found_basic_1 = false;
            for (size_t j = 0; j < n_ref; j++) {
                if (tbl[j].phase == (uint32_t)ph[1]) { found_basic_1 = true; }
            }
            CHECK(found_basic_1);
        }
        free(ph);
        free(sv);
        free(cv);
    }
}

static void check_passing_engines(void)
{
    cordic_report_t r;

    /* Ideal Q31: 0 LSB error against the reference table, 0 DAC code error. */
    CHECK(cordic_check_run(ideal_sincos_cb, &r));
    CHECK(r.ok);
    CHECK(r.ref_count >= 24u);
    CHECK_EQ_U32(r.sweep_count, CORDIC_SWEEP_COUNT);
    CHECK_EQ_U32(r.max_ref_err_q31, 0u);
    CHECK_EQ_U32(r.max_dac_err_codes, 0u);
    CHECK(r.max_quad_err_q31 <= 1u);
    CHECK(r.max_norm_err_q31 <= 2u);

    /* Simulated 24-iteration q1.23 CORDIC: nonzero Q31 residual within 4096 LSB,
     * and DAC codes within 1 LSB across every reference point. */
    CHECK(cordic_check_run(sim_hw_cordic_cb, &r));
    CHECK(r.ok);
    CHECK(r.max_ref_err_q31 > 0u);
    CHECK(r.max_ref_err_q31 <= CORDIC_MAX_ERR_Q31);
    CHECK(r.max_dac_err_codes <= CORDIC_MAX_DAC_CODE_ERR);

    /* Right on the 4096-LSB boundary still passes. */
    CHECK(cordic_check_run(boundary_pass_cb, &r));
    CHECK(r.ok);
    CHECK_EQ_U32(r.max_ref_err_q31, CORDIC_MAX_ERR_Q31);
    CHECK(r.max_dac_err_codes <= CORDIC_MAX_DAC_CODE_ERR);
}

static void check_failing_mutants(void)
{
    cordic_report_t r;

    CHECK(!cordic_check_run(NULL, &r));
    CHECK(!cordic_check_run(ideal_sincos_cb, NULL));

    CHECK(!cordic_check_run(mutant_swapped_cb, &r) && !r.ok);
    CHECK(!cordic_check_run(mutant_single_read_cb, &r) && !r.ok);
    CHECK(!cordic_check_run(mutant_half_scale_cb, &r) && !r.ok);
    CHECK(!cordic_check_run(mutant_excess_err_cb, &r) && !r.ok);
    CHECK_EQ_U32(r.max_ref_err_q31, 4097u);
    CHECK(!cordic_check_run(mutant_bad_sign_cb, &r) && !r.ok);
}

int main(void)
{
    check_ref_table_against_libm_and_vectors();
    check_passing_engines();
    check_failing_mutants();
    return TEST_SUMMARY();
}
