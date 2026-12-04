/*
 * lockin_app.c - see lockin_app.h
 */
#include "lockin_app.h"
#include "adc_in.h"
#include "dac_map.h"
#include "lockin.h"
#include "meas.h"
#include "parse.h"
#include "sample_clock.h"
#include "telemetry.h"
#include "tick.h"

#include <stdbool.h>
#include <stdint.h>

#define REF_WAIT_MS   20u     /* > 2 blocks of 640 us */
#define REF_PART_LEN  16u     /* samples per "ref?" reply, keeps the TX ring happy */

static uint32_t s_f_mhz = 1000000u;    /* 1 kHz until "freq" sets it */
static int32_t  s_amp   = DAC_AMP;
static adc_in_ref_block_t s_ref;
static bool     s_ref_valid;

static uint32_t delta_from_mhz(uint32_t f_mhz)
{
    uint64_t fs_mhz = (uint64_t)sample_clock_expected_hz() * 1000u;
    if (fs_mhz == 0u || f_mhz >= fs_mhz) {          /* also keeps f << 32 in range */
        return 0u;
    }
    return (uint32_t)((((uint64_t)f_mhz << 32) + fs_mhz / 2u) / fs_mhz);
}

/* Actual frequency of a running delta in mHz (rounded). */
static uint32_t mhz_from_delta(uint32_t delta)
{
    uint64_t fs_mhz = (uint64_t)sample_clock_expected_hz() * 1000u;
    return (uint32_t)(((uint64_t)delta * fs_mhz + (UINT64_C(1) << 31)) >> 32);
}

static void print_cfg(void)
{
    lockin_cfg_t c;
    bool active = false;
    adc_in_lockin_get(&c, &active);
    /* Running: report what runs (sampling may have been started by "adc" or
     * "capture"). Stopped: the configuration "freq" will start. */
    uint32_t f_mhz = active ? mhz_from_delta(c.delta) : s_f_mhz;
    if (!active) {
        c.delta = delta_from_mhz(s_f_mhz);
    }
    lockin_cfg_err_t e = lockin_cfg_check(&c);
    tlm_printf("lockin %s f=%lu.%03lu delta=0x%08lX amp=%ld harm=%lu decim=%lu sync=%u "
               "alpha=%ld order=%lu reflag=%lu cfg=%s\n",
               active ? "running" : "stopped",
               (unsigned long)(f_mhz / 1000u), (unsigned long)(f_mhz % 1000u),
               (unsigned long)c.delta, (long)s_amp, (unsigned long)c.harm,
               (unsigned long)c.m, c.sync ? 1u : 0u, (long)c.alpha,
               (unsigned long)c.order, (unsigned long)c.lag,
               e == LOCKIN_CFG_OK ? "ok" : lockin_cfg_err_str(e));
}

/* Validate cfg at the current frequency, store it, and restart if running. */
static bool apply(lockin_cfg_t *c, uint32_t f_mhz, int32_t amp, bool start)
{
    c->delta = delta_from_mhz(f_mhz);
    lockin_cfg_err_t e = lockin_cfg_check(c);
    if (e != LOCKIN_CFG_OK) {
        tlm_printf("error: %s\n", lockin_cfg_err_str(e));
        return false;
    }
    bool run = start || adc_in_running();
    if (run) {
        adc_in_stop();
    }
    (void)adc_in_lockin_set(c);
    s_f_mhz = f_mhz;
    s_amp = amp;
    s_ref_valid = false;
    if (run && !adc_in_start(c->delta, amp)) {
        tlm_printf("error: start failed\n");
        return false;
    }
    return true;
}

static void get_cfg(lockin_cfg_t *c)
{
    adc_in_lockin_get(c, NULL);
}

void lockin_app_cmd_freq(int argc, char **argv)
{
    if (argc >= 2) {
        if (argv[1][0] == 's') {                       /* "freq stop" */
            adc_in_stop();
        } else {
            uint32_t f = 0u;
            int32_t amp = s_amp;
            if (!parse_milli(argv[1], &f) || f == 0u) {
                tlm_printf("error: bad frequency '%s' (Hz, up to 3 decimals)\n", argv[1]);
                return;
            }
            if (argc >= 3) {
                uint32_t a = 0u;
                if (!parse_u32(argv[2], &a) || a > DAC_CODE_MAX || !dac_amp_ok((int32_t)a)) {
                    tlm_printf("error: bad amplitude '%s' (0..%d codes)\n", argv[2],
                               DAC_CODE_MAX - DAC_MID);
                    return;
                }
                amp = (int32_t)a;
            }
            lockin_cfg_t c;
            get_cfg(&c);
            if (!apply(&c, f, amp, true)) {
                return;
            }
        }
    }
    print_cfg();
}

/* Shared body of the single-integer setters. */
static void set_u32(int argc, char **argv, const char *usage, uint32_t *field_of_copy,
                    lockin_cfg_t *c)
{
    uint32_t v = 0u;
    if (argc < 2) {
        print_cfg();
        return;
    }
    if (!parse_u32(argv[1], &v)) {
        tlm_printf("usage: %s\n", usage);
        return;
    }
    *field_of_copy = v;
    if (apply(c, s_f_mhz, s_amp, false)) {
        print_cfg();
    }
}

void lockin_app_cmd_harm(int argc, char **argv)
{
    lockin_cfg_t c;
    get_cfg(&c);
    set_u32(argc, argv, "harm <k>", &c.harm, &c);
}

