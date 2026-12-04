/*
 * test_lockin.c - two-channel lock-in engine (lockin.c): configuration checks,
 * bit-exact X/Y against every pipeline case in sim/vectors when driven in
 * B = 64 blocks like the ISR, channel independence, and the seqlock snapshot.
 */
#include <string.h>

#include "test.h"
#include "vectors.h"
#include "lockin.h"

#define BLOCK 64u

static const char *const CASES[] = {
    "basic_1k", "sync_1030", "harm2_order4", "clip_edge", "q31_edges",
};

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

static lockin_cfg_t read_cfg(const char *vcase)
{
    char *t = read_text(vcase);
    lockin_cfg_t c;
    c.delta = (uint32_t)strtoul(json_value(t, "delta"), NULL, 10);
    c.harm = (uint32_t)strtoul(json_value(t, "harmonic"), NULL, 10);
    c.m = (uint32_t)strtoul(json_value(t, "m"), NULL, 10);
    c.order = (uint32_t)strtoul(json_value(t, "order"), NULL, 10);
    c.alpha = (int32_t)strtol(json_value(t, "alpha_q31"), NULL, 10);
    c.sync = strncmp(json_value(t, "sync"), "true", 4) == 0;
    c.lag = 1u;
    free(t);
    return c;
}

static void run_case(const char *vcase)
{
    lockin_cfg_t cfg = read_cfg(vcase);
    CHECK_EQ_U32(lockin_cfg_check(&cfg), LOCKIN_CFG_OK);

    size_t n, n2, nx, ny;
    int32_t *adc = vec_read(vcase, "adc", &n);
    int32_t *phs = vec_read(vcase, "phase", &n2);
    CHECK(n2 == n);
    int32_t *sn = vec_read(vcase, "sin", &n2);
    CHECK(n2 == n);
    int32_t *cs = vec_read(vcase, "cos", &n2);
    CHECK(n2 == n);
    int32_t *ex = vec_read(vcase, "x", &nx);
    int32_t *ey = vec_read(vcase, "y", &ny);
    CHECK(nx == ny);

    lockin_t l;
    CHECK(lockin_init(&l, &cfg));
    size_t bad = 0, checked = 0;
    for (size_t start = 0; start < n; start += BLOCK) {
        size_t b = (n - start) < BLOCK ? (n - start) : BLOCK;
        uint16_t a1[BLOCK], a2[BLOCK];
        uint32_t ph[BLOCK];
        for (size_t k = 0; k < b; k++) {
            a1[k] = (uint16_t)adc[start + k];
            a2[k] = 2048u;                  /* CH2 silent: must stay exactly 0 */
            ph[k] = (uint32_t)phs[start + k];
        }
        size_t nd = lockin_process(&l, a1, a2, ph, sn + start, cs + start, b);
        if (nd != 0u) {
            size_t i = l.n_out - 1u;
            CHECK(i < nx);
            if (i < nx) {
                checked++;
                bad += (l.out[0] != ex[i]) + (l.out[1] != ey[i]);
            }
            CHECK(l.out[2] == 0 && l.out[3] == 0);
        }
    }
    CHECK_EQ_U32(l.n_out, (uint32_t)nx);
    CHECK(bad == 0u);
    printf("%-13s outputs %lu, block snapshots checked %lu, mismatches %lu\n", vcase,
           (unsigned long)l.n_out, (unsigned long)checked, (unsigned long)bad);

    /* Both channels fed the same signal give identical results. */
    CHECK(lockin_init(&l, &cfg));
    for (size_t start = 0; start < n; start += BLOCK) {
        size_t b = (n - start) < BLOCK ? (n - start) : BLOCK;
        uint16_t a1[BLOCK];
        uint32_t ph[BLOCK];
        for (size_t k = 0; k < b; k++) {
            a1[k] = (uint16_t)adc[start + k];
            ph[k] = (uint32_t)phs[start + k];
        }
        (void)lockin_process(&l, a1, a1, ph, sn + start, cs + start, b);
    }
    CHECK(l.out[0] == ex[nx - 1u] && l.out[1] == ey[ny - 1u]);
    CHECK(l.out[2] == l.out[0] && l.out[3] == l.out[1]);

    free(adc); free(phs); free(sn); free(cs); free(ex); free(ey);
}

