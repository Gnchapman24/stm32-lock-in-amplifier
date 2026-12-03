/*
 * cordic_check.h - hardware-free verifier for a q1.31 sin/cos engine (D12, D30).
 *
 * On STM32G4, CORDIC with FUNC = COSINE and PRECISION = 6 (24 iterations) has
 * an internal q1.23 datapath whose worst-case residual error in q1.31 is 2^-19
 * = 4096 Q31 LSBs (RM0440 section 18.3.4, Table 119; 1 ADC LSB = 2^19 Q31 LSBs).
 * After mapping to 12-bit DAC codes at DAC_AMP = 1600, 4096 Q31 LSBs is 0.003
 * codes, so hardware and ideal Q31 sine can differ by at most 1 DAC code when a
 * sample lands right on a half-code rounding boundary (D30).
 *
 * Used by both:
 *   - the Nucleo's "cordic" bring-up self-check (feeding hardware CORDIC), and
 *   - host unit tests (checking the reference table against sim/vectors and
 *     verifying that misconfigured CORDIC mutants fail).
 */
#ifndef CORDIC_CHECK_H
#define CORDIC_CHECK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Callback matching bsp/cordic.h: angle_q31 in [-1, 1) <-> [-pi, +pi). */
typedef void (*cordic_sincos_fn)(int32_t angle_q31, int32_t *sin_q31, int32_t *cos_q31);

/* RM0440 Table 119 bound for COSINE/SINE in q1.31 at PRECISION = 6 (2^-19). */
#define CORDIC_MAX_ERR_Q31        4096u
#define CORDIC_MAX_DAC_CODE_ERR   1u
#define CORDIC_SWEEP_COUNT        4096u

typedef struct {
    uint32_t phase;      /* NCO uint32 phase (reinterpreted as q1.31 angle) */
    int32_t  sin_q31;    /* ideal round(sin(2*pi*phase/2^32) * 2^31), saturated */
    int32_t  cos_q31;    /* ideal round(cos(2*pi*phase/2^32) * 2^31), saturated */
} cordic_ref_point_t;

typedef struct {
    uint32_t ref_count;          /* exact reference points checked */
    uint32_t sweep_count;        /* uniform full-circle angles checked */
    uint32_t max_ref_err_q31;    /* worst |got - ideal| on reference table (Q31 LSBs) */
    uint32_t max_quad_err_q31;   /* worst quadrature shift error across full-circle sweep */
    uint32_t max_norm_err_q31;   /* worst |(sin^2 + cos^2 - 1)| in Q31 LSBs across sweep */
    uint32_t max_dac_err_codes;  /* worst |dac_code(got_sin) - dac_code(ideal_sin)| */
    bool     ok;                 /* true iff all tolerances hold */
} cordic_report_t;

/* Expose the embedded reference points so host tests can verify every entry
 * against double-precision libm and sim/vectors. */
const cordic_ref_point_t *cordic_ref_table(size_t *count_out);

/* Sweep fn across the exact reference table and CORDIC_SWEEP_COUNT uniform
 * angles in [-pi, pi). Returns out->ok (false on NULL arguments). */
bool cordic_check_run(cordic_sincos_fn fn, cordic_report_t *out);

#endif /* CORDIC_CHECK_H */
