/*
 * board.h - NUCLEO-G474RE: clock targets, pin map and interrupt priorities.
 *
 * Every constant that comes from a hardware or design decision lives here, with
 * the decision number from docs/decisions.md, so nothing elsewhere is a bare
 * hand-computed literal.
 */
#ifndef BOARD_H
#define BOARD_H

#include "stm32g4xx.h"

/* ------------------------------------------------------------------------ *
 *  Clocks (D19)
 * ------------------------------------------------------------------------ */
#define HSI_HZ          16000000u
#define HSE_HZ          24000000u       /* X3 crystal, UM2505 Table 12 (SB25/SB26 ON) */
#define SYSCLK_HZ       170000000u

#ifdef HSE_VALUE
_Static_assert(HSE_HZ == HSE_VALUE, "HSE_HZ must match CMSIS HSE_VALUE (SystemCoreClockUpdate)");
#endif

/* PLL: f_in / M must be 2.66..16 MHz, f_in / M * N must be 96..344 MHz (DS12288). */
#define PLL_N           85u
#define PLL_R           2u              /* SYSCLK = VCO / R */
#define PLL_M_HSI       4u              /* 16 MHz / 4 = 4 MHz; x85 = 340 MHz; /2 = 170 MHz */
#define PLL_M_HSE       6u              /* 24 MHz / 6 = 4 MHz; same VCO and output */

_Static_assert(HSI_HZ / PLL_M_HSI * PLL_N / PLL_R == SYSCLK_HZ, "HSI PLL settings");
_Static_assert(HSE_HZ / PLL_M_HSE * PLL_N / PLL_R == SYSCLK_HZ, "HSE PLL settings");
_Static_assert(HSI_HZ / PLL_M_HSI * PLL_N <= 344000000u, "PLL VCO above 344 MHz");

/* Flash wait states for 170 MHz in Range 1 boost: RM0440 Table 9 (4 WS up to 170 MHz). */
#define FLASH_LATENCY_170MHZ  FLASH_ACR_LATENCY_4WS

/* Sample rate (D4). The timer that produces it is configured in a later stage. */
#define FS_HZ           100000u
_Static_assert(SYSCLK_HZ % FS_HZ == 0u, "f_s must divide SYSCLK exactly");

/* ------------------------------------------------------------------------ *
 *  Pins (D26, D27, D28). Reserved, never reuse: PA2/PA3 LPUART1, PA13/PA14
 *  SWD, PC13 USER button, PF0/PF1 HSE crystal.
 * ------------------------------------------------------------------------ */
#define LED_PORT        GPIOA           /* LD2, green user LED (SB6 ON) */
#define LED_PIN         5u

#define DBG_ISR_PORT    GPIOA           /* PA9 = Arduino D8: high while the DMA ISR runs */
#define DBG_ISR_PIN     9u
#define DBG_AUX_PORT    GPIOA           /* PA10 = Arduino D2: high while LPUART1 TX busy */
#define DBG_AUX_PIN     10u

/* DAC excitation output (D26, D30, D31, D43): PA4 = DAC1_OUT1 (Arduino A2),
 * driven by DMA1_Channel2 / DMAMUX1_Channel1 from TIM2_TRGO. */
#define DAC_OUT_PORT    GPIOA
#define DAC_OUT_PIN     4u
#define DAC_WAKEUP_US   10u             /* >= 7.5 us max t_WAKEUP (DS12288 Table 72) */
#define DAC_DMA         DMA1
#define DAC_DMA_CH      DMA1_Channel2
#define DAC_DMAMUX_CH   DMAMUX1_Channel1

/* Dual simultaneous ADC inputs (D3, D20, D26, D29, D31, D43):
 *   - CH1: PA0 = ADC1_IN1 (Arduino A0, master)
 *   - CH2: PA1 = ADC2_IN2 (Arduino A1, slave)
 *   - Triggered on TIM2_CH2 rising edge (+5.00 us after DAC TRGO)
 *   - Packed 32-bit CDR -> DMA1_Channel1 / DMAMUX1_Channel0 (HT + TC IRQ) */
