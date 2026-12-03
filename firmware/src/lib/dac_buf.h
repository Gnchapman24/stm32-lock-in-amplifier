/*
 * dac_buf.h - DAC excitation buffer synthesis and Stage B4 periodic helpers
 *             (decisions D21, D25 note, D30, D43).
 *
 * Shared between:
 *   - Stage B4 standalone circular DMA: preload dac_buf[128] once with an
 *     exact-cycle increment delta = k * 2^25 (1 <= k <= 63, f = k * 781.25 Hz)
 *     so circular DMA replays seamlessly with no ISR.
 *   - Stage C real-time streaming: refill one half-buffer (B = 64 samples) per
 *     ADC DMA interrupt at arbitrary 32-bit NCO delta via dac_buf_fill().
 */
#ifndef DAC_BUF_H
#define DAC_BUF_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "nco.h"

#define DAC_BLOCK_LEN      64u                         /* B = 64 samples per half-buffer (D21) */
#define DAC_BUF_LEN        (2u * DAC_BLOCK_LEN)        /* 128 uint16_t samples (D25, D43) */

#define DAC_B4_K_MIN       1u                          /* 1 * f_s / 128 = 781.25 Hz */
#define DAC_B4_K_MAX       63u                         /* 63 * f_s / 128; k = 64 is Nyquist */
#define DAC_B4_DELTA_UNIT  (UINT32_C(1) << 25)         /* 2^32 / 128 = one cycle per buffer */

/* Callback mapping a q1.31 angle in [-1, 1) <-> [-pi, +pi) to a Q31 sine. */
typedef int32_t (*dac_sin_fn)(int32_t angle_q31);

/* Convert cycle count k (1..63) in a 128-sample buffer to NCO delta = k * 2^25. */
bool dac_b4_k_to_delta(uint32_t k, uint32_t *delta_out);

/* True iff delta is non-zero, strictly below Nyquist (< 2^31), and completes a
 * whole number of cycles in DAC_BUF_LEN = 128 samples. */
bool dac_b4_delta_ok(uint32_t delta);

/* Nearest valid cycle count k in [1, 63] for a requested frequency in Hz
 * (rounds half up; returns 0 only if fs_hz == 0). */
uint32_t dac_b4_nearest_k(uint32_t freq_hz, uint32_t fs_hz);

/* Exact frequency of harmonic k in centi-Hz (0.01 Hz units, integer-only, D42). */
uint32_t dac_b4_freq_centihz(uint32_t k, uint32_t fs_hz);

/* Fill buf[0..len-1] with 12-bit DAC codes while advancing *nco by len steps.
 * Returns false (leaving *nco and buf untouched) if arguments or amp are invalid. */
bool dac_buf_fill(uint16_t *buf, size_t len, nco_t *nco, int32_t amp, dac_sin_fn sin_fn);

/* Preload a full 128-sample circular DMA buffer for Stage B4. Rejects non-periodic
 * or >= Nyquist delta so circular replay can never glitch at the wrap boundary. */
bool dac_b4_preload(uint16_t buf[DAC_BUF_LEN], uint32_t delta, uint32_t phase0,
                    int32_t amp, dac_sin_fn sin_fn);

#endif /* DAC_BUF_H */
