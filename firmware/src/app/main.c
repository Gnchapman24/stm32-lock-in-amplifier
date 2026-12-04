/*
 * main.c - boot sequence and the Machine-on-Tether device table.
 *
 * Phase 1, stage A: clock, tick, serial console and heartbeat. The sampling
 * chain (TIM2, DAC, ADC, DMA) and burst capture are added as further devices
 * in later stages.
 */
#include "adc_in.h"
#include "capture.h"
#include "board.h"
#include "clock.h"
#include "cordic.h"
#include "cordic_check.h"
#include "dac_buf.h"
#include "dac_map.h"
#include "dac_out.h"
#include "fault.h"
#include "gpio.h"
#include "lockin_app.h"
#include "parse.h"
#include "tick.h"
#include "sample_clock.h"
#include "serial_port.h"
#include "mot.h"
#include "telemetry.h"
#include "fw_version.h"

#ifndef FW_VERSION
#define FW_VERSION "unknown"
#endif

/* Clock source, chosen at build time (CMake option LOCKIN_USE_HSE, D19). */
#if defined(LOCKIN_USE_HSE) && LOCKIN_USE_HSE
#define CLOCK_SOURCE CLOCK_SRC_HSE
#else
#define CLOCK_SOURCE CLOCK_SRC_HSI
#endif

#define CONSOLE_BAUD        921600u     /* D18, D34 */
#define STATUS_PERIOD_MS    1000u

/* ------------------------------------------------------------------------ *
 *  Heartbeat: LD2 blinks slowly when all is well, fast if something at boot
 *  went wrong (clock not at 170 MHz, or a fault before the last reset).
 * ------------------------------------------------------------------------ */
#define BLINK_OK_MS     500u
#define BLINK_ERR_MS    100u

static uint32_t s_blink_ms;
static uint32_t s_blink_next;

static void heartbeat_init(void)
{
    clock_err_t ce = clock_status()->err;
    bool trouble = (ce != CLOCK_OK && ce != CLOCK_HELD_BY_BUILD) || (fault_last() != NULL);
    s_blink_ms   = trouble ? BLINK_ERR_MS : BLINK_OK_MS;
    s_blink_next = millis();
}

static void heartbeat_poll(void)
{
    uint32_t now = millis();
    if ((int32_t)(now - s_blink_next) >= 0) {
        s_blink_next += s_blink_ms;
        led_set(!led_get());
    }
}

/* ------------------------------------------------------------------------ *
 *  Console commands
 * ------------------------------------------------------------------------ */

/* SCPI-style identification: manufacturer, model, serial number, firmware. */
static void cmd_idn(int argc, char **argv)
{
    (void)argc; (void)argv;
    const volatile uint32_t *uid = (const volatile uint32_t *)UID_BASE;   /* 96-bit unique ID */
    tlm_printf("stm32-lock-in-amplifier,NUCLEO-G474RE,%08lX%08lX%08lX,%s\n",
               (unsigned long)uid[2], (unsigned long)uid[1], (unsigned long)uid[0],
               FW_VERSION);
}

static void cmd_clock(int argc, char **argv)
{
    (void)argc; (void)argv;
    const clock_status_t *c = clock_status();
    tlm_printf("sysclk=%lu Hz  requested=%s  pll_source=%s  status=%s\n",
               (unsigned long)SystemCoreClock,
               c->requested  == CLOCK_SRC_HSE ? "HSE" : "HSI",
               c->pll_source == CLOCK_SRC_HSE ? "HSE" : "HSI",
               clock_err_str(c->err));
    /* Raw read-back of the settings the 170 MHz switch depends on. */
    tlm_printf("RCC_CFGR=0x%08lX (SWS=%lu)  RCC_PLLCFGR=0x%08lX\n",
               (unsigned long)RCC->CFGR,
               (unsigned long)((RCC->CFGR & RCC_CFGR_SWS_Msk) >> RCC_CFGR_SWS_Pos),
               (unsigned long)RCC->PLLCFGR);
    tlm_printf("FLASH_ACR=0x%08lX (LATENCY=%lu WS)  PWR_CR5.R1MODE=%lu (0 = boost)\n",
               (unsigned long)FLASH->ACR,
               (unsigned long)(FLASH->ACR & FLASH_ACR_LATENCY_Msk),
               (unsigned long)((PWR->CR5 & PWR_CR5_R1MODE) ? 1u : 0u));
}