static void test_cfg(void)
{
    const lockin_cfg_t ok = { .delta = 42949673u, .harm = 1u, .m = 16u, .sync = false,
                              .alpha = 1000, .order = 2u, .lag = 1u };
    lockin_cfg_t c = ok;
    CHECK_EQ_U32(lockin_cfg_check(&c), LOCKIN_CFG_OK);
    CHECK_EQ_U32(lockin_cfg_check(NULL), LOCKIN_CFG_BAD_DELTA);
    c.delta = 0u;              CHECK_EQ_U32(lockin_cfg_check(&c), LOCKIN_CFG_BAD_DELTA);
    c.delta = 0x80000000u;     CHECK_EQ_U32(lockin_cfg_check(&c), LOCKIN_CFG_BAD_DELTA);
    c.delta = 0x7FFFFFFFu;     CHECK_EQ_U32(lockin_cfg_check(&c), LOCKIN_CFG_OK);
    c = ok; c.harm = 0u;       CHECK_EQ_U32(lockin_cfg_check(&c), LOCKIN_CFG_BAD_HARM);
    c.harm = 64u;              CHECK_EQ_U32(lockin_cfg_check(&c), LOCKIN_CFG_BAD_HARM);
    c.harm = 49u;              CHECK_EQ_U32(lockin_cfg_check(&c), LOCKIN_CFG_OK);  /* 49 kHz */
    c.harm = 50u;              CHECK_EQ_U32(lockin_cfg_check(&c), LOCKIN_CFG_BAD_HARM); /* 50 kHz */
    c = ok;
    const uint32_t ms_bad[] = { 0u, 3u, 12u, 128u, 65u };
    for (size_t i = 0; i < sizeof ms_bad / sizeof ms_bad[0]; i++) {
        c.m = ms_bad[i];
        CHECK_EQ_U32(lockin_cfg_check(&c), LOCKIN_CFG_BAD_M);
    }
    for (uint32_t m = 1u; m <= 64u; m <<= 1) {
        c.m = m;
        CHECK_EQ_U32(lockin_cfg_check(&c), LOCKIN_CFG_OK);
    }
    /* Sync: f <= fs/50 <=> delta <= 2^32/50 = 85899345.92. M is ignored. */
    c = ok; c.sync = true; c.m = 0u;
    c.delta = 85899345u;       CHECK_EQ_U32(lockin_cfg_check(&c), LOCKIN_CFG_OK);
    c.delta = 85899346u;       CHECK_EQ_U32(lockin_cfg_check(&c), LOCKIN_CFG_BAD_SYNC);
    c = ok; c.alpha = 0;       CHECK_EQ_U32(lockin_cfg_check(&c), LOCKIN_CFG_BAD_ALPHA);
    c.alpha = -5;              CHECK_EQ_U32(lockin_cfg_check(&c), LOCKIN_CFG_BAD_ALPHA);
    c.alpha = INT32_MAX;       CHECK_EQ_U32(lockin_cfg_check(&c), LOCKIN_CFG_OK);
    c = ok; c.order = 0u;      CHECK_EQ_U32(lockin_cfg_check(&c), LOCKIN_CFG_BAD_ORDER);
    c.order = 5u;              CHECK_EQ_U32(lockin_cfg_check(&c), LOCKIN_CFG_BAD_ORDER);
    c.order = 4u;              CHECK_EQ_U32(lockin_cfg_check(&c), LOCKIN_CFG_OK);
    c = ok; c.lag = 2u;        CHECK_EQ_U32(lockin_cfg_check(&c), LOCKIN_CFG_BAD_LAG);
    c.lag = 0u;                CHECK_EQ_U32(lockin_cfg_check(&c), LOCKIN_CFG_OK);
    for (int e = LOCKIN_CFG_OK; e <= LOCKIN_CFG_BAD_LAG; e++) {
        CHECK(strcmp(lockin_cfg_err_str((lockin_cfg_err_t)e), "?") != 0);
    }
    lockin_t l;
    c = ok; c.order = 9u;
    CHECK(!lockin_init(&l, &c));
}

static void test_snapshot(void)
{
    lockin_snap_t s;
    lockin_snap_val_t v;
    lockin_snap_reset(&s, 7u);
    CHECK(lockin_snap_read(&s, &v, 1u));
    CHECK(v.gen == 7u && v.n_out == 0u && v.xy[0] == 0);
    const int32_t xy[4] = { 1, -2, INT32_MAX, INT32_MIN };
    lockin_snap_write(&s, xy, 42u);
    CHECK((s.seq & 1u) == 0u && s.seq == 2u);
    CHECK(lockin_snap_read(&s, &v, 1u));
    CHECK(v.n_out == 42u && v.gen == 7u);
    CHECK(memcmp(v.xy, xy, sizeof xy) == 0);
    /* A writer caught mid-update (odd seq) makes the reader give up. */
    s.seq = 3u;
    CHECK(!lockin_snap_read(&s, &v, 4u));
}

int main(void)
{
    test_cfg();
    test_snapshot();
    for (size_t i = 0; i < sizeof CASES / sizeof CASES[0]; i++) {
        run_case(CASES[i]);
    }
    return TEST_SUMMARY();
}
