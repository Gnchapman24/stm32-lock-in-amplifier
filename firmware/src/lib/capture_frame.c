/*
 * capture_frame.c - see capture_frame.h
 */
#include "capture_frame.h"

static void put_u16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

static void put_u32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

void capture_header_pack(uint8_t out[CAPTURE_HDR_SIZE], const capture_info_t *info)
{
    put_u32(&out[0],  CAPTURE_MAGIC);
    put_u16(&out[4],  (uint16_t)CAPTURE_VERSION);
    put_u16(&out[6],  (uint16_t)CAPTURE_HDR_SIZE);
    put_u32(&out[8],  4u * info->n_pairs);
    put_u32(&out[12], info->n_pairs);
    put_u32(&out[16], info->fs_hz);
    put_u32(&out[20], info->delta);
    put_u32(&out[24], info->phase0);
    put_u32(&out[28], (uint32_t)info->amp);
    put_u32(&out[32], info->seq);
    put_u32(&out[36], info->alt_err);
    put_u32(&out[40], info->adc_ovr);
    put_u32(&out[44], info->cndtr_err);
    put_u32(&out[48], info->dma_err);
    put_u32(&out[52], info->dac_udr);
    put_u32(&out[56], 0u);
}

size_t capture_line_format(char buf[CAPTURE_LINE_MAX], uint32_t frame_bytes)
{
    static const char prefix[] = "#CAPTURE ";
    size_t n = 0u;
    for (; prefix[n] != '\0'; n++) { buf[n] = prefix[n]; }

    char digits[10];
    size_t nd = 0u;
    do {
        digits[nd++] = (char)('0' + (frame_bytes % 10u));
        frame_bytes /= 10u;
    } while (frame_bytes != 0u);
    while (nd != 0u) { buf[n++] = digits[--nd]; }
    buf[n++] = '\n';
    buf[n] = '\0';
    return n;
}

void capture_tx_init(capture_tx_t *tx,
                     const char *line, size_t line_len,
                     const uint8_t *hdr, const uint8_t *payload, size_t payload_len,
                     const uint8_t trailer[4])
{
    tx->seg_ptr[0] = (const uint8_t *)line;
    tx->seg_len[0] = line_len;
    tx->seg_ptr[1] = hdr;
    tx->seg_len[1] = CAPTURE_HDR_SIZE;
    tx->seg_ptr[2] = payload;
    tx->seg_len[2] = payload_len;
    tx->seg_ptr[3] = trailer;
    tx->seg_len[3] = 4u;
    tx->seg = 0u;
    tx->off = 0u;
    capture_tx_advance(tx, 0u);                 /* skip empty leading segments */
}

int capture_tx_done(const capture_tx_t *tx)
{
    return tx->seg >= CAPTURE_TX_SEGS;
}

size_t capture_tx_next(const capture_tx_t *tx, size_t max_len, const uint8_t **ptr)
{
    if (capture_tx_done(tx)) {
        return 0u;
    }
    size_t left = tx->seg_len[tx->seg] - tx->off;
    if (tx->seg == 0u && left > max_len) {
        return 0u;                              /* the text line goes out whole */
    }
    size_t n = (left < max_len) ? left : max_len;
    *ptr = tx->seg_ptr[tx->seg] + tx->off;
    return n;
}

void capture_tx_advance(capture_tx_t *tx, size_t n)
{
    while (n != 0u && !capture_tx_done(tx)) {
        size_t left = tx->seg_len[tx->seg] - tx->off;
        size_t step = (n < left) ? n : left;
        tx->off += step;
        n -= step;
        if (tx->off == tx->seg_len[tx->seg]) {
            tx->seg++;
            tx->off = 0u;
        }
    }
    /* Skip empty segments so done() is exact. */
    while (!capture_tx_done(tx) && tx->seg_len[tx->seg] == 0u) {
        tx->seg++;
    }
}
