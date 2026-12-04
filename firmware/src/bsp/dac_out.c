/*
 * dac_out.c - see dac_out.h
 */
#include "dac_out.h"
#include "board.h"
#include "cordic.h"
#include "dac_buf.h"
#include "dac_map.h"
#include "sample_clock.h"
#include "tick.h"
#include "stm32g4xx_ll_dac.h"
#include "stm32g4xx_ll_dma.h"
#include "stm32g4xx_ll_dmamux.h"

#define DAC_RDY_SPINS  200000u

static uint16_t s_dac_buf[DAC_BUF_LEN];
static bool     s_streaming;
static uint32_t s_k     = 1u;
static uint32_t s_delta = DAC_B4_DELTA_UNIT;
static int32_t  s_amp   = DAC_AMP;

/* RM0440 section 22.4.5, Table 191: HFSEL must match HCLK. At 170 MHz this
 * selects 10b (LL_DAC_HIGH_FREQ_MODE_ABOVE_160MHZ); in 16 MHz safe mode it
 * selects 00b so the peripheral remains within spec in every boot mode. */
static uint32_t hfsel_for_hclk(uint32_t hclk_hz)
{
    if (hclk_hz > 160000000u) { return LL_DAC_HIGH_FREQ_MODE_ABOVE_160MHZ; }
    if (hclk_hz >  80000000u) { return LL_DAC_HIGH_FREQ_MODE_ABOVE_80MHZ;  }
    return LL_DAC_HIGH_FREQ_MODE_DISABLE;
}

static void delay_cycles(uint32_t wait_cyc)
{
    uint32_t t0 = cycles();
    while ((cycles() - t0) < wait_cyc) { }
}

void dac_out_init(void)
{
    /* Clocks: GPIOA + DAC1 on AHB2, DMA1 + DMAMUX1 on AHB1. */
    RCC->AHB2ENR |= RCC_AHB2ENR_GPIOAEN | RCC_AHB2ENR_DAC1EN;
    RCC->AHB1ENR |= RCC_AHB1ENR_DMA1EN  | RCC_AHB1ENR_DMAMUX1EN;
    (void)RCC->AHB2ENR;
    (void)RCC->AHB1ENR;

    /* PA4 (DAC1_OUT1): analog mode (MODER = 11), no pull-up/down. */
    DAC_OUT_PORT->PUPDR &= ~(3u << (2u * DAC_OUT_PIN));
    DAC_OUT_PORT->MODER |=  (3u << (2u * DAC_OUT_PIN));

    /* Ensure DMA1_Channel2 is disabled and flags are clean. */
    DAC_DMA_CH->CCR            = 0u;
    DAC_DMA->IFCR              = DMA_IFCR_CGIF2;
    DAC_DMAMUX_CH->CCR         = 0u;
    DMAMUX1_ChannelStatus->CFR = DMAMUX_CFR_CSOF1;

    /* Reset DAC1 so MCR/CR start clean even across warm resets. */
    RCC->AHB2RSTR |=  RCC_AHB2RSTR_DAC1RST;
    RCC->AHB2RSTR &= ~RCC_AHB2RSTR_DAC1RST;

    /* MCR and CR.TSEL1 must be written while EN1 = 0 (RM0440 section 22.7). */
    DAC1->CR  = LL_DAC_TRIG_EXT_TIM2_TRGO;   /* TEN1 = 0, DMAEN1 = 0, EN1 = 0 */
    DAC1->MCR = hfsel_for_hclk(SystemCoreClock)
              | LL_DAC_OUTPUT_MODE_NORMAL
              | LL_DAC_OUTPUT_BUFFER_ENABLE
              | LL_DAC_OUTPUT_CONNECT_GPIO;

    /* Preload mid-scale before enabling so the buffer wakes directly to ~1.65 V. */
    DAC1->DHR12R1 = (uint32_t)DAC_MID;
    DAC1->SR      = DAC_SR_DMAUDR1;
    DAC1->CR     |= DAC_CR_EN1;

    for (uint32_t n = DAC_RDY_SPINS; n != 0u && (DAC1->SR & DAC_SR_DAC1RDY) == 0u; n--) { }
    delay_cycles((SystemCoreClock / 1000000u) * DAC_WAKEUP_US);

    s_streaming = false;
}

