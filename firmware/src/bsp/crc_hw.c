/*
 * crc_hw.c - see crc_hw.h
 */
#include "crc_hw.h"
#include "crc32.h"
#include "stm32g4xx.h"

#define SELF_TEST_WORDS 64u

void crc_hw_init(void)
{
    RCC->AHB1ENR |= RCC_AHB1ENR_CRCEN;
    (void)RCC->AHB1ENR;
    CRC->POL  = 0x04C11DB7u;
    CRC->INIT = 0xFFFFFFFFu;
    /* POLYSIZE = 00 (32 bit), REV_IN = 11 (bit reversal by word), REV_OUT = 1. */
    CRC->CR   = CRC_CR_REV_IN_0 | CRC_CR_REV_IN_1 | CRC_CR_REV_OUT;
}

void crc_hw_begin(void)
{
    CRC->CR |= CRC_CR_RESET;                   /* DR <- INIT; self-clearing */
}

void crc_hw_feed(const uint32_t *words, size_t n_words)
{
    for (size_t i = 0u; i < n_words; i++) {
        CRC->DR = words[i];
    }
}

uint32_t crc_hw_end(void)
{
    return ~CRC->DR;
}

bool crc_hw_self_test(uint32_t *hw, uint32_t *sw)
{
    static uint32_t pattern[SELF_TEST_WORDS];
    uint32_t x = 0x12345678u;
    for (size_t i = 0u; i < SELF_TEST_WORDS; i++) {
        x = x * 1664525u + 1013904223u;        /* LCG: varied bytes incl. high bits */
        pattern[i] = x;
    }
    pattern[0] = 0x34333231u;                  /* "1234" */

    crc_hw_begin();
    crc_hw_feed(pattern, SELF_TEST_WORDS);
    uint32_t h = crc_hw_end();
    uint32_t s = crc32_update(0u, pattern, sizeof pattern);

    /* A second, chained run must give the same result (begin really resets). */
    crc_hw_begin();
    crc_hw_feed(pattern, SELF_TEST_WORDS / 2u);
    crc_hw_feed(&pattern[SELF_TEST_WORDS / 2u], SELF_TEST_WORDS / 2u);
    uint32_t h2 = crc_hw_end();

    if (hw != NULL) { *hw = h; }
    if (sw != NULL) { *sw = s; }
    return (h == s) && (h2 == h);
}
