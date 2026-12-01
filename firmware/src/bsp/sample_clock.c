/*
 * sample_clock.c - see sample_clock.h
 */
#include "sample_clock.h"
#include "board.h"

/* OCxM = 0111 selects PWM mode 2: output low while CNT < CCRx, high while
 * CNT >= CCRx. With CCR2 = CCR3 = 850, both channels idle low at CNT = 0,
 * rise at +5.00 us (ADC trigger), and fall at wrap 1699 -> 0 (DAC TRGO). */
#define OC2M_PWM_MODE2  (TIM_CCMR1_OC2M_2 | TIM_CCMR1_OC2M_1 | TIM_CCMR1_OC2M_0)
#define OC3M_PWM_MODE2  (TIM_CCMR2_OC3M_2 | TIM_CCMR2_OC3M_1 | TIM_CCMR2_OC3M_0)

void sample_clock_init(void)
{
    /* Clocks: the timer, and the GPIO port for PB10. */
    RCC->APB1ENR1 |= RCC_APB1ENR1_TIM2EN;
    RCC->AHB2ENR  |= RCC_AHB2ENR_GPIOBEN;
    (void)RCC->APB1ENR1;                 /* read back so the enables have taken effect */
    (void)RCC->AHB2ENR;

    /* PB10: alternate function, push-pull, high speed, no pull. */
    SAMPLE_PWM_PORT->MODER   = (SAMPLE_PWM_PORT->MODER & ~(3u << (2u * SAMPLE_PWM_PIN)))
                               | (2u << (2u * SAMPLE_PWM_PIN));
    SAMPLE_PWM_PORT->OTYPER &= ~(1u << SAMPLE_PWM_PIN);
    SAMPLE_PWM_PORT->OSPEEDR = (SAMPLE_PWM_PORT->OSPEEDR & ~(3u << (2u * SAMPLE_PWM_PIN)))
                               | (2u << (2u * SAMPLE_PWM_PIN));
    SAMPLE_PWM_PORT->PUPDR  &= ~(3u << (2u * SAMPLE_PWM_PIN));
    /* AFR[1] holds pins 8..15, four bits each. */
    SAMPLE_PWM_PORT->AFR[1] = (SAMPLE_PWM_PORT->AFR[1] & ~(0xFu << (4u * (SAMPLE_PWM_PIN - 8u))))
                              | (SAMPLE_PWM_AF << (4u * (SAMPLE_PWM_PIN - 8u)));

    /* Counter: stopped, up-counting, auto-reload preloaded, MMS = 0 while
     * loading shadow registers so UG below does not emit a spurious TRGO. */
    SAMPLE_TIM->CR1   = TIM_CR1_ARPE;
    SAMPLE_TIM->CR2   = 0u;
    SAMPLE_TIM->PSC   = 0u;              /* count at SYSCLK (APB1 prescaler is 1, see clock.c) */
    SAMPLE_TIM->ARR   = SAMPLE_ARR;

    /* CH2 (internal ADC12 trigger) and CH3 (PB10 marker): PWM mode 2, 50 % duty. */
    SAMPLE_TIM->CCR2  = SAMPLE_CCR2;
    SAMPLE_TIM->CCR3  = SAMPLE_CCR3;
    SAMPLE_TIM->CCMR1 = OC2M_PWM_MODE2 | TIM_CCMR1_OC2PE;
    SAMPLE_TIM->CCMR2 = OC3M_PWM_MODE2 | TIM_CCMR2_OC3PE;
    SAMPLE_TIM->CCER  = TIM_CCER_CC2E | TIM_CCER_CC3E;

    /* Load PSC/ARR/CCR2/CCR3 now with CNT = 0 (CH2 and PB10 stay low). */
    SAMPLE_TIM->EGR   = TIM_EGR_UG;
    SAMPLE_TIM->SR    = 0u;              /* clear the update flag that UG just set */

    /* TRGO = update event (MMS = 010): triggers DAC1_CH1 at each period start. */
    SAMPLE_TIM->CR2   = TIM_CR2_MMS_1;
}

void sample_clock_start(void)
{
    /* Reset CNT = 0 and emit TRGO #0 (DAC sample 0); +5 us later CH2 rises for ADC #0. */
    SAMPLE_TIM->EGR  = TIM_EGR_UG;
    SAMPLE_TIM->SR   = 0u;
    SAMPLE_TIM->CR1 |= TIM_CR1_CEN;
}

void sample_clock_stop(void)
{
    SAMPLE_TIM->CR1 &= ~TIM_CR1_CEN;
    SAMPLE_TIM->CNT  = 0u;               /* CNT < CCR2/CCR3 -> CH2 and PB10 idle low, no TRGO */
}

bool sample_clock_running(void)
{
    return (SAMPLE_TIM->CR1 & TIM_CR1_CEN) != 0u;
}

uint32_t sample_clock_expected_hz(void)
{
    return SystemCoreClock / (SAMPLE_TIM->PSC + 1u) / (SAMPLE_TIM->ARR + 1u);
}
