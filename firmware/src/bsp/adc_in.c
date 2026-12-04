/*
 * adc_in.c - see adc_in.h
 */
#include "adc_in.h"
#include "board.h"
#include "cordic.h"
#include "dac_buf.h"
#include "dac_map.h"
#include "dac_out.h"
#include "dma_check.h"
#include "lockin.h"
#include "nco.h"
#include "sample_clock.h"
#include "tick.h"
#include "stm32g4xx_ll_adc.h"
#include "stm32g4xx_ll_dma.h"
#include "stm32g4xx_ll_dmamux.h"

#include <stddef.h>

#define ADC_WAIT_SPINS  500000u

static uint32_t        s_adc_buf[DAC_BUF_LEN];  /* packed (ch2 << 16) | ch1 view */
static uint16_t        s_adc1_buf[DAC_BUF_LEN]; /* DMA1_Channel1 <- ADC1->DR */
static uint16_t        s_adc2_buf[DAC_BUF_LEN]; /* DMA1_Channel3 <- ADC2->DR */
static dma_alt_state_t s_alt;

static volatile bool     s_running;
static volatile uint32_t s_delta;
static volatile int32_t  s_amp;
static volatile uint32_t s_dac_phase;           /* next DAC refill phase (phase_adc + 2B*delta) */

static volatile uint32_t s_blocks;
static volatile uint32_t s_alt_err;
static volatile uint32_t s_adc1_ovr;
static volatile uint32_t s_adc2_ovr;
static volatile uint32_t s_cndtr_err;
static volatile uint32_t s_dma_err;
static volatile uint32_t s_dac_udr;

static volatile uint32_t s_isr_min_cyc;
static volatile uint32_t s_isr_max_cyc;
static volatile uint32_t s_isr_last_cyc;

static volatile uint16_t s_ch1_min;
static volatile uint16_t s_ch1_max;
static volatile uint16_t s_ch2_min;
static volatile uint16_t s_ch2_max;
static volatile uint16_t s_max_ch_diff;
static volatile uint16_t s_last_ch1;
static volatile uint16_t s_last_ch2;

/* Burst capture state: written by the main loop only while s_cap_armed is
 * false, then owned by the ISR until it sets s_cap_done. */
static uint32_t         *s_cap_buf;
static uint32_t          s_cap_len;
static volatile uint32_t s_cap_pos;
static volatile uint32_t s_cap_skip;
static volatile uint32_t s_cap_phase0;
static volatile bool     s_cap_armed;
static volatile bool     s_cap_done;

/* Lock-in (Phase 2.2, D3, D16, D42, D43). The configuration is written by the
 * main loop only while sampling is stopped; the engine state is ISR-owned. */
static lockin_cfg_t      s_lk_cfg = {
    .delta = 0u, .harm = 1u, .m = 16u, .sync = false,
    .alpha = 34086321, .order = 2u, .lag = 1u,        /* tau = 10 ms at M = 16 */
};
static lockin_t          s_lk;
static lockin_snap_t     s_lk_snap;
static uint32_t          s_lk_gen;
static volatile bool     s_lk_on;
static volatile uint32_t s_ref_phase;        /* fundamental ref phase of the next ADC sample */
static uint32_t          s_ref_p[DAC_BLOCK_LEN];
static int32_t           s_ref_sin[DAC_BLOCK_LEN];
static int32_t           s_ref_cos[DAC_BLOCK_LEN];

/* One-block reference latch for the D12 CORDIC check (ref? command). */
static adc_in_ref_block_t s_ref_latch;
static volatile bool      s_ref_armed;
static volatile bool      s_ref_done;

static void delay_us(uint32_t us)
{
    uint32_t wait_cyc = us * (SystemCoreClock / 1000000u);
    uint32_t t0 = cycles();
    while ((cycles() - t0) < wait_cyc) { }
}

static void calibrate_adc(ADC_TypeDef *adc)
{
    /* RM0440 section 21.4.8: ADEN must be 0, single-ended (ADCALDIF = 0). */
    adc->CR &= ~ADC_CR_ADCALDIF;
    adc->CR |=  ADC_CR_ADCAL;
    for (uint32_t n = ADC_WAIT_SPINS; n != 0u && (adc->CR & ADC_CR_ADCAL) != 0u; n--) { }
}