void lockin_app_cmd_decim(int argc, char **argv)
{
    lockin_cfg_t c;
    get_cfg(&c);
    set_u32(argc, argv, "decim <1|2|4|...|64>", &c.m, &c);
}

void lockin_app_cmd_order(int argc, char **argv)
{
    lockin_cfg_t c;
    get_cfg(&c);
    set_u32(argc, argv, "order <1..4>", &c.order, &c);
}

void lockin_app_cmd_reflag(int argc, char **argv)
{
    lockin_cfg_t c;
    get_cfg(&c);
    set_u32(argc, argv, "reflag <0|1>", &c.lag, &c);
}

void lockin_app_cmd_alpha(int argc, char **argv)
{
    lockin_cfg_t c;
    get_cfg(&c);
    uint32_t v = 0u;
    if (argc < 2) {
        print_cfg();
        return;
    }
    if (!parse_u32(argv[1], &v) || v > (uint32_t)INT32_MAX) {
        tlm_printf("usage: alpha <alpha_q31 1..2147483647>\n");
        return;
    }
    c.alpha = (int32_t)v;
    if (apply(&c, s_f_mhz, s_amp, false)) {
        print_cfg();
    }
}

void lockin_app_cmd_sync(int argc, char **argv)
{
    lockin_cfg_t c;
    get_cfg(&c);
    bool on = false;
    if (argc < 2) {
        print_cfg();
        return;
    }
    if (!parse_bool(argv[1], &on)) {
        tlm_printf("usage: sync <on|off>\n");
        return;
    }
    c.sync = on;
    if (apply(&c, s_f_mhz, s_amp, false)) {
        print_cfg();
    }
}

static void put_polar(const char *name, int32_t x, int32_t y)
{
    meas_polar_t p;
    meas_polar(x, y, MEAS_VREF_V, &p);
    char r[16], v[16], th[16];
    (void)meas_fmt_fixed(r, sizeof r, p.r_q31, 0u);
    (void)meas_fmt_fixed(v, sizeof v, p.vrms, 6u);
    (void)meas_fmt_fixed(th, sizeof th, meas_rad_to_deg(p.theta_rad), 4u);
    tlm_printf("%s R=%s Vrms=%s theta_deg=%s\n", name, r, v, th);
}

void lockin_app_cmd_meas(int argc, char **argv)
{
    (void)argc; (void)argv;
    lockin_cfg_t c;
    bool active = false;
    adc_in_lockin_get(&c, &active);
    lockin_snap_val_t s;
    if (!active) {
        tlm_printf("meas run=0\n");
        return;
    }
    if (!adc_in_lockin_read(&s)) {
        tlm_printf("error: snapshot busy\n");
        return;
    }
    uint32_t f_mhz = mhz_from_delta(c.delta);
    tlm_printf("meas run=1 n=%lu gen=%lu f=%lu.%03lu harm=%lu X1=%ld Y1=%ld X2=%ld Y2=%ld\n",
               (unsigned long)s.n_out, (unsigned long)s.gen,
               (unsigned long)(f_mhz / 1000u), (unsigned long)(f_mhz % 1000u),
               (unsigned long)c.harm, (long)s.xy[0], (long)s.xy[1], (long)s.xy[2],
               (long)s.xy[3]);
    put_polar("ch1", s.xy[0], s.xy[1]);
    put_polar("ch2", s.xy[2], s.xy[3]);
    meas_ratio_t h;
    bool ok = meas_ratio(s.xy[0], s.xy[1], s.xy[2], s.xy[3], &h);
    char mag[16], deg[16], re[16], im[16];
    (void)meas_fmt_fixed(mag, sizeof mag, h.mag, 6u);
    (void)meas_fmt_fixed(deg, sizeof deg, meas_rad_to_deg(h.phase_rad), 4u);
    (void)meas_fmt_fixed(re, sizeof re, h.re, 6u);
    (void)meas_fmt_fixed(im, sizeof im, h.im, 6u);
    tlm_printf("H ok=%u mag=%s deg=%s re=%s im=%s\n", ok ? 1u : 0u, mag, deg, re, im);
}

void lockin_app_cmd_ref(int argc, char **argv)
{
    uint32_t part = 0u;
    if (argc >= 2 && (!parse_u32(argv[1], &part) || part >= 64u / REF_PART_LEN)) {
        tlm_printf("usage: ref? [0..3]\n");
        return;
    }
    if (part == 0u) {
        s_ref_valid = false;
        if (!adc_in_ref_arm()) {
            tlm_printf("error: lock-in not running\n");
            return;
        }
        uint32_t t0 = millis();
        while (!adc_in_ref_done(&s_ref)) {
            if ((millis() - t0) > REF_WAIT_MS) {
                tlm_printf("error: reference latch timeout\n");
                return;
            }
        }
        s_ref_valid = true;
    }
    if (!s_ref_valid) {
        tlm_printf("error: no latched block (run 'ref?' first)\n");
        return;
    }
    lockin_cfg_t c;
    adc_in_lockin_get(&c, NULL);
    tlm_printf("ref n0=%lu part=%lu harm=%lu lag=%lu delta=%lu\n",
               (unsigned long)s_ref.n0, (unsigned long)part, (unsigned long)c.harm,
               (unsigned long)c.lag, (unsigned long)c.delta);
    for (uint32_t i = part * REF_PART_LEN; i < (part + 1u) * REF_PART_LEN; i++) {
        tlm_printf("%lu %lu %ld %ld\n", (unsigned long)i, (unsigned long)s_ref.phase[i],
                   (long)s_ref.sin_q31[i], (long)s_ref.cos_q31[i]);
    }
}
