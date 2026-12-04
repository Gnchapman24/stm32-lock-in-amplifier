/*
 * test_pipeline.c - the C demodulation chain matches the Python Q31 model bit
 * for bit on every pipeline case in sim/vectors (D13, Q31-RULES).
 *
 * Inputs are adc.bin, phase.bin, sin.bin, cos.bin; the chain runs in blocks of
 * B = 64 samples (the DMA half-buffer, D21) with all state carried across
 * blocks, exactly as the ISR will. Every stage is compared with the model's
 * output: x_in, mix_i, mix_q, dec_i, dec_q, x, y. sin/cos come from the vectors
 * because the hardware CORDIC is not bit-exact (Q31-RULES section 8).
 */
#include <string.h>

#include "test.h"
#include "vectors.h"
#include "demod.h"
#include "q31.h"

#define BLOCK 64u

static const char *const CASES[] = {
    "basic_1k", "sync_1030", "harm2_order4", "clip_edge", "q31_edges",
};

enum { ST_X_IN, ST_MIX_I, ST_MIX_Q, ST_DEC_I, ST_DEC_Q, ST_X, ST_Y, ST_COUNT };
static const char *const STAGES[ST_COUNT] = {
    "x_in", "mix_i", "mix_q", "dec_i", "dec_q", "x", "y",
};

typedef struct {
    uint32_t m;
    unsigned order;
    int32_t  alpha;
    bool     sync;
} cfg_t;

/* Minimal reader for the flat numeric/bool keys of config.json. */
static char *read_text(const char *vcase)
{
    char path[512];
    snprintf(path, sizeof path, "%s/%s/config.json", VECTOR_DIR, vcase);
    FILE *f = fopen(path, "rb");
    if (f == NULL) {
        fprintf(stderr, "cannot open %s\n", path);
        exit(2);
    }
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *buf = malloc((size_t)len + 1u);
    if (buf == NULL || fread(buf, 1, (size_t)len, f) != (size_t)len) {
        fprintf(stderr, "%s: read failed\n", path);
        exit(2);
    }
    buf[len] = '\0';
    fclose(f);
    return buf;
}

static const char *json_value(const char *text, const char *key)
{
    char pat[64];
    snprintf(pat, sizeof pat, "\"%s\":", key);
    const char *p = strstr(text, pat);
    if (p == NULL) {
        fprintf(stderr, "config.json: missing key %s\n", key);
        exit(2);
    }
    p += strlen(pat);
    while (*p == ' ') {
        p++;
    }
    return p;
}

static cfg_t read_cfg(const char *vcase)
{
    char *t = read_text(vcase);
    cfg_t c;
    c.m = (uint32_t)strtoul(json_value(t, "m"), NULL, 10);
    c.order = (unsigned)strtoul(json_value(t, "order"), NULL, 10);
    c.alpha = (int32_t)strtol(json_value(t, "alpha_q31"), NULL, 10);
    c.sync = strncmp(json_value(t, "sync"), "true", 4) == 0;
    free(t);
    return c;
}

static size_t count_mismatch(const char *vcase, const char *stage, const int32_t *got,
                             size_t n_got, const int32_t *exp, size_t n_exp)
{
    size_t bad = 0, n = n_got < n_exp ? n_got : n_exp;
    if (n_got != n_exp) {
        fprintf(stderr, "%s/%s: length %lu, expected %lu\n", vcase, stage,
                (unsigned long)n_got, (unsigned long)n_exp);
        bad += (n_got > n_exp ? n_got - n_exp : n_exp - n_got);
    }
    for (size_t i = 0; i < n; i++) {
        if (got[i] != exp[i]) {
            if (bad < 3u) {
                fprintf(stderr, "%s/%s[%lu] = %ld, expected %ld\n", vcase, stage,
                        (unsigned long)i, (long)got[i], (long)exp[i]);
            }
            bad++;
        }
    }
    return bad;
}