static void enable_adc(ADC_TypeDef *adc)
{
    adc->ISR = ADC_ISR_ADRDY;
    adc->CR |= ADC_CR_ADEN;
    for (uint32_t n = ADC_WAIT_SPINS; n != 0u && (adc->ISR & ADC_ISR_ADRDY) == 0u; n--) { }
}

void adc_in_init(void)
{
    /* Clocks: GPIOA + ADC12 on AHB2, DMA1 + DMAMUX1 on AHB1. */
    RCC->AHB2ENR |= RCC_AHB2ENR_GPIOAEN | RCC_AHB2ENR_ADC12EN;
    RCC->AHB1ENR |= RCC_AHB1ENR_DMA1EN  | RCC_AHB1ENR_DMAMUX1EN;
    (void)RCC->AHB2ENR;
    (void)RCC->AHB1ENR;

    /* PA0 (ADC1_IN1) and PA1 (ADC2_IN2): analog mode (MODER = 11), no pull. */
    ADC_CH1_PORT->PUPDR &= ~(3u << (2u * ADC_CH1_PIN));
    ADC_CH1_PORT->MODER |=  (3u << (2u * ADC_CH1_PIN));
    ADC_CH2_PORT->PUPDR &= ~(3u << (2u * ADC_CH2_PIN));
    ADC_CH2_PORT->MODER |=  (3u << (2u * ADC_CH2_PIN));

    /* Ensure DMA1_Channel1 and DMA1_Channel3 are disabled and flags are clean. */
    NVIC_DisableIRQ(ADC_DMA_IRQn);
    ADC_DMA_CH->CCR            = 0u;
    ADC2_DMA_CH->CCR           = 0u;
    ADC_DMA->IFCR              = DMA_IFCR_CGIF1 | DMA_IFCR_CGIF3;
    ADC_DMAMUX_CH->CCR         = 0u;
    ADC2_DMAMUX_CH->CCR        = 0u;
    DMAMUX1_ChannelStatus->CFR = DMAMUX_CFR_CSOF0 | DMAMUX_CFR_CSOF2;

    /* Reset ADC12 so both ADCs start with ADEN = 0. */
    RCC->AHB2RSTR |=  RCC_AHB2RSTR_ADC12RST;
    RCC->AHB2RSTR &= ~RCC_AHB2RSTR_ADC12RST;

    /* RM0440 section 21.7.22: set CKMODE first (HCLK/4 = 42.5 MHz, D20) so both
     * ADCs can be calibrated in independent mode while ADEN = 0. */
    ADC12_COMMON->CCR = LL_ADC_CLOCK_SYNC_PCLK_DIV4;

    /* Exit deep power-down and enable internal voltage regulators (RM0440 21.4.6). */
    ADC1->CR &= ~ADC_CR_DEEPPWD;
    ADC2->CR &= ~ADC_CR_DEEPPWD;
    ADC1->CR |=  ADC_CR_ADVREGEN;
    ADC2->CR |=  ADC_CR_ADVREGEN;
    delay_us(ADC_VREG_US);

    /* Single-ended calibration on both ADCs while ADEN = 0 and DUAL = 0. */
    calibrate_adc(ADC1);
    calibrate_adc(ADC2);

    /* Dual regular simultaneous mode with independent per-ADC DMA (MDMA = 00):
     * DMA1_Ch1 reads ADC1->DR, DMA1_Ch3 reads ADC2->DR (RM0440 section 21.7.22). */
    ADC12_COMMON->CCR = LL_ADC_CLOCK_SYNC_PCLK_DIV4
                      | LL_ADC_MULTI_DUAL_REG_SIMULT
                      | LL_ADC_MULTI_REG_DMA_EACH_ADC;

    /* Master ADC1: external trigger TIM2_CH2 rising edge (+5.00 us, D43),
     * 12-bit resolution, OVRMOD = 0 (preserve & flag overrun for D23),
     * circular DMA enabled alongside CCR.MDMA = 10b (RM0440 section 21.4.29). */
    ADC1->CFGR  = LL_ADC_REG_TRIG_EXT_TIM2_CH2
                | LL_ADC_REG_TRIG_EXT_RISING
                | LL_ADC_REG_DMA_TRANSFER_UNLIMITED;
    ADC1->CFGR2 = 0u;
    ADC1->SQR1  = (1u << ADC_SQR1_SQ1_Pos);                 /* L=0 (1 conv), IN1 = PA0 */
    ADC1->SMPR1 = (LL_ADC_SAMPLINGTIME_92CYCLES_5 << ADC_SMPR1_SMP1_Pos);

    /* Slave ADC2: triggered by master ADC1, 12-bit, OVRMOD = 0, circular DMA
     * enabled so CDR reads clear ADC2 EOC/DR without OVR (RM0440 section 21.4.29). */
    ADC2->CFGR  = LL_ADC_REG_DMA_TRANSFER_UNLIMITED;
    ADC2->CFGR2 = 0u;
    ADC2->SQR1  = (2u << ADC_SQR1_SQ1_Pos);                 /* L=0 (1 conv), IN2 = PA1 */
    ADC2->SMPR1 = (LL_ADC_SAMPLINGTIME_92CYCLES_5 << ADC_SMPR1_SMP2_Pos);

    /* RM0440 section 21.4.8: wait >= 4 ADC clock cycles after calibration before ADEN. */
    delay_us(1u);
    enable_adc(ADC1);
    enable_adc(ADC2);

    NVIC_SetPriority(ADC_DMA_IRQn, IRQ_PRIO_DMA_ADC);
    s_running = false;
}

