/*
 * cordic.h - STM32G4 hardware CORDIC q1.31 sin/cos driver (D12, D30, D42).
 *
 * Configured once at boot for:
 *   - FUNC      = COSINE (RES1 = cos, RES2 = sin)
 *   - PRECISION = 6 cycles (24 iterations: full accuracy of the q1.23 core,
 *                 worst-case residual 2^-19 = 4096 Q31 LSBs, RM0440 Table 119)
 *   - SCALE     = 0, NARGS = 0 (1 write: angle; ARG2 modulus stays +1 from reset),
 *     NRES = 1 (2 reads: cos then sin), ARGSIZE = 32-bit, RESSIZE = 32-bit.
 *
 * Ownership (D42): once real-time sampling/excitation is running, CORDIC is
 * owned exclusively by the real-time path. Main-loop code must never touch
 * CORDIC->CSR, WDATA, or RDATA while sample_clock_running() is true.
 */
#ifndef CORDIC_H
#define CORDIC_H

#include <stdint.h>
#include "stm32g4xx.h"

/* Enable the AHB1 clock, pulse CORDICRST so ARG2 = +1 and RRDY = 0 even across
 * warm resets, and write CORDIC->CSR once. */
void cordic_init(void);

/* Compute (sin, cos) in q1.31 for angle_q31 in [-1, 1) <-> [-pi, +pi).
 * Reading CORDIC->RDATA stalls the AHB bus automatically until the 6-cycle
 * calculation completes (RM0440 section 18.3.5 "Zero-overhead mode"); the
 * second read clears RRDY. Both reads are mandatory when NRES = 1. */
static inline void cordic_sincos(int32_t angle_q31, int32_t *sin_q31, int32_t *cos_q31)
{
    CORDIC->WDATA = (uint32_t)angle_q31;
    int32_t c = (int32_t)CORDIC->RDATA;
    int32_t s = (int32_t)CORDIC->RDATA;
    *cos_q31 = c;
    *sin_q31 = s;
}

/* Convenience wrapper for DAC excitation: still reads both RDATA words so RRDY
 * clears cleanly for the next WDATA write. */
static inline int32_t cordic_sin(int32_t angle_q31)
{
    int32_t s, c;
    cordic_sincos(angle_q31, &s, &c);
    (void)c;
    return s;
}

#endif /* CORDIC_H */
