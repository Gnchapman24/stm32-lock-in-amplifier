/*
 * dac_out.h - DAC1 channel 1 buffered sine excitation via circular DMA
 *             (decisions D25 note, D26, D30, D31, D43).
 *
 * Hardware path:
 *   - PA4 (DAC1_OUT1, Arduino A2) in analog mode
 *   - DAC1_CH1 buffered, normal mode, HFSEL matched to HCLK (10b above 160 MHz),
 *     external trigger TIM2_TRGO (TSEL1 = 0100)
 *   - DMA1_Channel2 + DMAMUX1_Channel1 (LL_DMAMUX_REQ_DAC1_CH1): circular,
 *     memory increment, MSIZE = 16-bit (uint16_t[128]) -> PSIZE = 32-bit
 *     (&DAC1->DHR12R1), priority High, no DMA interrupts (D25, D43).
 *
 * In Stage B4, dac_out_start_periodic() preloads all 128 samples from NCO +
 * CORDIC + dac_code_from_sin() using an exact-cycle increment delta = k * 2^25
 * (1 <= k <= 63) before TIM2 starts. When stopped, PA4 sits at DAC_MID (2048,
 * ~1.65 V) inside the output buffer's linear window.
 */
#ifndef DAC_OUT_H
#define DAC_OUT_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    bool     streaming;     /* DMA + external TIM2_TRGO trigger armed */
    uint32_t k;             /* Stage B4 cycles per 128-sample buffer (1..63) */
    uint32_t delta;         /* NCO phase step per sample */
    int32_t  amp;           /* peak amplitude in DAC codes */
    uint16_t dor;           /* live DAC1->DOR1 read-back */
    uint16_t cndtr;         /* live DMA1_Channel2->CNDTR read-back */
    bool     ready;         /* DAC_SR.DAC1RDY */
    bool     underrun;      /* DAC_SR.DMAUDR1 sticky check */
    bool     dma_err;       /* DMA1_ISR.TEIF2 sticky check */
} dac_out_status_t;

/* Configure PA4, DAC1_CH1 (buffered, HFSEL set, parked at DAC_MID = 2048),
 * and DMA1_Channel2 / DMAMUX1_Channel1 clocks. Waits t_WAKEUP + DAC1RDY. */
void dac_out_init(void);

/* Preload the 128-sample circular buffer for k cycles (1..63) at peak amplitude
 * amp codes using hardware CORDIC, arm DMA1_Channel2 + DAC1 trigger, and start
 * the TIM2 sample clock last. Returns false if k or amp is out of range. */
bool dac_out_start_periodic(uint32_t k, int32_t amp);

/* Stage C streaming arm: preload all 128 samples for arbitrary NCO increment
 * delta starting at phase0, arm DMA1_Channel2 + DAC1 trigger, and leave TIM2
 * stopped so the caller can arm ADC1+ADC2 before calling sample_clock_start(). */
bool dac_out_arm_stream(uint32_t delta, uint32_t phase0, int32_t amp);

/* Refill one inactive half (half = 0 or 1, 64 samples) of the DAC DMA buffer
 * from the DMA1_Channel1 ISR (D25, D42, D43). */
void dac_out_refill_half_isr(uint8_t half, uint32_t phase_start,
                             uint32_t delta, int32_t amp);

/* Disarm DAC trigger + DMA and park PA4 at DAC_MID (2048). Caller stops TIM2
 * beforehand (or via sample_clock_stop()) when shutting down the clock. */
void dac_out_stop(void);

/* Snapshot current driver state and hardware status flags. */
void dac_out_get_status(dac_out_status_t *out);

/* Read-only view of the 128-sample DMA buffer (for diagnostics / Stage C). */
const uint16_t *dac_out_buffer(void);

#endif /* DAC_OUT_H */