static void cmd_fault(int argc, char **argv)
{
    if (argc >= 2 && argv[1][0] == 't') {
        /* "fault test": deliberately crash, to check the whole path on real
         * hardware: handler, .noinit record surviving the reset, boot report,
         * fast blink and the HSI16 safe mode. UDF -> UsageFault, which is
         * disabled, so it escalates to HardFault (HFSR.FORCED set). */
        tlm_printf("faulting now...\n");
        serial_flush();
        __builtin_trap();
    }
    tlm_printf("reset cause: %s\n", fault_reset_cause());
    const fault_record_t *f = fault_last();
    if (f == NULL) {
        tlm_printf("no fault recorded before the last reset\n");
        return;
    }
    tlm_printf("hard fault: pc=0x%08lX lr=0x%08lX xpsr=0x%08lX\n",
               (unsigned long)f->pc, (unsigned long)f->lr, (unsigned long)f->xpsr);
    tlm_printf("  cfsr=0x%08lX hfsr=0x%08lX bfar=0x%08lX mmfar=0x%08lX\n",
               (unsigned long)f->cfsr, (unsigned long)f->hfsr,
               (unsigned long)f->bfar, (unsigned long)f->mmfar);
}

static void cmd_loop(int argc, char **argv)
{
    (void)argv;
    const mot_stats_t *m = mot_stats();
    uint32_t cyc_per_us = SystemCoreClock / 1000000u;
    tlm_printf("main loop: passes=%lu  longest pass=%lu cycles (%lu us)\n",
               (unsigned long)m->passes, (unsigned long)m->max_pass_cyc,
               (unsigned long)(m->max_pass_cyc / cyc_per_us));
    if (argc >= 2) {
        mot_reset_max();
        tlm_printf("longest pass reset\n");
    }
}

static void cmd_reset(int argc, char **argv)
{
    (void)argc; (void)argv;
    tlm_printf("resetting...\n");
    serial_flush();                    /* let the message leave before we go */
    NVIC_SystemReset();
}

/* sample [start|stop]: run or stop the TIM2 sample clock (D27). Bring-up only:
 * the boot sequence never starts it. */
static void cmd_sample(int argc, char **argv)
{
    /* Third letter tells them apart: "sta" for start, "sto" for stop. */
    if (argc >= 2 && argv[1][0] == 's' && argv[1][1] == 't' && argv[1][2] == 'a') {
        sample_clock_start();
    } else if (argc >= 2 && argv[1][0] == 's' && argv[1][1] == 't' && argv[1][2] == 'o') {
        sample_clock_stop();
    }
    tlm_printf("sample clock %s: f_s=%lu Hz (design %lu Hz; check PB10 with a frequency counter)\n",
               sample_clock_running() ? "running" : "stopped",
               (unsigned long)sample_clock_expected_hz(), (unsigned long)FS_HZ);
    tlm_printf("TIM2 PSC=%lu ARR=%lu CCR2=%lu CCR3=%lu CR1=0x%04lX\n",
               (unsigned long)SAMPLE_TIM->PSC, (unsigned long)SAMPLE_TIM->ARR,
               (unsigned long)SAMPLE_TIM->CCR2, (unsigned long)SAMPLE_TIM->CCR3,
               (unsigned long)SAMPLE_TIM->CR1);
}

/* cordic: run the q1.31 sin/cos hardware self-check across [-pi, pi) (D12, D30).
 * Refuses to touch CORDIC while sampling is active (D42 ownership rule). */