void adc_in_stop(void)
{
    sample_clock_stop();
    NVIC_DisableIRQ(ADC_DMA_IRQn);

    /* Stop any ongoing master regular conversion (RM0440 section 21.4.17). */
    if ((ADC1->CR & ADC_CR_ADSTART) != 0u) {
        ADC1->CR |= ADC_CR_ADSTP;
        for (uint32_t n = ADC_WAIT_SPINS; n != 0u && (ADC1->CR & ADC_CR_ADSTP) != 0u; n--) { }
    }

    ADC_DMA_CH->CCR  &= ~DMA_CCR_EN;
    ADC2_DMA_CH->CCR &= ~DMA_CCR_EN;
    ADC_DMA->IFCR     = DMA_IFCR_CGIF1 | DMA_IFCR_CGIF3;
    NVIC_ClearPendingIRQ(ADC_DMA_IRQn);

    dac_out_stop();
    s_running   = false;
    s_cap_armed = false;
}

bool adc_in_start(uint32_t delta, int32_t amp)
{
    if (!dac_amp_ok(amp)) {
        return false;
    }

    adc_in_stop();

    /* Arm DAC circular DMA with preloaded samples [0..127] at phase 0..127*delta.
     * TIM2 stays stopped until ADC DMA and ADSTART are armed below (D43). */
    if (!dac_out_arm_stream(delta, 0u, amp)) {
        return false;
    }

    s_delta     = delta;
    s_amp       = amp;
    s_dac_phase = (uint32_t)(DAC_BUF_LEN * delta);          /* phase_adc(0) + 2B*delta */

    /* Lock-in: ADC sample n sees DAC code n - 1 (C3, results/phase1/capture/),
     * so the demodulation reference lags the DAC NCO by lag samples (D43 note
     * 2026-12-04): ref_phase(n) = (n - lag) * delta. */
    s_lk_cfg.delta = delta;
    s_lk_on        = lockin_init(&s_lk, &s_lk_cfg);
    s_ref_phase    = (uint32_t)(0u - s_lk_cfg.lag * delta);
    s_ref_armed    = false;
    s_ref_done     = false;
    lockin_snap_reset(&s_lk_snap, ++s_lk_gen);

    dma_alt_init(&s_alt);
    s_blocks       = 0u;
    s_alt_err      = 0u;
    s_adc1_ovr     = 0u;
    s_adc2_ovr     = 0u;
    s_cndtr_err    = 0u;
    s_dma_err      = 0u;
    s_dac_udr      = 0u;
    s_isr_min_cyc  = UINT32_MAX;
    s_isr_max_cyc  = 0u;
    s_isr_last_cyc = 0u;
    s_ch1_min      = 0xFFFFu;
    s_ch1_max      = 0u;
    s_ch2_min      = 0xFFFFu;
    s_ch2_max      = 0u;
    s_max_ch_diff  = 0u;
    s_last_ch1     = 0u;
    s_last_ch2     = 0u;

    /* Route ADC1 -> DMA1_Ch1 (DMAMUX1_Ch0) and ADC2 -> DMA1_Ch3 (DMAMUX1_Ch2). */
    ADC_DMA->IFCR              = DMA_IFCR_CGIF1 | DMA_IFCR_CGIF3;
    DMAMUX1_ChannelStatus->CFR = DMAMUX_CFR_CSOF0 | DMAMUX_CFR_CSOF2;
    ADC_DMAMUX_CH->CCR         = LL_DMAMUX_REQ_ADC1;
    ADC2_DMAMUX_CH->CCR        = LL_DMAMUX_REQ_ADC2;

    ADC2_DMA_CH->CPAR  = (uint32_t)&ADC2->DR;
    ADC2_DMA_CH->CMAR  = (uint32_t)s_adc2_buf;
    ADC2_DMA_CH->CNDTR = DAC_BUF_LEN;
    ADC2_DMA_CH->CCR   = LL_DMA_DIRECTION_PERIPH_TO_MEMORY
                       | LL_DMA_MODE_CIRCULAR
                       | LL_DMA_PERIPH_NOINCREMENT
                       | LL_DMA_MEMORY_INCREMENT
                       | LL_DMA_PDATAALIGN_HALFWORD
                       | LL_DMA_MDATAALIGN_HALFWORD
                       | LL_DMA_PRIORITY_VERYHIGH;
    ADC2_DMA_CH->CCR  |= DMA_CCR_EN;

    ADC_DMA_CH->CPAR  = (uint32_t)&ADC1->DR;
    ADC_DMA_CH->CMAR  = (uint32_t)s_adc1_buf;
    ADC_DMA_CH->CNDTR = DAC_BUF_LEN;
    ADC_DMA_CH->CCR   = LL_DMA_DIRECTION_PERIPH_TO_MEMORY
                      | LL_DMA_MODE_CIRCULAR
                      | LL_DMA_PERIPH_NOINCREMENT
                      | LL_DMA_MEMORY_INCREMENT
                      | LL_DMA_PDATAALIGN_HALFWORD
                      | LL_DMA_MDATAALIGN_HALFWORD
                      | LL_DMA_PRIORITY_VERYHIGH
                      | DMA_CCR_HTIE
                      | DMA_CCR_TCIE
                      | DMA_CCR_TEIE;
    ADC_DMA_CH->CCR  |= DMA_CCR_EN;

    /* Clear any stale ADC flags, enable DMA IRQ, arm ADSTART, and start TIM2 last. */
    ADC1->ISR = ADC_ISR_OVR | ADC_ISR_EOC | ADC_ISR_EOS;
    ADC2->ISR = ADC_ISR_OVR | ADC_ISR_EOC | ADC_ISR_EOS;

    NVIC_ClearPendingIRQ(ADC_DMA_IRQn);
    NVIC_EnableIRQ(ADC_DMA_IRQn);

    s_running = true;
    ADC1->CR |= ADC_CR_ADSTART;
    sample_clock_start();
    return true;
}

