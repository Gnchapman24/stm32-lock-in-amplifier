/*
 * demod.c - see demod.h. Rules: sim/Q31-RULES.md.
 */
#include "demod.h"
#include "q31.h"

void demod_mix(const int32_t *x, const int32_t *sin_ref, const int32_t *cos_ref,
               int32_t *mix_i, int32_t *mix_q, size_t n)
{
    /* |x| <= 0.5, |ref| < 1: products stay in [-0.5, 0.5] (Q31-RULES section 2). */
    for (size_t k = 0; k < n; k++) {
        mix_i[k] = q31_mul(x[k], sin_ref[k]);
        mix_q[k] = q31_mul(x[k], cos_ref[k]);
    }
}

bool boxcar_init(boxcar_t *b, uint32_t m)
{
    if (b == NULL || m == 0u || m > DEMOD_MAX_M || (m & (m - 1u)) != 0u) {
        return false;
    }
    unsigned sh = 0;
    while ((UINT32_C(1) << sh) < m) {
        sh++;
    }
    b->acc = 0;
    b->count = 0;
    b->m = m;
    b->shift = sh;
    return true;
}

size_t boxcar_process(boxcar_t *b, const int32_t *in, size_t n, int32_t *out)
{
    /* int64 sum of <= 64 values of magnitude <= 2^30 cannot overflow, and the
     * average stays in [-0.5, 0.5] (Q31-RULES section 2). */
    size_t w = 0;
    for (size_t k = 0; k < n; k++) {
        b->acc += in[k];
        if (++b->count == b->m) {
            out[w++] = (int32_t)q31_shr_round(b->acc, b->shift);
            b->acc = 0;
            b->count = 0;
        }
    }
    return w;
}

void sync_init(sync_t *s)
{
    s->have_prev = false;
    s->armed = false;
    s->prev_phase = 0;
    s->sum = 0;
    s->count = 0;
}

size_t sync_process(sync_t *s, const int32_t *x, const uint32_t *phase, size_t n,
                    int32_t *out)
{
    size_t w = 0;
    for (size_t k = 0; k < n; k++) {
        if (!s->have_prev) {
            s->prev_phase = phase[k];
            s->have_prev = true;
            continue;
        }
        bool wrapped = phase[k] < s->prev_phase;
        s->prev_phase = phase[k];
        if (wrapped) {
            if (s->armed) {
                out[w++] = (int32_t)q31_div_round(s->sum, s->count);
            }
            s->armed = true;
            s->sum = x[k];
            s->count = 1;
        } else if (s->armed) {
            s->sum += x[k];
            s->count++;
        }
    }
    return w;
}

bool iir_init(iir_t *f, int32_t alpha_q31, unsigned order)
{
    if (f == NULL || order < 1u || order > DEMOD_MAX_ORDER || alpha_q31 < 1) {
        return false;
    }
    for (unsigned k = 0; k < DEMOD_MAX_ORDER; k++) {
        f->s[k] = 0;
    }
    f->alpha = alpha_q31;
    f->order = order;
    return true;
}

void iir_process(iir_t *f, const int32_t *in, size_t n, int32_t *out)
{
    const int64_t half = INT64_C(1) << 30;
    for (size_t i = 0; i < n; i++) {
        int32_t v = in[i];
        for (unsigned k = 0; k < f->order; k++) {
            /* |v|, |y| <= 0.5 -> e fits int32; |s| <= 2^61 (Q31-RULES section 6). */
            int32_t y = (int32_t)((f->s[k] + half) >> 31);
            int32_t e = v - y;
            f->s[k] += (int64_t)f->alpha * e;   /* SMLAL */
            v = (int32_t)((f->s[k] + half) >> 31);
        }
        out[i] = v;
    }
}
