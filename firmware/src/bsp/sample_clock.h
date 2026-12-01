/*
 * sample_clock.h - TIM2 sample clock (D27, refined by D43).
 *
 * TIM2 counts at SYSCLK with PSC = 0 and ARR = SYSCLK / f_s - 1 (10 us period):
 *   - Update event (TRGO, MMS = 010) triggers DAC1_CH1 at t = 0.
 *   - CH2 runs PWM mode 2 at 50 % duty (CCR2 = 850), so its rising edge at
 *     t = +5.00 us triggers ADC1+ADC2 (EXTSEL = TIM2_CH2) after the buffered
 *     DAC output has finished settling.
 *   - CH3 runs PWM mode 2 at 50 % duty on PB10 (CCR3 = 850): PB10 idles low
 *     while stopped, its rising edge marks every ADC sample instant on the
 *     logic analyzer, and its falling edge marks every DAC TRGO instant.
 *
 * sample_clock_init() configures everything with MMS = 0 during shadow-register
 * preload so no spurious TRGO is emitted at boot. sample_clock_start() resets
 * CNT = 0 via UG (firing DAC TRGO #0) and starts the counter (+5 us to ADC #0).
 */
#ifndef SAMPLE_CLOCK_H
#define SAMPLE_CLOCK_H

#include <stdbool.h>
#include <stdint.h>

void sample_clock_init(void);   /* clocks, PB10 alternate function, TIM2 config; stopped */
void sample_clock_start(void);  /* enable the counter; trigger output starts */
void sample_clock_stop(void);
bool sample_clock_running(void);

/* Sample rate this clock produces at the current SystemCoreClock. Equals
 * FS_HZ at 170 MHz; about 9.4 kHz if the clock is held at HSI16 (safe mode). */
uint32_t sample_clock_expected_hz(void);

#endif /* SAMPLE_CLOCK_H */