bool adc_in_running(void)
{
    return s_running;
}

bool adc_in_capture_arm(uint32_t *buf, uint32_t n_words, uint32_t skip_blocks)
{
    if (!s_running || s_cap_armed || buf == NULL || n_words == 0u
        || (n_words % DAC_BLOCK_LEN) != 0u) {
        return false;
    }
    s_cap_buf  = buf;
    s_cap_len  = n_words;
    s_cap_pos  = 0u;
    s_cap_skip = skip_blocks;
    s_cap_done = false;
    __DMB();
    s_cap_armed = true;                         /* hand over to the ISR */
    return true;
}

bool adc_in_capture_done(uint32_t *phase0)
{
    if (!s_cap_done) {
        return false;
    }
    __DMB();
    if (phase0 != NULL) {
        *phase0 = s_cap_phase0;
    }
    return true;
}

void adc_in_capture_cancel(void)
{
    s_cap_armed = false;
    s_cap_done  = false;
}

const uint32_t *adc_in_buffer(void)
{
    return s_adc_buf;
}

bool adc_in_lockin_set(const lockin_cfg_t *cfg)
{
    if (s_running || cfg == NULL) {
        return false;
    }
    s_lk_cfg = *cfg;
    return true;
}

void adc_in_lockin_get(lockin_cfg_t *cfg, bool *active)
{
    if (cfg != NULL) {
        *cfg = s_lk_cfg;
    }
    if (active != NULL) {
        *active = s_running && s_lk_on;
    }
}

bool adc_in_lockin_read(lockin_snap_val_t *out)
{
    return lockin_snap_read(&s_lk_snap, out, 8u);
}

bool adc_in_ref_arm(void)
{
    if (!s_running || !s_lk_on) {
        return false;
    }
    s_ref_done = false;
    __DMB();
    s_ref_armed = true;
    return true;
}

