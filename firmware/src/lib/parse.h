/*
 * parse.h - portable unsigned integer parsing for console / SCPI commands.
 *
 * Kept in src/lib/ (no hardware dependency) so host unit tests check both
 * 32-bit boundary values and rejection of malformed inputs on 64-bit hosts.
 */
#ifndef PARSE_H
#define PARSE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Parse a non-empty decimal ("0", "0100", "4294967295") or 0x-prefixed hex
 * ("0x0", "0xFFFFFFFF") string into *out. Leading whitespace, signs ('+'/'-'),
 * octal interpretation of leading zeros, trailing junk, and values > UINT32_MAX
 * are all rejected. */
static inline bool parse_u32(const char *str, uint32_t *out)
{
    if (str == NULL || out == NULL || *str == '\0') {
        return false;
    }

    uint32_t base = 10u;
    if (str[0] == '0' && (str[1] == 'x' || str[1] == 'X')) {
        base = 16u;
        str += 2;
        if (*str == '\0') {
            return false;
        }
    }

    uint64_t acc = 0u;
    for (const char *p = str; *p != '\0'; p++) {
        uint32_t digit;
        char c = *p;
        if (c >= '0' && c <= '9') {
            digit = (uint32_t)(c - '0');
        } else if (base == 16u && c >= 'a' && c <= 'f') {
            digit = 10u + (uint32_t)(c - 'a');
        } else if (base == 16u && c >= 'A' && c <= 'F') {
            digit = 10u + (uint32_t)(c - 'A');
        } else {
            return false;
        }
        acc = acc * base + digit;
        if (acc > UINT32_MAX) {
            return false;
        }
    }

    *out = (uint32_t)acc;
    return true;
}

#endif /* PARSE_H */
