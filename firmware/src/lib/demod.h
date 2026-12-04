/*
 * demod.h - lock-in demodulation chain after the NCO (D8, D9, D11, D40):
 * mixer -> boxcar decimator or sync filter -> 1..4 pole wide-state IIR.
 *
 * The C side of sim/lockin/demod.py. Every function processes a block of
 * samples and keeps its state in a struct, so a long signal fed in blocks of
 * any size (the DMA half-buffer is B = 64, D21) gives exactly the output of
 * one-shot processing. Rules: sim/Q31-RULES.md sections 2-7.
 *
 * Hardware-free: no registers, no allocation; host-tested bit-exactly against
 * sim/vectors by tests/test_demod.c and tests/test_pipeline.c (D13).
 */
#ifndef DEMOD_H
#define DEMOD_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define DEMOD_MAX_M     64u  /* boxcar cap (D40) */
#define DEMOD_MAX_ORDER 4u   /* IIR poles */

/* ---- mixer ------------------------------------------------------------ */

/* mix_i[k] = q31_mul(x[k], sin_ref[k]); mix_q[k] = q31_mul(x[k], cos_ref[k]). */
void demod_mix(const int32_t *x, const int32_t *sin_ref, const int32_t *cos_ref,
               int32_t *mix_i, int32_t *mix_q, size_t n);

/* ---- boxcar decimator (power-of-two M in 1..64) ----------------------- */

typedef struct {
    int64_t  acc;
    uint32_t count;
    uint32_t m;
    unsigned shift;  /* log2(m) */
} boxcar_t;

/* Returns false (and leaves *b untouched) unless m is a power of two in 1..64. */
bool boxcar_init(boxcar_t *b, uint32_t m);

/* Consume n samples; write one rounded average per completed window of m to
 * out (capacity n / m + 1 is always enough). Returns the number written. */
size_t boxcar_process(boxcar_t *b, const int32_t *in, size_t n, int32_t *out);

/* ---- sync filter (Q31-RULES section 7) -------------------------------- */

typedef struct {
    bool     have_prev;
    bool     armed;
    uint32_t prev_phase;
    int64_t  sum;
    uint32_t count;
} sync_t;

void sync_init(sync_t *s);

/* Average x over each complete NCO period (a period starts where phase wraps).
 * Writes at most n outputs; returns the number written. */
size_t sync_process(sync_t *s, const int32_t *x, const uint32_t *phase, size_t n,
                    int32_t *out);

/* ---- wide-state IIR cascade (Q31-RULES section 6) --------------------- */

typedef struct {
    int64_t  s[DEMOD_MAX_ORDER];  /* per-stage state, Q62 */
    int32_t  alpha;               /* alpha_q31 in 1..Q31_MAX, from the host (D10) */
    unsigned order;               /* 1..4 */
} iir_t;

/* Zero state. Returns false unless 1 <= order <= 4 and alpha_q31 >= 1. */
bool iir_init(iir_t *f, int32_t alpha_q31, unsigned order);

/* Filter n samples; out may alias in. */
void iir_process(iir_t *f, const int32_t *in, size_t n, int32_t *out);

#endif /* DEMOD_H */
