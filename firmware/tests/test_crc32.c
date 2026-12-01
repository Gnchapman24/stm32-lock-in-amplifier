/*
 * test_crc32.c - the software CRC-32 matches zlib (D35).
 */
#include "test.h"
#include "crc32.h"

#include <string.h>

int main(void)
{
    /* The standard check value: catches a wrong polynomial, init, bit order
     * or final XOR immediately. */
    const char *check = "123456789";
    CHECK_EQ_U32(crc32_update(0, check, strlen(check)), CRC32_CHECK_VALUE);

    /* Empty input leaves the CRC unchanged (zlib: crc32(0, "", 0) == 0),
     * including a NULL pointer with len == 0 on a non-zero running CRC. */
    CHECK_EQ_U32(crc32_update(0, "", 0), 0u);
    CHECK_EQ_U32(crc32_update(CRC32_CHECK_VALUE, NULL, 0), CRC32_CHECK_VALUE);

    /* Known zlib values, including all-zero and all-ones byte runs (catches
     * init / final-XOR / bit-reflection bugs on leading or trailing zeros). */
    CHECK_EQ_U32(crc32_update(0, "a", 1), 0xE8B7BE43u);
    CHECK_EQ_U32(crc32_update(0, "The quick brown fox jumps over the lazy dog", 43), 0x414FA339u);
    const uint8_t zeros[4] = { 0u, 0u, 0u, 0u };
    const uint8_t ones[4]  = { 0xFFu, 0xFFu, 0xFFu, 0xFFu };
    CHECK_EQ_U32(crc32_update(0, zeros, sizeof zeros), 0x2144DF1Cu);
    CHECK_EQ_U32(crc32_update(0, ones,  sizeof ones),  0xFFFFFFFFu);

    /* Feeding in chunks gives the same result as all at once, for every split
     * AND one byte at a time. */
    uint8_t buf[256];
    for (unsigned i = 0; i < sizeof buf; i++) { buf[i] = (uint8_t)(i * 37u + 11u); }
    uint32_t whole = crc32_update(0, buf, sizeof buf);
    for (size_t split = 0; split <= sizeof buf; split++) {
        uint32_t c = crc32_update(0, buf, split);
        c = crc32_update(c, buf + split, sizeof buf - split);
        CHECK_EQ_U32(c, whole);
    }
    uint32_t bytewise = 0u;
    for (size_t i = 0; i < sizeof buf; i++) {
        bytewise = crc32_update(bytewise, &buf[i], 1u);
    }
    CHECK_EQ_U32(bytewise, whole);

    return TEST_SUMMARY();
}