static void cmd_cordic(int argc, char **argv)
{
    (void)argc; (void)argv;
    if (sample_clock_running()) {
        tlm_printf("cordic busy: stop sampling first (D42)\n");
        return;
    }
    cordic_report_t r;
    uint32_t t0 = cycles();
    bool ok = cordic_check_run(cordic_sincos, &r);
    uint32_t dt = cycles() - t0;
    uint32_t calls = r.ref_count + 2u * r.sweep_count;

    tlm_printf("cordic %s: CSR=0x%08lX  calls=%lu  total=%lu cyc (%lu cyc/call)\n",
               ok ? "PASS" : "FAIL",
               (unsigned long)CORDIC->CSR,
               (unsigned long)calls,
               (unsigned long)dt,
               (unsigned long)(calls != 0u ? dt / calls : 0u));
    tlm_printf("  max_ref_err=%lu/%u LSB  max_quad_err=%lu LSB  max_norm_err=%lu LSB  max_dac_err=%lu/%u code\n",
               (unsigned long)r.max_ref_err_q31, (unsigned)CORDIC_MAX_ERR_Q31,
               (unsigned long)r.max_quad_err_q31,
               (unsigned long)r.max_norm_err_q31,
               (unsigned long)r.max_dac_err_codes, (unsigned)CORDIC_MAX_DAC_CODE_ERR);
}

static void print_dac_status(void)
{
    dac_out_status_t d;
    dac_out_get_status(&d);
    uint32_t fs  = sample_clock_expected_hz();
    uint32_t chz = dac_b4_freq_centihz(d.k, fs);

    tlm_printf("dac %s: k=%lu  f=%lu.%02lu Hz  delta=0x%08lX  amp=%ld codes\n",
               (d.streaming && sample_clock_running()) ? "running" :
               (d.streaming ? "armed (TIM2 stopped)" : "stopped"),
               (unsigned long)d.k,
               (unsigned long)(chz / 100u), (unsigned long)(chz % 100u),
               (unsigned long)d.delta, (long)d.amp);
    tlm_printf("DAC1 MCR=0x%08lX (HFSEL=%lu) CR=0x%08lX SR=0x%08lX (RDY=%u UDR=%u) DOR1=%u\n",
               (unsigned long)DAC1->MCR,
               (unsigned long)((DAC1->MCR & DAC_MCR_HFSEL_Msk) >> DAC_MCR_HFSEL_Pos),
               (unsigned long)DAC1->CR,
               (unsigned long)DAC1->SR,
               d.ready ? 1u : 0u, d.underrun ? 1u : 0u, (unsigned)d.dor);
    tlm_printf("DMA1_Ch2 CCR=0x%08lX CNDTR=%u TEIF2=%u\n",
               (unsigned long)DAC_DMA_CH->CCR, (unsigned)d.cndtr, d.dma_err ? 1u : 0u);
}

static void dac_run_self_check(void)
{
    if (sample_clock_running()) {
        tlm_printf("dac busy: stop sampling first\n");
        return;
    }
    if (!dac_out_start_periodic(3u, DAC_AMP)) {
        tlm_printf("dac check FAIL: start failed\n");
        return;
    }

    uint32_t hfsel = (DAC1->MCR & DAC_MCR_HFSEL_Msk) >> DAC_MCR_HFSEL_Pos;
    bool hfsel_ok = (SystemCoreClock > 160000000u) ? (hfsel == 2u) :
                    (SystemCoreClock >  80000000u) ? (hfsel == 1u) : (hfsel == 0u);

    /* Observe ~3 ms (~300 triggers at 100 kHz, >2 full 128-sample wraps). */
    uint32_t wait_cyc = 3u * (SystemCoreClock / 1000u);
    uint32_t t0 = cycles();
    uint16_t min_dor = 0xFFFFu, max_dor = 0u;
    uint16_t prev_cndtr = (uint16_t)DAC_DMA_CH->CNDTR;
    uint32_t cndtr_moves = 0u;
    bool bounds_ok = true;

    while ((cycles() - t0) < wait_cyc) {
        uint16_t dor   = (uint16_t)(DAC1->DOR1 & DAC_DOR1_DACC1DOR);
        uint16_t cndtr = (uint16_t)DAC_DMA_CH->CNDTR;
        if (dor < min_dor) { min_dor = dor; }
        if (dor > max_dor) { max_dor = dor; }
        if (dor < DAC_CODE_MIN || dor > DAC_CODE_MAX) { bounds_ok = false; }
        if (cndtr == 0u || cndtr > DAC_BUF_LEN)       { bounds_ok = false; }
        if (cndtr != prev_cndtr) {
            cndtr_moves++;
            prev_cndtr = cndtr;
        }
    }

    dac_out_status_t during;
    dac_out_get_status(&during);

    sample_clock_stop();
    dac_out_stop();
    uint16_t parked_dor = (uint16_t)(DAC1->DOR1 & DAC_DOR1_DACC1DOR);

    bool ok = hfsel_ok
           && during.ready
           && !during.underrun
           && !during.dma_err
           && bounds_ok
           && (cndtr_moves >= 64u)
           && (min_dor < (uint16_t)(DAC_MID - 1000))
           && (max_dor > (uint16_t)(DAC_MID + 1000))
           && (parked_dor == (uint16_t)DAC_MID);

    tlm_printf("dac check %s: HFSEL=%lu RDY=%u UDR=%u TEIF2=%u moves=%lu dor=%u..%u parked=%u\n",
               ok ? "PASS" : "FAIL",
               (unsigned long)hfsel,
               during.ready ? 1u : 0u, during.underrun ? 1u : 0u, during.dma_err ? 1u : 0u,
               (unsigned long)cndtr_moves,
               (unsigned)min_dor, (unsigned)max_dor, (unsigned)parked_dor);
}

