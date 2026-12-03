/*
 * dma_check.h - hardware-free D23 circular-DMA deadline checks.
 *
 * Implements two of the three D23 missed-deadline checks so they can be
 * host-tested at every boundary value (the third check is hardware ADC_ISR.OVR):
 *   1. Strict HT <-> TC alternation (neither both set nor repeated).
 *   2. Exit CNDTR position check for a 2*B circular DMA buffer:
 *      - After processing half 0 (HT): DMA must be in half 1 -> 1 <= CNDTR <= B.
 *      - After processing half 1 (TC): DMA must be in half 0 -> B+1 <= CNDTR <= 2*B.
 *
 * RM0440 section 11.4.4 (circular mode): CNDTR decrements from 2*B down to 1,
 * fires HTIF at CNDTR == B, and reloads to 2*B on TCIF.
 */
#ifndef DMA_CHECK_H
#define DMA_CHECK_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint8_t expected_half;  /* 0 = HT (first half), 1 = TC (second half) */
} dma_alt_state_t;

static inline void dma_alt_init(dma_alt_state_t *st)
{
    st->expected_half = 0u;
}

/*
 * Check HT/TC flags on DMA ISR entry.
 * Returns true if exactly one flag is set and it matches the expected half.
 * Always writes the active half (0 = HT, 1 = TC) to *half_out when at least
 * one flag is set (preferring HT if both are set). Resynchronizes expected_half
 * so a single missed half is counted once rather than on every subsequent ISR.
 */
static inline bool dma_alt_check(dma_alt_state_t *st, bool ht, bool tc,
                                 uint8_t *half_out)
{
    if (!ht && !tc) {
        return false;
    }
    if (ht && tc) {
        if (half_out != (void *)0) {
            *half_out = 0u;
        }
        st->expected_half = 1u;
        return false;
    }
    uint8_t half = ht ? 0u : 1u;
    if (half_out != (void *)0) {
        *half_out = half;
    }
    bool ok = (half == st->expected_half);
    st->expected_half = (uint8_t)(half ^ 1u);
    return ok;
}

/*
 * Check that a circular DMA channel's CNDTR at ISR exit is still inside the
 * OTHER half of a 2*block_len buffer (i.e. DMA has not caught up to the half
 * the ISR just processed).
 */
static inline bool dma_cndtr_ok(uint32_t cndtr, uint32_t block_len, uint8_t half)
{
    if (block_len == 0u || block_len > (UINT32_MAX / 2u)) {
        return false;
    }
    if (half == 0u) {
        /* Processed half 0 (HT): DMA must currently be in half 1. */
        return (cndtr >= 1u) && (cndtr <= block_len);
    }
    if (half == 1u) {
        /* Processed half 1 (TC): DMA must currently be in half 0. */
        return (cndtr > block_len) && (cndtr <= (2u * block_len));
    }
    return false;
}

#endif /* DMA_CHECK_H */
