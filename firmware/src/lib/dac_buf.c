/*
 * dac_buf.c - see dac_buf.h
 */
#include "dac_buf.h"
#include "dac_map.h"

bool dac_b4_k_to_delta(uint32_t k, uint32_t *delta_out)
{
    if (delta_out == NULL || k < DAC_B4_K_MIN || k > DAC_B4_K_MAX) {
        return false;
    }
    *delta_out = k * DAC_B4_DELTA_UNIT;
    return true;
}

bool dac_b4_delta_ok(uint32_t delta)
{
    /* Strictly between DC (0) and Nyquist (2^31), and periodic in 128 samples. */
    return delta != 0u
        && delta < (UINT32_C(1) << 31)
        && nco_is_periodic(delta, DAC_BUF_LEN);
}

uint32_t dac_b4_nearest_k(uint32_t freq_hz, uint32_t fs_hz)
{
    if (fs_hz == 0u) {
        return 0u;
    }
    /* Round freq_hz * 128 / fs_hz half up, then clamp to [1, 63]. */
    uint64_t num = (uint64_t)freq_hz * DAC_BUF_LEN + (fs_hz / 2u);
    uint64_t k   = num / fs_hz;
    if (k < DAC_B4_K_MIN) { k = DAC_B4_K_MIN; }
    if (k > DAC_B4_K_MAX) { k = DAC_B4_K_MAX; }
    return (uint32_t)k;
}

uint32_t dac_b4_freq_centihz(uint32_t k, uint32_t fs_hz)
{
    return (uint32_t)(((uint64_t)k * fs_hz * 100u + (DAC_BUF_LEN / 2u)) / DAC_BUF_LEN);
}

bool dac_buf_fill(uint16_t *buf, size_t len, nco_t *nco, int32_t amp, dac_sin_fn sin_fn)
{
    if (nco == NULL || sin_fn == NULL || !dac_amp_ok(amp)) {
        return false;
    }
    if (len == 0u) {
        return true;
    }
    if (buf == NULL) {
        return false;
    }

    for (size_t i = 0u; i < len; i++) {
        uint32_t phase = nco_next(nco);
        int32_t  s     = sin_fn(nco_to_cordic_angle(phase));
        buf[i]         = dac_code_from_sin(s, amp);
    }
    return true;
}

bool dac_b4_preload(uint16_t buf[DAC_BUF_LEN], uint32_t delta, uint32_t phase0,
                    int32_t amp, dac_sin_fn sin_fn)
{
    if (buf == NULL || !dac_b4_delta_ok(delta) || !dac_amp_ok(amp) || sin_fn == NULL) {
        return false;
    }
    nco_t n;
    nco_init(&n, delta, phase0);
    return dac_buf_fill(buf, DAC_BUF_LEN, &n, amp, sin_fn);
}