/* dac [start [hz [amp]] | k <1..63> [amp] | stop | check]:
 * Stage B4 standalone buffered DAC excitation on PA4 (D25 note, D26, D30, D43). */
static void cmd_dac(int argc, char **argv)
{
    if (argc < 2) {
        print_dac_status();
        return;
    }
    if (argv[1][0] == 'c') {
        dac_run_self_check();
        return;
    }
    if (argv[1][0] == 's' && argv[1][1] == 't' && argv[1][2] == 'o') {
        sample_clock_stop();
        dac_out_stop();
        print_dac_status();
        return;
    }

    uint32_t k = 1u;
    int32_t  amp = DAC_AMP;
    int      amp_arg = 0;

    if (argv[1][0] == 's' && argv[1][1] == 't' && argv[1][2] == 'a') {
        if (argc >= 3) {
            uint32_t hz = 0u;
            if (!parse_u32(argv[2], &hz)) {
                tlm_printf("bad frequency '%s'\n", argv[2]);
                return;
            }
            k = dac_b4_nearest_k(hz, sample_clock_expected_hz());
        }
        amp_arg = 3;
    } else if (argv[1][0] == 'k' && argv[1][1] == '\0') {
        if (argc < 3 || !parse_u32(argv[2], &k) || k < DAC_B4_K_MIN || k > DAC_B4_K_MAX) {
            tlm_printf("usage: dac k <1..63> [amp]\n");
            return;
        }
        amp_arg = 3;
    } else {
        tlm_printf("usage: dac [start [hz [amp]] | k <1..63> [amp] | stop | check]\n");
        return;
    }

    if (argc > amp_arg) {
        uint32_t amp_u = 0u;
        if (!parse_u32(argv[amp_arg], &amp_u) || amp_u > DAC_CODE_MAX
            || !dac_amp_ok((int32_t)amp_u)) {
            tlm_printf("bad amplitude '%s' (allowed 0..%d codes)\n",
                       argv[amp_arg], DAC_CODE_MAX - DAC_MID);
            return;
        }
        amp = (int32_t)amp_u;
    }

    if (!dac_out_start_periodic(k, amp)) {
        tlm_printf("dac start failed\n");
        return;
    }
    print_dac_status();
}

