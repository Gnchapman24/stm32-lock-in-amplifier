/*
 * meas.h - output stage: X, Y -> R, theta, volts RMS, H = Z2 / Z1 (D3, D14, D42).
 *
 * Runs in the main loop in single-precision float on the Cortex-M4F FPU
 * (D42); the ISR stays integer-only. The C side of sim/lockin/meas.py:
 *     R = hypot(X, Y), theta = atan2(Y, X) in (-pi, pi],
 *     V_rms = sqrt(2) * R * VREF / 2^31  (1 Q31 unit = VREF / 2^31 V, D14).
 *
 * Text output never uses %f (no -u _printf_float, D42): meas_fmt_fixed()
 * turns a float into a decimal string from scaled integers.
 *
 * Hardware-free; host-tested by tests/test_meas.c.
 */
#ifndef MEAS_H
#define MEAS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define MEAS_VREF_V 3.3f   /* Nucleo VREF+ = VDDA = 3.3 V (sim/lockin/signals.py) */

typedef struct {
    float r_q31;      /* hypot(X, Y), in Q31 units */
    float theta_rad;  /* atan2(Y, X) */
    float vrms;       /* volts RMS at the ADC pin */
} meas_polar_t;

typedef struct {
    float re, im;     /* H = Z2 / Z1 */
    float mag;        /* |H| */
    float phase_rad;  /* angle(H) */
} meas_ratio_t;

void meas_polar(int32_t x, int32_t y, float vref, meas_polar_t *out);

/* False (and out zeroed) if Z1 == 0. */
bool meas_ratio(int32_t x1, int32_t y1, int32_t x2, int32_t y2, meas_ratio_t *out);

float meas_rad_to_deg(float rad);

/* Write v with exactly `decimals` (0..6) fraction digits, rounded half away
 * from zero, e.g. -0.25 -> "-0.250000". "nan", "inf", "-inf" for non-finite
 * values, "ovf"/"-ovf" if |v| * 10^decimals >= 2^31. Always NUL-terminates;
 * returns the string length, or 0 if buf is too small (buf then is ""). */
size_t meas_fmt_fixed(char *buf, size_t size, float v, unsigned decimals);

#endif /* MEAS_H */
