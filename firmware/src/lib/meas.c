/*
 * meas.c - see meas.h
 */
#include "meas.h"

#include <math.h>

#define MEAS_Q31_ONE 2147483648.0f
#define MEAS_PI      3.14159265358979f

void meas_polar(int32_t x, int32_t y, float vref, meas_polar_t *out)
{
    float fx = (float)x, fy = (float)y;
    out->r_q31 = hypotf(fx, fy);
    out->theta_rad = atan2f(fy, fx);
    out->vrms = sqrtf(2.0f) * out->r_q31 * vref / MEAS_Q31_ONE;
}

bool meas_ratio(int32_t x1, int32_t y1, int32_t x2, int32_t y2, meas_ratio_t *out)
{
    float a = (float)x1, b = (float)y1, c = (float)x2, d = (float)y2;
    float den = a * a + b * b;
    if (den == 0.0f) {
        out->re = out->im = out->mag = out->phase_rad = 0.0f;
        return false;
    }
    /* (c + jd) / (a + jb) = ((ac + bd) + j(ad - bc)) / (a^2 + b^2) */
    out->re = (a * c + b * d) / den;
    out->im = (a * d - b * c) / den;
    out->mag = hypotf(out->re, out->im);
    out->phase_rad = atan2f(out->im, out->re);
    return true;
}

float meas_rad_to_deg(float rad)
{
    return rad * (180.0f / MEAS_PI);
}

static size_t put_str(char *buf, size_t size, const char *s)
{
    size_t n = 0;
    while (s[n] != '\0') {
        n++;
    }
    if (n + 1u > size) {
        if (size != 0u) {
            buf[0] = '\0';
        }
        return 0u;
    }
    for (size_t i = 0; i <= n; i++) {
        buf[i] = s[i];
    }
    return n;
}

size_t meas_fmt_fixed(char *buf, size_t size, float v, unsigned decimals)
{
    if (buf == NULL || size == 0u) {
        return 0u;
    }
    if (decimals > 6u) {
        decimals = 6u;
    }
    if (isnan(v)) {
        return put_str(buf, size, "nan");
    }
    bool neg = signbit(v) != 0;
    if (isinf(v)) {
        return put_str(buf, size, neg ? "-inf" : "inf");
    }

    uint32_t scale = 1u;
    for (unsigned i = 0; i < decimals; i++) {
        scale *= 10u;
    }
    float a = fabsf(v) * (float)scale + 0.5f;     /* round half away from zero */
    if (a >= 2147483648.0f) {
        return put_str(buf, size, neg ? "-ovf" : "ovf");
    }
    uint32_t u = (uint32_t)a;
    uint32_t ip = u / scale, fp = u % scale;
    if (u == 0u) {
        neg = false;                              /* no "-0.000" */
    }

    char tmp[24];
    size_t n = 0;
    /* Build reversed: fraction digits, '.', integer digits, sign. */
    for (unsigned i = 0; i < decimals; i++) {
        tmp[n++] = (char)('0' + fp % 10u);
        fp /= 10u;
    }
    if (decimals != 0u) {
        tmp[n++] = '.';
    }
    do {
        tmp[n++] = (char)('0' + ip % 10u);
        ip /= 10u;
    } while (ip != 0u);
    if (neg) {
        tmp[n++] = '-';
    }
    if (n + 1u > size) {
        buf[0] = '\0';
        return 0u;
    }
    for (size_t i = 0; i < n; i++) {
        buf[i] = tmp[n - 1u - i];
    }
    buf[n] = '\0';
    return n;
}