void dac_out_stop(void)
{
    /* Disarm DMA request and external trigger first, keeping EN1 = 1 so the
     * output buffer stays active without needing another wakeup delay. */
    DAC1->CR        &= ~(DAC_CR_DMAEN1 | DAC_CR_TEN1);
    DAC_DMA_CH->CCR &= ~DMA_CCR_EN;

    /* With TEN1 = 0, writing DHR12R1 updates DOR1 immediately, parking PA4 at V_mid. */
    DAC1->DHR12R1 = (uint32_t)DAC_MID;
    s_streaming   = false;
}

static void arm_dac_dma_and_trigger(void)
{
    /* Route DAC1_CH1 request to DMA1_Channel2 via DMAMUX1_Channel1 (D31, D43). */
    DAC_DMA->IFCR              = DMA_IFCR_CGIF2;
    DMAMUX1_ChannelStatus->CFR = DMAMUX_CFR_CSOF1;
    DAC_DMAMUX_CH->CCR         = LL_DMAMUX_REQ_DAC1_CH1;

    DAC_DMA_CH->CPAR  = (uint32_t)&DAC1->DHR12R1;
    DAC_DMA_CH->CMAR  = (uint32_t)s_dac_buf;
    DAC_DMA_CH->CNDTR = DAC_BUF_LEN;
    DAC_DMA_CH->CCR   = LL_DMA_DIRECTION_MEMORY_TO_PERIPH
                      | LL_DMA_MODE_CIRCULAR
                      | LL_DMA_PERIPH_NOINCREMENT
                      | LL_DMA_MEMORY_INCREMENT
                      | LL_DMA_PDATAALIGN_WORD
                      | LL_DMA_MDATAALIGN_HALFWORD
                      | LL_DMA_PRIORITY_HIGH;
    DAC_DMA_CH->CCR  |= DMA_CCR_EN;

    /* Clear any stale underrun flag, seed DHR12R1 with sample 0, and arm trigger + DMA. */
    DAC1->SR      = DAC_SR_DMAUDR1;
    DAC1->DHR12R1 = (uint32_t)s_dac_buf[0];
    DAC1->CR     |= DAC_CR_TEN1 | DAC_CR_DMAEN1;
    s_streaming   = true;
}

bool dac_out_arm_stream(uint32_t delta, uint32_t phase0, int32_t amp)
{
    if (!dac_amp_ok(amp)) {
        return false;
    }

    sample_clock_stop();
    dac_out_stop();

    nco_t nco;
    nco_init(&nco, delta, phase0);
    if (!dac_buf_fill(s_dac_buf, DAC_BUF_LEN, &nco, amp, cordic_sin)) {
        return false;
    }

    s_k     = 0u;
    s_delta = delta;
    s_amp   = amp;

    arm_dac_dma_and_trigger();
    return true;
}

void dac_out_refill_half_isr(uint8_t half, uint32_t phase_start,
                             uint32_t delta, int32_t amp)
{
    nco_t nco;
    nco_init(&nco, delta, phase_start);
    uint16_t *dst = (half == 0u) ? &s_dac_buf[0] : &s_dac_buf[DAC_BLOCK_LEN];
    (void)dac_buf_fill(dst, DAC_BLOCK_LEN, &nco, amp, cordic_sin);
}

bool dac_out_start_periodic(uint32_t k, int32_t amp)
{
    uint32_t delta = 0u;
    if (!dac_b4_k_to_delta(k, &delta) || !dac_amp_ok(amp)) {
        return false;
    }

    /* Stop TIM2 and disarm DMA before touching CORDIC (D42) or s_dac_buf. */
    sample_clock_stop();
    dac_out_stop();

    if (!dac_b4_preload(s_dac_buf, delta, 0u, amp, cordic_sin)) {
        return false;
    }

    s_k     = k;
    s_delta = delta;
    s_amp   = amp;

    arm_dac_dma_and_trigger();
    sample_clock_start();
    return true;
}

void dac_out_get_status(dac_out_status_t *out)
{
    if (out == NULL) {
        return;
    }
    uint32_t sr = DAC1->SR;
    out->streaming = s_streaming;
    out->k         = s_k;
    out->delta     = s_delta;
    out->amp       = s_amp;
    out->dor       = (uint16_t)(DAC1->DOR1 & DAC_DOR1_DACC1DOR);
    out->cndtr     = (uint16_t)DAC_DMA_CH->CNDTR;
    out->ready     = (sr & DAC_SR_DAC1RDY) != 0u;
    out->underrun  = (sr & DAC_SR_DMAUDR1) != 0u;
    out->dma_err   = (DAC_DMA->ISR & DMA_ISR_TEIF2) != 0u;
}

const uint16_t *dac_out_buffer(void)
{
    return s_dac_buf;
}
