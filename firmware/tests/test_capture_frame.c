/*
 * test_capture_frame.c - D35 capture header layout, text line and the
 * non-blocking chunk cursor used to stream a frame through the TX ring.
 */
#include "test.h"
#include "capture_frame.h"
#include "crc32.h"

#include <string.h>

static uint32_t get_u32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

int main(void)
{
    /* Header: every field at its documented little-endian offset. */
    capture_info_t info = {
        .n_pairs = CAPTURE_PAIRS, .fs_hz = 100000u, .delta = 0x02900000u,
        .phase0 = 0x89ABCDEFu, .amp = -2, .seq = 7u,
        .alt_err = 1u, .adc_ovr = 2u, .cndtr_err = 3u, .dma_err = 4u, .dac_udr = 5u,
    };
    uint8_t hdr[CAPTURE_HDR_SIZE];
    memset(hdr, 0xAA, sizeof hdr);
    capture_header_pack(hdr, &info);

    CHECK(hdr[0] == 'L' && hdr[1] == 'K' && hdr[2] == 'C' && hdr[3] == 'P');
    CHECK(hdr[4] == CAPTURE_VERSION && hdr[5] == 0u);
    CHECK(hdr[6] == CAPTURE_HDR_SIZE && hdr[7] == 0u);
    CHECK_EQ_U32(get_u32(&hdr[8]),  4u * CAPTURE_PAIRS);
    CHECK_EQ_U32(get_u32(&hdr[12]), CAPTURE_PAIRS);
    CHECK_EQ_U32(get_u32(&hdr[16]), 100000u);
    CHECK_EQ_U32(get_u32(&hdr[20]), 0x02900000u);
    CHECK(hdr[24] == 0xEFu && hdr[25] == 0xCDu && hdr[26] == 0xABu && hdr[27] == 0x89u);
    CHECK_EQ_U32(get_u32(&hdr[28]), 0xFFFFFFFEu);
    CHECK_EQ_U32(get_u32(&hdr[32]), 7u);
    for (uint32_t i = 0u; i < 5u; i++) {
        CHECK_EQ_U32(get_u32(&hdr[36u + 4u * i]), i + 1u);
    }
    CHECK_EQ_U32(get_u32(&hdr[56]), 0u);
    CHECK_EQ_U32(capture_frame_bytes(CAPTURE_PAIRS), 60u + 32768u + 4u);

    /* Text line. */
    char line[CAPTURE_LINE_MAX];
    size_t ll = capture_line_format(line, 32832u);
    CHECK(ll == strlen("#CAPTURE 32832\n"));
    CHECK(strcmp(line, "#CAPTURE 32832\n") == 0);
    CHECK(capture_line_format(line, 0u) == 11u && strcmp(line, "#CAPTURE 0\n") == 0);
    CHECK(capture_line_format(line, 4294967295u) == 20u);
    CHECK(strcmp(line, "#CAPTURE 4294967295\n") == 0);

    /* Chunk cursor: stream into a sink under varying free space; the result
     * must equal line + header + payload + trailer exactly. */
    static uint32_t payload[257];
    for (uint32_t i = 0u; i < 257u; i++) { payload[i] = i * 0x01010101u + 3u; }
    uint8_t trailer[4] = { 1u, 2u, 3u, 4u };
    static const size_t frees[] = { 0u, 1u, 7u, 5u, 64u, 3u, 1000u, 2u, 13u };

    for (size_t start = 0u; start < sizeof frees / sizeof frees[0]; start++) {
        capture_tx_t tx;
        capture_tx_init(&tx, line, ll, hdr, (const uint8_t *)payload, sizeof payload, trailer);
        static uint8_t sink[2048];
        size_t got = 0u;
        size_t k = start;
        for (int guard = 0; guard < 100000 && !capture_tx_done(&tx); guard++) {
            size_t fr = frees[k++ % (sizeof frees / sizeof frees[0])];
            const uint8_t *p = NULL;
            size_t n = capture_tx_next(&tx, fr, &p);
            CHECK(n <= fr);
            if (tx.seg == 0u && n != 0u) { CHECK(n == ll); }    /* line only whole */
            if (n != 0u) {
                memcpy(&sink[got], p, n);
                got += n;
                capture_tx_advance(&tx, n);
            }
        }
        CHECK(capture_tx_done(&tx));
        CHECK(got == ll + CAPTURE_HDR_SIZE + sizeof payload + 4u);
        CHECK(memcmp(sink, line, ll) == 0);
        CHECK(memcmp(&sink[ll], hdr, CAPTURE_HDR_SIZE) == 0);
        CHECK(memcmp(&sink[ll + CAPTURE_HDR_SIZE], payload, sizeof payload) == 0);
        CHECK(memcmp(&sink[ll + CAPTURE_HDR_SIZE + sizeof payload], trailer, 4u) == 0);
        const uint8_t *p = NULL;
        CHECK(capture_tx_next(&tx, 100u, &p) == 0u);
    }

    /* Empty segments are skipped (no stall on a zero-length line). */
    capture_tx_t tx;
    capture_tx_init(&tx, line, 0u, hdr, (const uint8_t *)payload, 0u, trailer);
    const uint8_t *p = NULL;
    CHECK(capture_tx_next(&tx, 100u, &p) == CAPTURE_HDR_SIZE && p == hdr);
    capture_tx_advance(&tx, CAPTURE_HDR_SIZE);
    CHECK(capture_tx_next(&tx, 100u, &p) == 4u && p == trailer);
    capture_tx_advance(&tx, 4u);
    CHECK(capture_tx_done(&tx));

    /* The hardware CRC (32-bit LE words) must equal the byte-wise zlib CRC of
     * the same bytes; check the reference splits cleanly at the header/payload
     * boundary, which is how the trailer is defined. */
    uint32_t c_all = crc32_update(0u, hdr, sizeof hdr);
    c_all = crc32_update(c_all, payload, sizeof payload);
    uint8_t joined[CAPTURE_HDR_SIZE + sizeof payload];
    memcpy(joined, hdr, sizeof hdr);
    memcpy(&joined[sizeof hdr], payload, sizeof payload);
    CHECK_EQ_U32(crc32_update(0u, joined, sizeof joined), c_all);

    return TEST_SUMMARY();
}
