/*
 * adc_in.h - dual simultaneous ADC1 + ADC2 with circular DMA and unified
 *            DMA1_Channel1 ISR (decisions D3, D20, D23, D25, D26, D28, D29,
 *            D31, D38, D39, D42, D43).
 *
 * Hardware path:
 *   - CH1: PA0 (ADC1_IN1, Arduino A0, master)
 *   - CH2: PA1 (ADC2_IN2, Arduino A1, slave)
 *   - Synchronous HCLK/4 = 42.5 MHz clock, 92.5-cycle sampling time (2.18 us)
 *   - Dual regular simultaneous mode, 32-bit packed CDR (CH1 low, CH2 high)
 *   - Triggered on TIM2_CH2 rising edge (+5.00 us after DAC TRGO)
 *   - DMA1_Channel1 / DMAMUX1_Channel0 circular 2*B (128) words, HT + TC IRQ
 *     at NVIC priority IRQ_PRIO_DMA_ADC (2).
 */
#ifndef ADC_IN_H
#define ADC_IN_H

#include <stdbool.h>
#include <stdint.h>

#include "lockin.h"

typedef struct {
    bool     running;
    uint32_t delta;
    int32_t  amp;

    /* Block count and D23 missed-deadline / error counters. */
    uint32_t blocks;            /* 64-sample half-buffers processed */
    uint32_t alt_err;           /* D23 check 1: HT/TC alternation faults */
    uint32_t adc_ovr;           /* D23 check 2: ADC1 + ADC2 ISR.OVR events */
    uint32_t adc1_ovr;          /* ADC1 ISR.OVR events */
    uint32_t adc2_ovr;          /* ADC2 ISR.OVR events */
    uint32_t cndtr_err;         /* D23 check 3: ADC or DAC CNDTR out-of-half */
    uint32_t dma_err;           /* DMA1 TEIF1 transfer errors */
    uint32_t dac_udr;           /* DAC1 DMAUDR1 underrun events */

    /* DWT ISR execution timing (cycles, including LPUART1 pre-emption). */
    uint32_t isr_min_cyc;
    uint32_t isr_max_cyc;
    uint32_t isr_last_cyc;

    /* Live loopback / input diagnostics across the most recent blocks. */
    uint16_t ch1_min;
    uint16_t ch1_max;
    uint16_t ch2_min;
    uint16_t ch2_max;
    uint16_t max_ch_diff;       /* max |CH1 - CH2| across simultaneous pairs */
    uint16_t last_ch1;
    uint16_t last_ch2;
} adc_in_stats_t;

/* Configure PA0/PA1, ADC12_COMMON (HCLK/4, dual simultaneous, circular MDMA),
 * enable regulators, calibrate both ADCs, enable ADCs, and configure NVIC. */
void adc_in_init(void);

/* Arm DAC streaming (arbitrary NCO delta, amp codes) + dual ADC DMA + ADSTART,
 * then start TIM2 last (D43). Returns false if amp is out of range. */
bool adc_in_start(uint32_t delta, int32_t amp);

/* Stop TIM2, stop ADC1/ADC2 conversions, disable DMA1_Channel1, and stop DAC. */
void adc_in_stop(void);

bool adc_in_running(void);

/* Coherent snapshot of ISR counters and live ADC min/max/diff statistics. */
void adc_in_get_stats(adc_in_stats_t *out);

/* Burst capture (D24, D35): after skip_blocks more 64-sample halves, the ISR
 * copies the next n_words packed CDR words ((ch2 << 16) | ch1) into buf.
 * n_words must be a multiple of 64. Returns false if sampling is not running
 * or a capture is already in progress. */
bool adc_in_capture_arm(uint32_t *buf, uint32_t n_words, uint32_t skip_blocks);

/* True once the armed capture is complete; *phase0 is then the NCO phase of
 * the DAC code aligned with captured sample 0. */
bool adc_in_capture_done(uint32_t *phase0);

/* Abort any armed or running capture. */
void adc_in_capture_cancel(void);

/* ---- lock-in (Phase 2.2) --------------------------------------------- */

/* Set the lock-in configuration used by the next adc_in_start() (its delta
 * field is replaced by the start delta). Only while stopped; false otherwise.
 * If the configuration is invalid at start, sampling runs without lock-in. */
bool adc_in_lockin_set(const lockin_cfg_t *cfg);

/* Current configuration and whether the lock-in is running. */
void adc_in_lockin_get(lockin_cfg_t *cfg, bool *active);

/* Latest (X1, Y1, X2, Y2) snapshot, lock-free (D16). */
bool adc_in_lockin_read(lockin_snap_val_t *out);

/* One block of the ISR's demodulation reference, for the D12 CORDIC check. */
typedef struct {
    uint32_t n0;                      /* absolute ADC sample index of element 0 */
    uint32_t phase[64];               /* fundamental reference phase (lagged) */
    int32_t  sin_q31[64];             /* CORDIC sin(harm * phase) */
    int32_t  cos_q31[64];             /* CORDIC cos(harm * phase) */
} adc_in_ref_block_t;

/* Latch the reference of the next processed block; poll adc_in_ref_done(). */
bool adc_in_ref_arm(void);
bool adc_in_ref_done(adc_in_ref_block_t *out);

/* Read-only view of the 128-word packed CDR DMA buffer (for diagnostics). */
const uint32_t *adc_in_buffer(void);

#endif /* ADC_IN_H */
