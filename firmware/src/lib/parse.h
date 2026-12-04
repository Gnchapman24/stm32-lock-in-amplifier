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

/* Parse a non-negative decimal with up to three fraction digits ("1000",
 * "1000.5", "0.125", "12.") into thousandths (*out = value * 1000). Hex,
 * signs, whitespace, more than three fraction digits, and results above
 * UINT32_MAX are rejected. Used for frequencies in Hz -> mHz. */
static inline bool parse_milli(const char *str, uint32_t *out)
{
    if (str == NULL || out == NULL || *str == '\0') {
        return false;
    }
    uint64_t acc = 0u;
    unsigned ndig = 0u, nfrac = 0u;
    bool dot = false;
    for (const char *p = str; *p != '\0'; p++) {
        char c = *p;
        if (c == '.' && !dot) {
            dot = true;
            continue;
        }
        if (c < '0' || c > '9') {
            return false;
        }
        if (dot) {
            if (++nfrac > 3u) {
                return false;
            }
        }
        ndig++;
        acc = acc * 10u + (uint64_t)(c - '0');
        if (acc > UINT32_MAX) {
            return false;
        }
    }
    if (ndig == 0u) {
        return false;
    }
    for (; nfrac < 3u; nfrac++) {
        acc *= 10u;
    }
    if (acc > UINT32_MAX) {
        return false;
    }
    *out = (uint32_t)acc;
    return true;
}

/* Parse "1"/"on" -> true and "0"/"off" -> false (case-insensitive). */
static inline bool parse_bool(const char *str, bool *out)
{
    if (str == NULL || out == NULL) {
        return false;
    }
    char a = str[0], b = (a != '\0') ? str[1] : '\0', c = (b != '\0') ? str[2] : '\0';
    a = (char)(a | 0x20); b = (char)(b | 0x20); c = (char)(c | 0x20);
    if ((str[0] == '1' && str[1] == '\0')
        || (a == 'o' && b == 'n' && str[2] == '\0')) {
        *out = true;
        return true;
    }
    if ((str[0] == '0' && str[1] == '\0')
        || (a == 'o' && b == 'f' && c == 'f' && str[2] != '\0' && str[3] == '\0')) {
        *out = false;
        return true;
    }
    return false;
}

#endif /* PARSE_H */
