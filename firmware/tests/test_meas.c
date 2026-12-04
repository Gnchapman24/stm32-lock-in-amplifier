/*
 * test_meas.c - output stage (meas.c): polar form, volts RMS, ratio H = Z2/Z1
 * against sim/lockin/meas.py formulas, and the %f-free fixed-point formatter.
 */
#include <math.h>
#include <string.h>

#include "test.h"
#include "meas.h"

static int near(float a, float b, float tol)
{
    return fabsf(a - b) <= tol;
}

static void check_fmt(float v, unsigned d, const char *expect)
{
    char buf[32];
    size_t n = meas_fmt_fixed(buf, sizeof buf, v, d);
    if (strcmp(buf, expect) != 0 || n != strlen(expect)) {
        fprintf(stderr, "fmt(%.9g, %u) = '%s', expected '%s'\n", (double)v, d, buf, expect);
    }
    CHECK(strcmp(buf, expect) == 0 && n == strlen(expect));
}

int main(void)
{
    meas_polar_t p;
    /* amp 1600 codes -> X = 1600 * 2^19 / 2 = 1600 * 2^18, Y = 0. */
    meas_polar(1600 * (1 << 18), 0, 3.3f, &p);
    CHECK(near(p.r_q31, 419430400.0f, 1.0f));
    CHECK(p.theta_rad == 0.0f);
    /* V_rms = sqrt(2) * R * VREF / 2^31 = 1600 * 3.3 / 4096 / sqrt(2) */
    CHECK(near(p.vrms, 0.911505f, 2e-6f));
    meas_polar(-1000, -1000, 3.3f, &p);
    CHECK(near(meas_rad_to_deg(p.theta_rad), -135.0f, 1e-4f));
    meas_polar(0, 5, 3.3f, &p);
    CHECK(near(meas_rad_to_deg(p.theta_rad), 90.0f, 1e-4f));

    meas_ratio_t h;
    CHECK(meas_ratio(1000, 0, 1000, 0, &h));
    CHECK(h.mag == 1.0f && h.phase_rad == 0.0f);
    /* Z1 = 3 + 4j, Z2 = -4 + 3j = j * Z1 -> H = j. */
    CHECK(meas_ratio(3 << 20, 4 << 20, -(4 << 20), 3 << 20, &h));
    CHECK(near(h.re, 0.0f, 1e-6f) && near(h.im, 1.0f, 1e-6f));
    CHECK(near(h.mag, 1.0f, 1e-6f) && near(meas_rad_to_deg(h.phase_rad), 90.0f, 1e-4f));
    /* Z2 = 0.5 * Z1 rotated -30 deg. */
    float a = 200000000.0f, th = 0.7f, rot = -30.0f * 3.14159265f / 180.0f;
    int32_t x1 = (int32_t)(a * cosf(th)), y1 = (int32_t)(a * sinf(th));
    int32_t x2 = (int32_t)(0.5f * a * cosf(th + rot)), y2 = (int32_t)(0.5f * a * sinf(th + rot));
    CHECK(meas_ratio(x1, y1, x2, y2, &h));
    CHECK(near(h.mag, 0.5f, 1e-6f) && near(meas_rad_to_deg(h.phase_rad), -30.0f, 1e-4f));
    CHECK(!meas_ratio(0, 0, 5, 5, &h) && h.mag == 0.0f);

    check_fmt(0.0f, 6, "0.000000");
    check_fmt(-0.25f, 6, "-0.250000");
    check_fmt(-0.25f, 0, "0");             /* rounds to 0 -> no sign... */
    check_fmt(-0.5f, 0, "-1");             /* half away from zero */
    check_fmt(0.9999996f, 6, "1.000000");  /* rounding carries into the integer */
    check_fmt(-0.0000004f, 6, "0.000000"); /* no "-0.000000" */
    check_fmt(1.5f, 3, "1.500");
    check_fmt(-3.6f, 3, "-3.600");
    check_fmt(911505.0f, 0, "911505");
    check_fmt(2148.0f, 6, "ovf");
    check_fmt(-2148.0f, 6, "-ovf");
    check_fmt(2147483520.0f, 0, "2147483520");
    check_fmt(NAN, 3, "nan");
    check_fmt(INFINITY, 3, "inf");
    check_fmt(-INFINITY, 3, "-inf");
    check_fmt(12.0f, 9, "12.000000");      /* decimals capped at 6 */

    char small[4];
    CHECK(meas_fmt_fixed(small, sizeof small, 12.5f, 2) == 0u && small[0] == '\0');
    CHECK(meas_fmt_fixed(small, sizeof small, 1.5f, 1) == 3u && strcmp(small, "1.5") == 0);
    CHECK(meas_fmt_fixed(small, 0, 1.0f, 0) == 0u);
    CHECK(meas_fmt_fixed(small, sizeof small, NAN, 0) == 3u);

    return TEST_SUMMARY();
}
