/*
 * test_parse.c - unsigned 32-bit decimal/hex command argument parser.
 */
#include "test.h"
#include "parse.h"

int main(void)
{
    uint32_t v = 99u;

    /* Valid decimal inputs, including leading zeros (never treated as octal). */
    CHECK(parse_u32("0", &v) && v == 0u);
    CHECK(parse_u32("00", &v) && v == 0u);
    CHECK(parse_u32("08", &v) && v == 8u);
    CHECK(parse_u32("0100", &v) && v == 100u);
    CHECK(parse_u32("921600", &v) && v == 921600u);
    CHECK(parse_u32("4294967295", &v) && v == UINT32_MAX);

    /* Valid 0x / 0X hexadecimal inputs. */
    CHECK(parse_u32("0x0", &v) && v == 0u);
    CHECK(parse_u32("0X00", &v) && v == 0u);
    CHECK(parse_u32("0xdeadBEEF", &v) && v == 0xDEADBEEFu);
    CHECK(parse_u32("0xFFFFFFFF", &v) && v == UINT32_MAX);

    /* Overflow boundaries (including values that fit in 64-bit unsigned long). */
    CHECK(!parse_u32("4294967296", &v));
    CHECK(!parse_u32("5000000000", &v));
    CHECK(!parse_u32("18446744073709551615", &v));
    CHECK(!parse_u32("0x100000000", &v));

    /* Malformed, empty, signed, whitespace-padded, or NULL inputs. */
    CHECK(!parse_u32(NULL, &v));
    CHECK(!parse_u32("10", NULL));
    CHECK(!parse_u32("", &v));
    CHECK(!parse_u32("0x", &v));
    CHECK(!parse_u32("0X", &v));
    CHECK(!parse_u32("-1", &v));
    CHECK(!parse_u32("+1", &v));
    CHECK(!parse_u32(" 10", &v));
    CHECK(!parse_u32("10 ", &v));
    CHECK(!parse_u32("12a", &v));
    CHECK(!parse_u32("0x12g", &v));

    /* parse_milli: decimal with up to 3 fraction digits -> thousandths. */
    CHECK(parse_milli("1000", &v) && v == 1000000u);
    CHECK(parse_milli("1000.5", &v) && v == 1000500u);
    CHECK(parse_milli("0.125", &v) && v == 125u);
    CHECK(parse_milli("12.", &v) && v == 12000u);
    CHECK(parse_milli(".5", &v) && v == 500u);
    CHECK(parse_milli("4294967.295", &v) && v == UINT32_MAX);
    CHECK(!parse_milli("4294967.296", &v));
    CHECK(!parse_milli("4294968", &v));
    CHECK(!parse_milli("99999999999", &v));
    CHECK(!parse_milli("1.2345", &v));
    CHECK(!parse_milli("", &v));
    CHECK(!parse_milli(".", &v));
    CHECK(!parse_milli("1.2.3", &v));
    CHECK(!parse_milli("-1", &v));
    CHECK(!parse_milli("0x10", &v));
    CHECK(!parse_milli(" 1", &v));
    CHECK(!parse_milli(NULL, &v));
    CHECK(!parse_milli("1", NULL));

    bool b = false;
    CHECK(parse_bool("1", &b) && b);
    CHECK(parse_bool("on", &b) && b);
    CHECK(parse_bool("ON", &b) && b);
    CHECK(parse_bool("0", &b) && !b);
    CHECK(parse_bool("off", &b) && !b);
    CHECK(parse_bool("Off", &b) && !b);
    CHECK(!parse_bool("", &b));
    CHECK(!parse_bool("o", &b));
    CHECK(!parse_bool("of", &b));
    CHECK(!parse_bool("offf", &b));
    CHECK(!parse_bool("onn", &b));
    CHECK(!parse_bool("2", &b));
    CHECK(!parse_bool("10", &b));
    CHECK(!parse_bool(NULL, &b));

    /* Check the new 64-bit macros in test.h as well. */
    CHECK_EQ_I64(-(INT64_C(1) << 40), -1099511627776LL);
    CHECK_EQ_U64(UINT64_C(0x123456789ABCDEF0), UINT64_C(0x123456789ABCDEF0));

    return TEST_SUMMARY();
}