static void run_case(const char *vcase)
{
    cfg_t cfg = read_cfg(vcase);
    size_t n, n2;
    int32_t *adc = vec_read(vcase, "adc", &n);
    int32_t *phs = vec_read(vcase, "phase", &n2);
    CHECK(n2 == n);
    int32_t *sn = vec_read(vcase, "sin", &n2);
    CHECK(n2 == n);
    int32_t *cs = vec_read(vcase, "cos", &n2);
    CHECK(n2 == n);

    int32_t *out[ST_COUNT];
    size_t len[ST_COUNT] = {0};
    for (int s = 0; s < ST_COUNT; s++) {
        out[s] = calloc(n + 1u, sizeof(int32_t));
        CHECK(out[s] != NULL);
    }

    boxcar_t bi, bq;
    sync_t si, sq;
    iir_t fi, fq;
    if (cfg.sync) {
        sync_init(&si);
        sync_init(&sq);
    } else {
        CHECK(boxcar_init(&bi, cfg.m));
        CHECK(boxcar_init(&bq, cfg.m));
    }
    CHECK(iir_init(&fi, cfg.alpha, cfg.order));
    CHECK(iir_init(&fq, cfg.alpha, cfg.order));

    for (size_t start = 0; start < n; start += BLOCK) {
        size_t b = (n - start) < BLOCK ? (n - start) : BLOCK;
        int32_t *xin = out[ST_X_IN] + start;
        uint32_t ph[BLOCK];
        for (size_t k = 0; k < b; k++) {
            xin[k] = q31_adc_from_code((uint16_t)adc[start + k]);
            ph[k] = (uint32_t)phs[start + k];
        }
        demod_mix(xin, sn + start, cs + start, out[ST_MIX_I] + start,
                  out[ST_MIX_Q] + start, b);

        int32_t *di = out[ST_DEC_I] + len[ST_DEC_I];
        int32_t *dq = out[ST_DEC_Q] + len[ST_DEC_Q];
        size_t ni, nq;
        if (cfg.sync) {
            ni = sync_process(&si, out[ST_MIX_I] + start, ph, b, di);
            nq = sync_process(&sq, out[ST_MIX_Q] + start, ph, b, dq);
        } else {
            ni = boxcar_process(&bi, out[ST_MIX_I] + start, b, di);
            nq = boxcar_process(&bq, out[ST_MIX_Q] + start, b, dq);
        }
        iir_process(&fi, di, ni, out[ST_X] + len[ST_X]);
        iir_process(&fq, dq, nq, out[ST_Y] + len[ST_Y]);
        len[ST_DEC_I] += ni;
        len[ST_X] += ni;
        len[ST_DEC_Q] += nq;
        len[ST_Y] += nq;
    }
    len[ST_X_IN] = len[ST_MIX_I] = len[ST_MIX_Q] = n;

    printf("%-13s M=%-2lu sync=%d order=%u |", vcase, (unsigned long)cfg.m,
           (int)cfg.sync, cfg.order);
    size_t total = 0;
    for (int s = 0; s < ST_COUNT; s++) {
        size_t ne;
        int32_t *exp = vec_read(vcase, STAGES[s], &ne);
        size_t bad = count_mismatch(vcase, STAGES[s], out[s], len[s], exp, ne);
        printf(" %s %lu/%lu", STAGES[s], (unsigned long)bad, (unsigned long)ne);
        total += bad;
        CHECK(ne > 0u);
        CHECK(bad == 0u);
        free(exp);
        free(out[s]);
    }
    printf(" | mismatches %lu\n", (unsigned long)total);
    free(adc);
    free(phs);
    free(sn);
    free(cs);
}

int main(void)
{
    for (size_t i = 0; i < sizeof CASES / sizeof CASES[0]; i++) {
        run_case(CASES[i]);
    }
    return TEST_SUMMARY();
}