#define ADC_CH1_PORT    GPIOA
#define ADC_CH1_PIN     0u
#define ADC_CH2_PORT    GPIOA
#define ADC_CH2_PIN     1u
#define ADC_VREG_US     25u             /* >= 20 us t_ADCVREG_STUP (DS12288 Table 64) */
#define ADC_DMA         DMA1
#define ADC_DMA_CH      DMA1_Channel1
#define ADC_DMAMUX_CH   DMAMUX1_Channel0
#define ADC2_DMA_CH     DMA1_Channel3
#define ADC2_DMAMUX_CH  DMAMUX1_Channel2
#define ADC_DMA_IRQn    DMA1_Channel1_IRQn

/* Sample clock (D27, refined by D43): TIM2 generates f_s = 100 kHz.
 *   - Update event (TRGO, CNT: 1699 -> 0) triggers DAC1_CH1 at t = 0.
 *   - CH2 (PWM mode 2, CCR2 = 850) rises at t = +5.00 us to trigger ADC1+ADC2
 *     after the buffered DAC output has settled (t_SETTLING <= 1.7 us, DS12288).
 *   - CH3 (PWM mode 2, CCR3 = 850) drives PB10 (Arduino D6, AF1): idles low
 *     when stopped, rising edge = ADC sample instant, falling edge = DAC TRGO. */
#define SAMPLE_TIM          TIM2
#define SAMPLE_PWM_PORT     GPIOB
#define SAMPLE_PWM_PIN      10u
#define SAMPLE_PWM_AF       1u
#define SAMPLE_ARR          (SYSCLK_HZ / FS_HZ - 1u)          /* 1699 */
#define SAMPLE_HALF_CNT     ((SAMPLE_ARR + 1u) / 2u)          /* 850 (+5.00 us) */
#define SAMPLE_CCR2         SAMPLE_HALF_CNT
#define SAMPLE_CCR3         SAMPLE_HALF_CNT
_Static_assert(SAMPLE_ARR == 1699u, "TIM2 ARR for 170 MHz / 100 kHz");

/* Set / clear one pin with a single atomic store to BSRR. */
#define PIN_HIGH(port, pin)  ((port)->BSRR = (1u << (pin)))
#define PIN_LOW(port, pin)   ((port)->BSRR = (1u << ((pin) + 16u)))

/* ------------------------------------------------------------------------ *
 *  Interrupt priorities (D22/D41, D31). Lower number = more urgent. Priority
 *  grouping is set so all 4 bits are pre-emption bits: a lower number always
 *  interrupts a higher one.
 *
 *  Worst-case reasoning (cost per call is an estimate until measured):
 *  - LPUART1 (1) pre-empts everything else. RX interrupts on "FIFO not
 *    empty" (~1 call per received command byte) and TX on the 7/8-empty
 *    FIFO threshold (TXFTIE, D41: 1 byte left in the 8-byte FIFO, refilling
 *    up to 7 bytes per call, ~13.2k calls/s at 921600 baud).
 *  - The DMA ISR (2) must finish within B / f_s = 640 us (D21). In a 640 us
 *    block at full duplex, LPUART1 takes <= ~9 TX calls + ~59 RX calls (and
 *    during a 32 KB capture dump, ~9 TX calls and 0 RX calls: < 2 % of the
 *    block). The DMA ISR's own work fits comfortably in the rest. The D23
 *    checks and DWT entry-to-exit timing (including pre-emption) verify it.
 *  - Not the other order: with the FIFO on, RX holds 8 bytes in the FIFO plus
 *    1 in RDR (RM0440 LPUART_ISR, RXFF note), so it tolerates ~9 byte times (~98 us)
 *    of delay before an overrun, less than one DSP block.
 *  - SysTick (15) only increments the ms tick, so it can always wait.
 * ------------------------------------------------------------------------ */
#define IRQ_PRIO_LPUART1    1u
#define IRQ_PRIO_DMA_ADC    2u
#define IRQ_PRIO_SYSTICK    15u

/* NVIC_SetPriorityGrouping argument for "4 bits pre-emption, 0 bits sub-priority". */
#define NVIC_GROUPING_4_0   3u

#endif /* BOARD_H */
