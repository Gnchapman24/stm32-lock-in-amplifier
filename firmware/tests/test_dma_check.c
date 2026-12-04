/*
 * test_dma_check.c - host unit tests for D23 alternation & CNDTR boundary checks.
 */
#include "dma_check.h"
#include "test.h"

static void test_cndtr_boundaries_b64(void)
{
    const uint32_t B = 64u;

    /* Half 0 (HT): valid CNDTR is [1 .. 64]. */
    CHECK(!dma_cndtr_ok(0u,   B, 0u));
    CHECK( dma_cndtr_ok(1u,   B, 0u));
    CHECK( dma_cndtr_ok(2u,   B, 0u));
    CHECK( dma_cndtr_ok(63u,  B, 0u));
    CHECK( dma_cndtr_ok(64u,  B, 0u));
    CHECK(!dma_cndtr_ok(65u,  B, 0u));
    CHECK(!dma_cndtr_ok(127u, B, 0u));
    CHECK(!dma_cndtr_ok(128u, B, 0u));
    CHECK(!dma_cndtr_ok(129u, B, 0u));

    /* Half 1 (TC): valid CNDTR is [65 .. 128]. */
    CHECK(!dma_cndtr_ok(0u,   B, 1u));
    CHECK(!dma_cndtr_ok(1u,   B, 1u));
    CHECK(!dma_cndtr_ok(64u,  B, 1u));
    CHECK( dma_cndtr_ok(65u,  B, 1u));
    CHECK( dma_cndtr_ok(66u,  B, 1u));
    CHECK( dma_cndtr_ok(127u, B, 1u));
    CHECK( dma_cndtr_ok(128u, B, 1u));
    CHECK(!dma_cndtr_ok(129u, B, 1u));
    CHECK(!dma_cndtr_ok(UINT32_MAX, B, 1u));

    /* Invalid half or block_len. */
    CHECK(!dma_cndtr_ok(32u,  B,  2u));
    CHECK(!dma_cndtr_ok(1u,   0u, 0u));
    CHECK(!dma_cndtr_ok(1u,   UINT32_MAX, 0u));
}

static void test_alternation(void)
{
    dma_alt_state_t st;
    uint8_t half = 99u;

    dma_alt_init(&st);

    /* Normal alternating sequence: HT -> TC -> HT -> TC. */
    CHECK(dma_alt_check(&st, true,  false, &half));
    CHECK_EQ_U32(half, 0u);
    CHECK(dma_alt_check(&st, false, true,  &half));
    CHECK_EQ_U32(half, 1u);
    CHECK(dma_alt_check(&st, true,  false, &half));
    CHECK_EQ_U32(half, 0u);
    CHECK(dma_alt_check(&st, false, true,  &half));
    CHECK_EQ_U32(half, 1u);

    /* Repeated TC (missed an HT): fails once, then resyncs to expect HT. */
    CHECK(!dma_alt_check(&st, false, true, &half));
    CHECK_EQ_U32(half, 1u);
    CHECK(dma_alt_check(&st, true,  false, &half));
    CHECK_EQ_U32(half, 0u);

    /* Both HT and TC set simultaneously: fails and resyncs to expect TC. */
    CHECK(!dma_alt_check(&st, true,  true,  &half));
    CHECK_EQ_U32(half, 0u);
    CHECK(dma_alt_check(&st, false, true,  &half));
    CHECK_EQ_U32(half, 1u);

    /* Neither flag set: spurious IRQ -> fails without changing expected_half. */
    CHECK(!dma_alt_check(&st, false, false, &half));
    CHECK(dma_alt_check(&st, true,  false, &half));
    CHECK_EQ_U32(half, 0u);

    /* Starting with TC first (out of order) fails. */
    dma_alt_init(&st);
    CHECK(!dma_alt_check(&st, false, true, &half));
    CHECK_EQ_U32(half, 1u);
}

int main(void)
{
    test_cndtr_boundaries_b64();
    test_alternation();
    return TEST_SUMMARY();
}