bool adc_in_ref_done(adc_in_ref_block_t *out)
{
    if (!s_ref_done) {
        return false;
    }
    __DMB();
    if (out != NULL) {
        *out = s_ref_latch;
    }
    return true;
}

void adc_in_get_stats(adc_in_stats_t *out)
{
    if (out == NULL) {
        return;
    }
    /* Brief IRQ mask on DMA1_Channel1 for a coherent snapshot across fields. */
    bool was_enabled = (NVIC_GetEnableIRQ(ADC_DMA_IRQn) != 0u);
    if (was_enabled) {
        NVIC_DisableIRQ(ADC_DMA_IRQn);
    }

    out->running      = s_running;
    out->delta        = s_delta;
    out->amp          = s_amp;
    out->blocks       = s_blocks;
    out->alt_err      = s_alt_err;
    out->adc_ovr      = s_adc1_ovr + s_adc2_ovr;
    out->adc1_ovr     = s_adc1_ovr;
    out->adc2_ovr     = s_adc2_ovr;
    out->cndtr_err    = s_cndtr_err;
    out->dma_err      = s_dma_err;
    out->dac_udr      = s_dac_udr;
    out->isr_min_cyc  = (s_blocks != 0u) ? s_isr_min_cyc : 0u;
    out->isr_max_cyc  = s_isr_max_cyc;
    out->isr_last_cyc = s_isr_last_cyc;
    out->ch1_min      = (s_blocks != 0u) ? s_ch1_min : 0u;
    out->ch1_max      = s_ch1_max;
    out->ch2_min      = (s_blocks != 0u) ? s_ch2_min : 0u;
    out->ch2_max      = s_ch2_max;
    out->max_ch_diff  = s_max_ch_diff;
    out->last_ch1     = s_last_ch1;
    out->last_ch2     = s_last_ch2;

    if (was_enabled) {
        NVIC_EnableIRQ(ADC_DMA_IRQn);
    }
}

