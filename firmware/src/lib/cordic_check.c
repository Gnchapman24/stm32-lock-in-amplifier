/*
 * cordic_check.c - see cordic_check.h
 */
#include "cordic_check.h"
#include "dac_map.h"
#include "nco.h"

/* 32 exact Q31 (sin, cos) pairs exported from sim/lockin/nco.py::sincos_q31:
 *   - 4 cardinal axes (0, +pi/2, -pi, -pi/2; matches sim/vectors/q31_edges)
 *   - 4 diagonal octant midpoints (+-pi/4, +-3*pi/4)
 *   - 6 1-LSB boundary neighbours around 0, +pi/2, +-pi
 *   - samples from basic_1k (42949673, 85899346) and clip_edge (2654435769)
 *   - 15 golden-ratio steps (k * 0x9E3779B9) spanning all 8 octants. */
static const cordic_ref_point_t k_ref_table[] = {
    { 0x00000000u,           0,  2147483647 },
    { 0x00000001u,           3,  2147483647 },
    { 0x20000000u,  1518500250,  1518500250 },
    { 0x3FFFFFFFu,  2147483647,           3 },
    { 0x40000000u,  2147483647,           0 },
    { 0x40000001u,  2147483647,          -3 },
    { 0x60000000u,  1518500250, -1518500250 },
    { 0x7FFFFFFFu,           3,   INT32_MIN },
    { 0x80000000u,           0,   INT32_MIN },
    { 0x80000001u,          -3,   INT32_MIN },
    { 0xA0000000u, -1518500250, -1518500250 },
    { 0xC0000000u,   INT32_MIN,           0 },
    { 0xE0000000u, -1518500250,  1518500250 },
    { 0xFFFFFFFFu,          -3,  2147483647 },
    { 0x028F5C29u,   134841614,  2143246080 },
    { 0x051EB852u,   269151070,  2130550098 },
    { 0x9E3779B9u, -1450604360, -1583487609 },
    { 0x3C6EF372u,  2139261021,   187745317 },
    { 0xDAA66D2Bu, -1704244639,  1306612501 },
    { 0x78DDE6E4u,   374052896, -2114656107 },
    { 0x1715609Du,  1152614710,  1811950703 },
    { 0xB54CDA56u, -2073857328,  -557496009 },
    { 0x5384540Fu,  1905780995,  -989790289 },
    { 0xF1BBCDC8u,  -736669862,  2017177120 },
    { 0x8FF34781u,  -819386135, -1985016972 },
    { 0x2E2AC13Au,  1945049533,   910202358 },
    { 0xCC623AF3u, -2049051851,   642707189 },
    { 0x6A99B4ACu,  1076764598, -1858026916 },
    { 0x08D12E65u,   461106443,  2097395258 },
    { 0xA708A81Eu, -1756775679, -1235081062 },
    { 0x454021D7u,  2129676982,  -275974582 },
    { 0xE3779B90u, -1383939377,  1642071198 },
};

#define REF_TABLE_LEN  (sizeof k_ref_table / sizeof k_ref_table[0])

static inline uint32_t abs_diff_i32(int32_t a, int32_t b)
{
    int64_t d = (int64_t)a - (int64_t)b;
    return (uint32_t)(d < 0 ? -d : d);
}

static inline int32_t neg_sat_i32(int32_t x)
{
    return (x == INT32_MIN) ? INT32_MAX : -x;
}

const cordic_ref_point_t *cordic_ref_table(size_t *count_out)
{
    if (count_out != NULL) {
        *count_out = REF_TABLE_LEN;
    }
    return k_ref_table;
}

bool cordic_check_run(cordic_sincos_fn fn, cordic_report_t *out)
{
    if (fn == NULL || out == NULL) {
        return false;
    }

    uint32_t max_ref  = 0u;
    uint32_t max_dac  = 0u;
    uint32_t max_quad = 0u;
    uint32_t max_norm = 0u;

    /* 1. Direct check against the 32 exact Q31 reference points and DAC codes. */
    for (size_t i = 0u; i < REF_TABLE_LEN; i++) {
        int32_t s = 0, c = 0;
        fn(nco_to_cordic_angle(k_ref_table[i].phase), &s, &c);

        uint32_t es = abs_diff_i32(s, k_ref_table[i].sin_q31);
        uint32_t ec = abs_diff_i32(c, k_ref_table[i].cos_q31);
        if (es > max_ref) { max_ref = es; }
        if (ec > max_ref) { max_ref = ec; }

        uint16_t got_code = dac_code_from_sin(s, DAC_AMP);
        uint16_t exp_code = dac_code_from_sin(k_ref_table[i].sin_q31, DAC_AMP);
        uint32_t ed = (got_code >= exp_code)
                    ? (uint32_t)(got_code - exp_code)
                    : (uint32_t)(exp_code - got_code);
        if (ed > max_dac) { max_dac = ed; }
    }

    /* 2. Full-circle sweep across CORDIC_SWEEP_COUNT = 4096 uniform angles:
     *    - quadrature shift: sin(p + pi/2) == cos(p), cos(p + pi/2) == -sin(p)
     *    - unit circle:      sin^2 + cos^2 == 1.0 (2^62 in Q62). */
    _Static_assert((4294967296ULL % CORDIC_SWEEP_COUNT) == 0ULL,
                   "CORDIC_SWEEP_COUNT must divide 2^32");
    const uint32_t step = (uint32_t)(4294967296ULL / CORDIC_SWEEP_COUNT);
    const int64_t  unit_q62 = INT64_C(1) << 62;

    for (uint32_t i = 0u; i < CORDIC_SWEEP_COUNT; i++) {
        uint32_t p = i * step;
        int32_t s = 0, c = 0, sq = 0, cq = 0;
        fn(nco_to_cordic_angle(p), &s, &c);
        fn(nco_to_cordic_angle(p + (1u << 30)), &sq, &cq);

        uint32_t qs = abs_diff_i32(sq, c);
        uint32_t qc = abs_diff_i32(cq, neg_sat_i32(s));
        if (qs > max_quad) { max_quad = qs; }
        if (qc > max_quad) { max_quad = qc; }

        int64_t r2 = (int64_t)s * (int64_t)s + (int64_t)c * (int64_t)c;
        int64_t nd = r2 - unit_q62;
        if (nd < 0) { nd = -nd; }
        uint32_t ne = (uint32_t)((nd + (INT64_C(1) << 30)) >> 31);
        if (ne > max_norm) { max_norm = ne; }
    }

    out->ref_count         = (uint32_t)REF_TABLE_LEN;
    out->sweep_count       = CORDIC_SWEEP_COUNT;
    out->max_ref_err_q31   = max_ref;
    out->max_quad_err_q31  = max_quad;
    out->max_norm_err_q31  = max_norm;
    out->max_dac_err_codes = max_dac;
    out->ok = (max_ref  <= CORDIC_MAX_ERR_Q31)
           && (max_quad <= 2u * CORDIC_MAX_ERR_Q31 + 2u)
           && (max_norm <= 3u * CORDIC_MAX_ERR_Q31)
           && (max_dac  <= CORDIC_MAX_DAC_CODE_ERR);
    return out->ok;
}