static void print_adc_status(void)
{
    adc_in_stats_t a;
    adc_in_get_stats(&a);
    uint32_t cyc_per_us = SystemCoreClock / 1000000u;

    tlm_printf("adc %s: blocks=%lu  delta=0x%08lX  amp=%ld  isr=%lu..%lu cyc (max %lu us)\n",
               a.running ? "running" : "stopped",
               (unsigned long)a.blocks,
               (unsigned long)a.delta,
               (long)a.amp,
               (unsigned long)a.isr_min_cyc,
               (unsigned long)a.isr_max_cyc,
               (unsigned long)(cyc_per_us != 0u ? a.isr_max_cyc / cyc_per_us : 0u));
    tlm_printf("  d23: alt=%lu ovr=%lu cndtr=%lu dma=%lu udr=%lu\n",
               (unsigned long)a.alt_err,
               (unsigned long)a.adc_ovr,
               (unsigned long)a.cndtr_err,
               (unsigned long)a.dma_err,
               (unsigned long)a.dac_udr);
    tlm_printf("  ch1=%u..%u (last %u)  ch2=%u..%u (last %u)  max_diff=%u\n",
               (unsigned)a.ch1_min, (unsigned)a.ch1_max, (unsigned)a.last_ch1,
               (unsigned)a.ch2_min, (unsigned)a.ch2_max, (unsigned)a.last_ch2,
               (unsigned)a.max_ch_diff);
}

static uint32_t delta_from_hz(uint32_t hz, uint32_t fs)
{
    if (fs == 0u) {
        return 0u;
    }
    return (uint32_t)((((uint64_t)hz << 32) + (uint64_t)(fs / 2u)) / (uint64_t)fs);
}

static void adc_run_loopback_check(void)
{
    if (sample_clock_running()) {
        tlm_printf("adc busy: stop sampling first\n");
        return;
    }
    uint32_t delta = delta_from_hz(1000u, sample_clock_expected_hz());
    if (!adc_in_start(delta, DAC_AMP)) {
        tlm_printf("adc check FAIL: start failed\n");
        return;
    }

    /* Observe 50 ms (~78 blocks of 64 samples = 50 cycles of 1 kHz sine). */
    uint32_t t0 = millis();
    while ((millis() - t0) < 50u) { }

    adc_in_stats_t a;
    adc_in_get_stats(&a);
    adc_in_stop();

    uint32_t cyc_per_us = SystemCoreClock / 1000000u;
    bool ok = (a.blocks >= 50u)
           && (a.alt_err == 0u)
           && (a.adc_ovr == 0u)
           && (a.cndtr_err == 0u)
           && (a.dma_err == 0u)
           && (a.dac_udr == 0u)
           && (a.ch1_min < (uint16_t)(DAC_MID - 1000))
           && (a.ch1_max > (uint16_t)(DAC_MID + 1000))
           && (a.ch2_min < (uint16_t)(DAC_MID - 1000))
           && (a.ch2_max > (uint16_t)(DAC_MID + 1000))
           && (a.max_ch_diff <= 150u);

    tlm_printf("adc check %s: blocks=%lu alt=%lu ovr=%lu cndtr=%lu udr=%lu isr_max=%lu cyc (%lu us)\n",
               ok ? "PASS" : "FAIL",
               (unsigned long)a.blocks,
               (unsigned long)a.alt_err,
               (unsigned long)a.adc_ovr,
               (unsigned long)a.cndtr_err,
               (unsigned long)a.dac_udr,
               (unsigned long)a.isr_max_cyc,
               (unsigned long)(cyc_per_us != 0u ? a.isr_max_cyc / cyc_per_us : 0u));
    tlm_printf("  ch1=%u..%u  ch2=%u..%u  max_diff=%u  (ovr1=%lu ovr2=%lu)\n",
               (unsigned)a.ch1_min, (unsigned)a.ch1_max,
               (unsigned)a.ch2_min, (unsigned)a.ch2_max,
               (unsigned)a.max_ch_diff,
               (unsigned long)a.adc1_ovr, (unsigned long)a.adc2_ovr);
    if (!ok) {
        const uint32_t *buf = adc_in_buffer();
        tlm_printf("  CCR=0x%08lX CFGR1=0x%08lX CFGR2=0x%08lX SMPR1_1=0x%08lX SMPR1_2=0x%08lX\n",
                   (unsigned long)ADC12_COMMON->CCR,
                   (unsigned long)ADC1->CFGR,
                   (unsigned long)ADC2->CFGR,
                   (unsigned long)ADC1->SMPR1,
                   (unsigned long)ADC2->SMPR1);
        /* Print first sample in buf[0..127] where |ch1 - ch2| > 50, plus neighbors. */
        size_t bad = 128u;
        for (size_t i = 0u; i < 128u; i++) {
            uint16_t c1 = (uint16_t)(buf[i] & 0x0FFFu);
            uint16_t c2 = (uint16_t)((buf[i] >> 16) & 0x0FFFu);
            uint16_t d = (c1 >= c2) ? (uint16_t)(c1 - c2) : (uint16_t)(c2 - c1);
            if (d > 50u) { bad = i; break; }
        }
        if (bad < 128u) {
            size_t lo = (bad >= 1u) ? (bad - 1u) : 0u;
            size_t hi = (bad + 2u < 128u) ? (bad + 2u) : 127u;
            tlm_printf("  first_bad=%u:", (unsigned)bad);
            for (size_t i = lo; i <= hi; i++) {
                tlm_printf(" [%u]=(%u,%u)", (unsigned)i,
                           (unsigned)(buf[i] & 0x0FFFu),
                           (unsigned)((buf[i] >> 16) & 0x0FFFu));
            }
            tlm_printf("\n");
        } else {
            tlm_printf("  no diff>50 in final 128 samples; s0..2=(%u,%u) (%u,%u) (%u,%u)\n",
                       (unsigned)(buf[0] & 0x0FFFu), (unsigned)((buf[0] >> 16) & 0x0FFFu),
                       (unsigned)(buf[1] & 0x0FFFu), (unsigned)((buf[1] >> 16) & 0x0FFFu),
                       (unsigned)(buf[2] & 0x0FFFu), (unsigned)((buf[2] >> 16) & 0x0FFFu));
        }
    }
}

