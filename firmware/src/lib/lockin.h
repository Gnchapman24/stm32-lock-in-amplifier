/*
 * lockin.h - two-channel lock-in engine on top of demod.h (D3, D11, D16, D40).
 *
 * Both channels are mixed with the SAME reference (sin/cos of k * ref_phase)
 * and run through identical decimator + IIR chains, so ratio measurements
 * cancel everything common to the two channels (D3). The ISR supplies one
 * block of raw ADC codes per channel plus the reference phase, sin and cos
 * for every sample (from the hardware CORDIC on target, D42); this module
 * does all the integer DSP and keeps the latest (X1, Y1, X2, Y2).
 *
 * Publishing to the main loop is a single-writer sequence lock (D16): the ISR
 * is the only writer, the main loop retries its read if the ISR updated the
 * snapshot in between. No interrupt masking, no allocation.
 *
 * Hardware-free and host-tested (tests/test_lockin.c) bit-exactly against
 * sim/vectors: each channel must give exactly the single-channel model output.
 */
#ifndef LOCKIN_H
#define LOCKIN_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "demod.h"

#define LOCKIN_MAX_HARM   63u   /* upper bound on k; k * delta < 2^31 is checked too */
#define LOCKIN_SYNC_MIN_SAMPLES_PER_PERIOD 50u   /* f_ref <= fs/50 for sync (D40) */

typedef struct {
    uint32_t delta;   /* NCO increment of the fundamental (DAC excitation) */
    uint32_t harm;    /* demodulate at harm * f_ref, 1..LOCKIN_MAX_HARM */
    uint32_t m;       /* boxcar decimation, power of two 1..64 (ignored if sync) */
    bool     sync;    /* sync filter: average whole reference periods (D11) */
    int32_t  alpha;   /* IIR coefficient alpha_q31 >= 1, computed on the host (D10) */
    uint32_t order;   /* IIR poles, 1..4 */
    uint32_t lag;     /* reference lags the DAC NCO by this many samples (D43 note) */
} lockin_cfg_t;

typedef enum {
    LOCKIN_CFG_OK = 0,
    LOCKIN_CFG_BAD_DELTA,   /* delta == 0 or f_ref >= fs/2 */
    LOCKIN_CFG_BAD_HARM,    /* harm == 0, > max, or harm * f_ref >= fs/2 */
    LOCKIN_CFG_BAD_M,       /* not a power of two in 1..64 */
    LOCKIN_CFG_BAD_SYNC,    /* sync with f_ref > fs/50 (D40) */
    LOCKIN_CFG_BAD_ALPHA,   /* alpha < 1 */
    LOCKIN_CFG_BAD_ORDER,   /* order not in 1..4 */
    LOCKIN_CFG_BAD_LAG,     /* lag > 1 */
} lockin_cfg_err_t;

/* Validate a configuration; mirrors sim/lockin/pipeline.Config checks. */
lockin_cfg_err_t lockin_cfg_check(const lockin_cfg_t *c);
const char *lockin_cfg_err_str(lockin_cfg_err_t e);

typedef struct {
    lockin_cfg_t cfg;
    boxcar_t box[4];      /* I1, Q1, I2, Q2 */
    sync_t   syn[4];
    iir_t    iir[4];
    int32_t  out[4];      /* latest X1, Y1, X2, Y2 */
    uint32_t n_out;       /* decimated outputs produced since init */
} lockin_t;

/* Reset all state for a validated cfg. Returns false if cfg is invalid. */
bool lockin_init(lockin_t *l, const lockin_cfg_t *cfg);

/* Process n <= LOCKIN_BLOCK_MAX samples. adc1/adc2: raw 12-bit codes;
 * ref_phase: the (lagged) fundamental phase of each sample, used by the sync
 * filter; sin_ref/cos_ref: sin/cos of harm * ref_phase in Q31. Returns the
 * number of new decimated outputs (l->out holds the latest). */
#define LOCKIN_BLOCK_MAX 64u
size_t lockin_process(lockin_t *l, const uint16_t *adc1, const uint16_t *adc2,
                      const uint32_t *ref_phase, const int32_t *sin_ref,
                      const int32_t *cos_ref, size_t n);

/* ---- lock-free snapshot (single writer = ISR, reader = main loop) ------ */

typedef struct {
    volatile uint32_t seq;      /* odd while the writer is mid-update */
    volatile int32_t  xy[4];    /* X1, Y1, X2, Y2 */
    volatile uint32_t n_out;    /* decimated outputs since start */
    volatile uint32_t gen;      /* configuration generation */
} lockin_snap_t;

typedef struct {
    int32_t  xy[4];
    uint32_t n_out;
    uint32_t gen;
} lockin_snap_val_t;

void lockin_snap_reset(lockin_snap_t *s, uint32_t gen);
void lockin_snap_write(lockin_snap_t *s, const int32_t xy[4], uint32_t n_out);
/* Returns false only if the writer kept interfering for max_tries attempts. */
bool lockin_snap_read(const lockin_snap_t *s, lockin_snap_val_t *out, unsigned max_tries);

#endif /* LOCKIN_H */
