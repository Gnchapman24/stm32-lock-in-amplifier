/*
 * cordic.c - see cordic.h
 */
#include "cordic.h"
#include "stm32g4xx_ll_cordic.h"

void cordic_init(void)
{
    RCC->AHB1ENR |= RCC_AHB1ENR_CORDICEN;
    (void)RCC->AHB1ENR;                 /* read back so clock enable takes effect */

    /* Hardware reset guarantees ARG2 = +1 (0x7FFFFFFF) and clears any unread
     * RRDY result left over from a warm reset or debugger session. */
    RCC->AHB1RSTR |=  RCC_AHB1RSTR_CORDICRST;
    RCC->AHB1RSTR &= ~RCC_AHB1RSTR_CORDICRST;

    LL_CORDIC_Config(CORDIC,
                     LL_CORDIC_FUNCTION_COSINE,
                     LL_CORDIC_PRECISION_6CYCLES,
                     LL_CORDIC_SCALE_0,
                     LL_CORDIC_NBWRITE_1,
                     LL_CORDIC_NBREAD_2,
                     LL_CORDIC_INSIZE_32BITS,
                     LL_CORDIC_OUTSIZE_32BITS);
}