static void cmd_adc(int argc, char **argv)
{
    if (argc < 2) {
        print_adc_status();
        return;
    }
    if (argv[1][0] == 'c') {
        adc_run_loopback_check();
        return;
    }
    if (argv[1][0] == 's' && argv[1][1] == 't' && argv[1][2] == 'o') {
        adc_in_stop();
        print_adc_status();
        return;
    }
    if (argv[1][0] == 's' && argv[1][1] == 't' && argv[1][2] == 'a') {
        uint32_t hz = 1000u;
        int32_t  amp = DAC_AMP;
        if (argc >= 3 && (!parse_u32(argv[2], &hz) || hz == 0u || hz >= (FS_HZ / 2u))) {
            tlm_printf("bad frequency '%s'\n", argv[2]);
            return;
        }
        if (argc >= 4) {
            uint32_t amp_u = 0u;
            if (!parse_u32(argv[3], &amp_u) || amp_u > DAC_CODE_MAX
                || !dac_amp_ok((int32_t)amp_u)) {
                tlm_printf("bad amplitude '%s'\n", argv[3]);
                return;
            }
            amp = (int32_t)amp_u;
        }
        if (!adc_in_start(delta_from_hz(hz, sample_clock_expected_hz()), amp)) {
            tlm_printf("adc start failed\n");
            return;
        }
        print_adc_status();
        return;
    }
    tlm_printf("usage: adc [start [hz [amp]] | stop | check]\n");
}