void DMA1_Channel1_IRQHandler(void)
{
    PIN_HIGH(DBG_ISR_PORT, DBG_ISR_PIN);
    uint32_t t0 = cycles();

    uint32_t isr = ADC_DMA->ISR;
    bool ht = (isr & DMA_ISR_HTIF1) != 0u;
    bool tc = (isr & DMA_ISR_TCIF1) != 0u;
    bool te = (isr & DMA_ISR_TEIF1) != 0u;

    /* Clear only the flags we observed. */
    uint32_t clear = 0u;
    if (ht) { clear |= DMA_IFCR_CHTIF1; }
    if (tc) { clear |= DMA_IFCR_CTCIF1; }
    if (te) { clear |= DMA_IFCR_CTEIF1; }
    ADC_DMA->IFCR = clear;

    if (te) {
        s_dma_err++;
    }

    /* D23 check 1: strict HT <-> TC alternation. */
    uint8_t half = 0u;
    if (!dma_alt_check(&s_alt, ht, tc, &half)) {
        s_alt_err++;
        if (!ht && !tc) {
            PIN_LOW(DBG_ISR_PORT, DBG_ISR_PIN);
            return;
        }
    }

    /* D23 check 2: ADC1 / ADC2 hardware overrun flags. */
    uint32_t adc1_isr = ADC1->ISR;
    uint32_t adc2_isr = ADC2->ISR;
    if ((adc1_isr & ADC_ISR_OVR) != 0u) {
        ADC1->ISR = ADC_ISR_OVR;
        s_adc1_ovr++;
    }
    if ((adc2_isr & ADC_ISR_OVR) != 0u) {
        ADC2->ISR = ADC_ISR_OVR;
        s_adc2_ovr++;
    }
    if ((DAC1->SR & DAC_SR_DMAUDR1) != 0u) {
        DAC1->SR = DAC_SR_DMAUDR1;
        s_dac_udr++;
    }

    /* Refill inactive DAC half-buffer at phase_adc + 2B*delta (D25, D42, D43). */
    uint32_t delta = s_delta;
    dac_out_refill_half_isr(half, s_dac_phase, delta, s_amp);
    s_dac_phase += (uint32_t)(DAC_BLOCK_LEN * delta);

    /* Scan the completed 64-sample ADC half-buffer for live loopback diagnostics. */
    size_t base = (half == 0u) ? 0u : DAC_BLOCK_LEN;
    uint16_t c1_min = s_ch1_min, c1_max = s_ch1_max;
    uint16_t c2_min = s_ch2_min, c2_max = s_ch2_max;
    uint16_t max_diff = s_max_ch_diff;
    uint16_t ch1 = 0u, ch2 = 0u;

    for (size_t i = 0u; i < DAC_BLOCK_LEN; i++) {
        ch1 = (uint16_t)(s_adc1_buf[base + i] & 0x0FFFu);
        ch2 = (uint16_t)(s_adc2_buf[base + i] & 0x0FFFu);
        s_adc_buf[base + i] = ((uint32_t)ch2 << 16) | (uint32_t)ch1;
        if (ch1 < c1_min) { c1_min = ch1; }
        if (ch1 > c1_max) { c1_max = ch1; }
        if (ch2 < c2_min) { c2_min = ch2; }
        if (ch2 > c2_max) { c2_max = ch2; }
        uint16_t d = (ch1 >= ch2) ? (uint16_t)(ch1 - ch2) : (uint16_t)(ch2 - ch1);
        if (d > max_diff) { max_diff = d; }
    }
    s_ch1_min     = c1_min;
    s_ch1_max     = c1_max;
    s_ch2_min     = c2_min;
    s_ch2_max     = c2_max;
    s_max_ch_diff = max_diff;
    s_last_ch1    = ch1;
    s_last_ch2    = ch2;

    /* Burst capture: copy this half once the settle blocks have passed. The
     * first sample of this half is ADC sample s_blocks * B, aligned with the
     * DAC code at NCO phase s_blocks * B * delta (D35, D43). */
    if (s_cap_armed) {
        if (s_cap_skip != 0u) {
            s_cap_skip--;
        } else {
            uint32_t pos = s_cap_pos;
            if (pos == 0u) {
                s_cap_phase0 = s_blocks * (uint32_t)DAC_BLOCK_LEN * delta;
            }
            for (size_t i = 0u; i < DAC_BLOCK_LEN; i++) {
                s_cap_buf[pos + i] = s_adc_buf[base + i];
            }
            pos += DAC_BLOCK_LEN;
            s_cap_pos = pos;
            if (pos >= s_cap_len) {
                s_cap_armed = false;
                s_cap_done  = true;
            }
        }
    }

    /* Lock-in on both channels against the shared CORDIC reference
     * sin/cos(k * ref_phase) (D3, D42): one CORDIC call per sample. */
    if (s_lk_on) {
        uint32_t p = s_ref_phase;
        const uint32_t k = s_lk.cfg.harm;
        for (size_t i = 0u; i < DAC_BLOCK_LEN; i++) {
            s_ref_p[i] = p;
            cordic_sincos(nco_to_cordic_angle(nco_harmonic(p, k)), &s_ref_sin[i], &s_ref_cos[i]);
            p += delta;
        }
        s_ref_phase = p;
        if (lockin_process(&s_lk, &s_adc1_buf[base], &s_adc2_buf[base],
                           s_ref_p, s_ref_sin, s_ref_cos, DAC_BLOCK_LEN) != 0u) {
            lockin_snap_write(&s_lk_snap, s_lk.out, s_lk.n_out);
        }
        if (s_ref_armed) {
            s_ref_latch.n0 = s_blocks * (uint32_t)DAC_BLOCK_LEN;
            for (size_t i = 0u; i < DAC_BLOCK_LEN; i++) {
                s_ref_latch.phase[i] = s_ref_p[i];
                s_ref_latch.sin_q31[i] = s_ref_sin[i];
                s_ref_latch.cos_q31[i] = s_ref_cos[i];
            }
            s_ref_armed = false;
            s_ref_done  = true;
        }
    }
    s_blocks++;

    /* D23 check 3: exit CNDTR position on ADC1, ADC2, and DAC circular DMA channels. */
    if (!dma_cndtr_ok(ADC_DMA_CH->CNDTR, DAC_BLOCK_LEN, half)
        || !dma_cndtr_ok(ADC2_DMA_CH->CNDTR, DAC_BLOCK_LEN, half)
        || !dma_cndtr_ok(DAC_DMA_CH->CNDTR, DAC_BLOCK_LEN, half)) {
        s_cndtr_err++;
    }

    uint32_t dt = cycles() - t0;
    s_isr_last_cyc = dt;
    if (dt < s_isr_min_cyc) { s_isr_min_cyc = dt; }
    if (dt > s_isr_max_cyc) { s_isr_max_cyc = dt; }

    PIN_LOW(DBG_ISR_PORT, DBG_ISR_PIN);
}
