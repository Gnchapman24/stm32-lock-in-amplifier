/*
 * lockin.c - see lockin.h
 */
#include "lockin.h"
#include "q31.h"

/* Full barrier: a DMB on Cortex-M4, a fence on the host. Orders the snapshot
 * payload against the sequence counter for the reader in the main loop. */
#define LOCKIN_BARRIER() __sync_synchronize()

lockin_cfg_err_t lockin_cfg_check(const lockin_cfg_t *c)
{
    if (c == NULL || c->delta == 0u || c->delta >= (UINT32_C(1) << 31)) {
        return LOCKIN_CFG_BAD_DELTA;
    }
    if (c->harm == 0u || c->harm > LOCKIN_MAX_HARM
        || (uint64_t)c->harm * c->delta >= (UINT64_C(1) << 31)) {
        return LOCKIN_CFG_BAD_HARM;
    }
    if (c->sync) {
        /* f_ref <= fs/50  <=>  delta <= 2^32 / 50 (D40). */
        if ((uint64_t)c->delta * LOCKIN_SYNC_MIN_SAMPLES_PER_PERIOD > (UINT64_C(1) << 32)) {
            return LOCKIN_CFG_BAD_SYNC;
        }
    } else if (c->m == 0u || c->m > DEMOD_MAX_M || (c->m & (c->m - 1u)) != 0u) {
        return LOCKIN_CFG_BAD_M;
    }
    if (c->alpha < 1) {
        return LOCKIN_CFG_BAD_ALPHA;
    }
    if (c->order < 1u || c->order > DEMOD_MAX_ORDER) {
        return LOCKIN_CFG_BAD_ORDER;
    }
    if (c->lag > 1u) {
        return LOCKIN_CFG_BAD_LAG;
    }
    return LOCKIN_CFG_OK;
}

const char *lockin_cfg_err_str(lockin_cfg_err_t e)
{
    switch (e) {
    case LOCKIN_CFG_OK:        return "ok";
    case LOCKIN_CFG_BAD_DELTA: return "frequency must be in (0, fs/2)";
    case LOCKIN_CFG_BAD_HARM:  return "harm must be >= 1 with harm*f < fs/2";
    case LOCKIN_CFG_BAD_M:     return "decim must be a power of two in 1..64";
    case LOCKIN_CFG_BAD_SYNC:  return "sync needs f <= fs/50 (D40)";
    case LOCKIN_CFG_BAD_ALPHA: return "alpha_q31 must be >= 1";
    case LOCKIN_CFG_BAD_ORDER: return "order must be 1..4";
    case LOCKIN_CFG_BAD_LAG:   return "reflag must be 0 or 1";
    }
    return "?";
}

bool lockin_init(lockin_t *l, const lockin_cfg_t *cfg)
{
    if (l == NULL || lockin_cfg_check(cfg) != LOCKIN_CFG_OK) {
        return false;
    }
    l->cfg = *cfg;
    for (unsigned i = 0; i < 4u; i++) {
        if (cfg->sync) {
            sync_init(&l->syn[i]);
        } else {
            (void)boxcar_init(&l->box[i], cfg->m);
        }
        (void)iir_init(&l->iir[i], cfg->alpha, (unsigned)cfg->order);
        l->out[i] = 0;
    }
    l->n_out = 0u;
    return true;
}

size_t lockin_process(lockin_t *l, const uint16_t *adc1, const uint16_t *adc2,
                      const uint32_t *ref_phase, const int32_t *sin_ref,
                      const int32_t *cos_ref, size_t n)
{
    if (n > LOCKIN_BLOCK_MAX) {
        n = LOCKIN_BLOCK_MAX;
    }
    /* Static scratch (about 1.5 KB) keeps the ISR stack small; the function
     * has a single caller (the DMA ISR on target, one thread on the host). */
    static int32_t x[LOCKIN_BLOCK_MAX];
    static int32_t mix[4][LOCKIN_BLOCK_MAX];
    static int32_t dec[LOCKIN_BLOCK_MAX + 1u];
    const uint16_t *adc[2] = { adc1, adc2 };
    size_t nd = 0u;

    for (unsigned ch = 0; ch < 2u; ch++) {
        for (size_t k = 0; k < n; k++) {
            x[k] = q31_adc_from_code((uint16_t)(adc[ch][k] & 0x0FFFu));
        }
        demod_mix(x, sin_ref, cos_ref, mix[2u * ch], mix[2u * ch + 1u], n);
    }
    for (unsigned i = 0; i < 4u; i++) {
        size_t nd_i = l->cfg.sync ? sync_process(&l->syn[i], mix[i], ref_phase, n, dec)
                                  : boxcar_process(&l->box[i], mix[i], n, dec);
        if (nd_i != 0u) {
            iir_process(&l->iir[i], dec, nd_i, dec);
            l->out[i] = dec[nd_i - 1u];
        }
        nd = nd_i;   /* identical for all four chains: same phase, same M */
    }
    l->n_out += (uint32_t)nd;
    return nd;
}

void lockin_snap_reset(lockin_snap_t *s, uint32_t gen)
{
    s->seq = 0u;
    for (unsigned i = 0; i < 4u; i++) {
        s->xy[i] = 0;
    }
    s->n_out = 0u;
    s->gen = gen;
    LOCKIN_BARRIER();
}

void lockin_snap_write(lockin_snap_t *s, const int32_t xy[4], uint32_t n_out)
{
    s->seq = s->seq + 1u;           /* odd: update in progress */
    LOCKIN_BARRIER();
    for (unsigned i = 0; i < 4u; i++) {
        s->xy[i] = xy[i];
    }
    s->n_out = n_out;
    LOCKIN_BARRIER();
    s->seq = s->seq + 1u;           /* even: consistent */
}

bool lockin_snap_read(const lockin_snap_t *s, lockin_snap_val_t *out, unsigned max_tries)
{
    for (unsigned t = 0; t < max_tries; t++) {
        uint32_t s0 = s->seq;
        LOCKIN_BARRIER();
        for (unsigned i = 0; i < 4u; i++) {
            out->xy[i] = s->xy[i];
        }
        out->n_out = s->n_out;
        out->gen = s->gen;
        LOCKIN_BARRIER();
        if ((s0 & 1u) == 0u && s->seq == s0) {
            return true;
        }
    }
    return false;
}