static const tlm_cmd_t k_app_cmds[] = {
    { "*idn?",  "identify: maker, model, serial, firmware",    cmd_idn    },
    { "adc",    "adc [start [hz [amp]] | stop | check]  dual ADC+DAC DMA", cmd_adc },
    { "alpha",  "alpha <alpha_q31>  lock-in IIR coefficient (D10)", lockin_app_cmd_alpha },
    { "capture", "capture [k [amp]] | check  binary burst (host mode)", capture_cmd },
    { "clock",  "clock tree status and register read-back",    cmd_clock  },
    { "cordic", "CORDIC q1.31 sin/cos hardware self-check",    cmd_cordic },
    { "decim",  "decim <1..64>  lock-in boxcar decimation (power of two)", lockin_app_cmd_decim },
    { "dac",    "dac [start [hz [amp]] | k <1..63> [amp] | stop | check]  PA4 sine", cmd_dac },
    { "freq",   "freq [hz[.mHz] [amp] | stop]  excite PA4 and run the lock-in", lockin_app_cmd_freq },
    { "harm",   "harm <k>  demodulate at k * f", lockin_app_cmd_harm },
    { "fault",  "fault [test]  reset cause, last hard fault",  cmd_fault  },
    { "meas?",  "lock-in R, theta, Vrms per channel and H = Z2/Z1", lockin_app_cmd_meas },
    { "order",  "order <1..4>  lock-in IIR poles", lockin_app_cmd_order },
    { "ref?",   "ref? [0..3]  ISR CORDIC reference block (D12 check)", lockin_app_cmd_ref },
    { "reflag", "reflag <0|1>  reference lag in samples (D43; 1 = compensated)", lockin_app_cmd_reflag },
    { "loop",   "loop [reset]  main-loop pass statistics",     cmd_loop   },
    { "sync",   "sync <on|off>  lock-in sync filter (f <= fs/50)", lockin_app_cmd_sync },
    { "sample", "sample [start|stop]  TIM2 sample clock on PB10", cmd_sample },
    { "reset",  "reboot the MCU",                              cmd_reset  },
};

/* Periodic status line (console mode stream, or the "status" command). */
static void app_status(uint32_t now_ms)
{
    serial_stats_t st;
    serial_get_stats(&st);
    tlm_printf("t=%lu.%03lu sysclk=%luMHz clock=%s uart_ovr=%lu rx_drop=%lu\n",
               (unsigned long)(now_ms / 1000u), (unsigned long)(now_ms % 1000u),
               (unsigned long)(SystemCoreClock / 1000000u),
               clock_err_str(clock_status()->err),
               (unsigned long)st.uart_overrun, (unsigned long)st.rx_ring_dropped);
}

static void console_init(void)
{
    tlm_init(CONSOLE_BAUD, millis, "stm32-lock-in-amplifier " FW_VERSION);
    tlm_set_commands(k_app_cmds, sizeof k_app_cmds / sizeof k_app_cmds[0]);
    tlm_set_status_cb(app_status, STATUS_PERIOD_MS);

    tlm_event("boot: reset cause %s, sysclk %lu Hz",
              fault_reset_cause(), (unsigned long)SystemCoreClock);
    if (clock_status()->err != CLOCK_OK) {
        tlm_event("WARNING clock: %s", clock_err_str(clock_status()->err));
    }
    if (fault_last() != NULL) {
        tlm_event("WARNING hard fault before reset at pc=0x%08lX (type 'fault')",
                  (unsigned long)fault_last()->pc);
    }
}

/* ------------------------------------------------------------------------ *
 *  Device table and boot
 * ------------------------------------------------------------------------ */

static const mot_device_t k_devices[] = {
    { "console",   console_init,      tlm_poll       },
    { "cordic",    cordic_init,       NULL           },
    { "sample",    sample_clock_init, NULL           },
    { "dac",       dac_out_init,      NULL           },
    { "adc",       adc_in_init,       NULL           },
    { "capture",   capture_init,      capture_poll   },
    { "heartbeat", heartbeat_init,    heartbeat_poll },
};

int main(void)
{
    fault_boot_check();                         /* before anything can overwrite .noinit */
    NVIC_SetPriorityGrouping(NVIC_GROUPING_4_0);
    gpio_init();

#if defined(LOCKIN_NO_PLL) && LOCKIN_NO_PLL
    clock_hold_hsi(CLOCK_HELD_BY_BUILD);        /* bring-up: everything at 16 MHz */
#else
    if (fault_last() != NULL) {
        /* Safe mode: if the crash was caused by the clock switch (or by
         * anything soon after it), trying again would just reset again, and
         * each reset would overwrite the record. Stay at 16 MHz for this boot
         * so the console can report the fault; the next reset retries. */
        clock_hold_hsi(CLOCK_HELD_AFTER_FAULT);
    } else {
        clock_init(CLOCK_SOURCE);
    }
#endif
    tick_init();                                /* after the clock: SysTick reload uses it */

    mot_run(k_devices, sizeof k_devices / sizeof k_devices[0]);
}
