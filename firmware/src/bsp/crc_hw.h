/*
 * crc_hw.h - G474 hardware CRC unit configured for the zlib CRC-32 (D35).
 *
 * Polynomial 0x04C11DB7 (reset default), POLYSIZE = 32 bit, INIT = 0xFFFFFFFF,
 * REV_IN = bit reversal by word, REV_OUT = 1. Data is written as 32-bit words
 * whose little-endian byte order equals the byte stream, so bit-reversing the
 * whole word makes byte 0 enter first, LSB first - the zlib bit order. The unit
 * has no final XOR, so the result is ~CRC->DR (RM0440, CRC calculation unit:
 * CRC_CR REV_IN / REV_OUT, CRC_INIT).
 *
 * crc_hw_self_test() compares this against the software reference
 * crc32_update() (src/lib/crc32.c) on a word-multiple pattern.
 */
#ifndef CRC_HW_H
#define CRC_HW_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

void     crc_hw_init(void);

/* Running CRC over several word blocks: begin, feed..., end returns zlib CRC. */
void     crc_hw_begin(void);
void     crc_hw_feed(const uint32_t *words, size_t n_words);
uint32_t crc_hw_end(void);

/* Returns true if hardware and software CRC agree; both values are returned. */
bool     crc_hw_self_test(uint32_t *hw, uint32_t *sw);

#endif /* CRC_HW_H */
