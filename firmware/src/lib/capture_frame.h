/*
 * capture_frame.h - burst-capture frame encoding (decisions D24, D34, D35).
 *
 * A frame on the wire, after the text line "#CAPTURE <frame_bytes>\n":
 *
 *     header   CAPTURE_HDR_SIZE bytes, little-endian, layout below
 *     payload  n_pairs raw packed uint32_t ADC words (ADC1 low half, ADC2 high)
 *     trailer  uint32_t zlib CRC-32 over header + payload
 *
 * Header layout (byte offsets, all fields little-endian):
 *      0  u32 magic        CAPTURE_MAGIC ("LKCP" as bytes)
 *      4  u16 version      CAPTURE_VERSION
 *      6  u16 header_size  CAPTURE_HDR_SIZE
 *      8  u32 payload_len  bytes of payload (4 * n_pairs)
 *     12  u32 n_pairs
 *     16  u32 fs_hz        sample rate
 *     20  u32 delta        NCO phase increment per sample (2^32 = one cycle)
 *     24  u32 phase0       NCO phase of the DAC code aligned with ADC sample 0
 *     28  i32 amp          DAC peak amplitude in codes
 *     32  u32 seq          capture sequence number since boot
 *     36  u32 alt_err      D23 counters at the end of the capture
 *     40  u32 adc_ovr
 *     44  u32 cndtr_err
 *     48  u32 dma_err
 *     52  u32 dac_udr
 *     56  u32 reserved     0
 *
 * The size is a multiple of 4 so the MCU can feed header and payload to the
 * hardware CRC unit with 32-bit writes only (RM0440, CRC calculation unit).
 *
 * capture_tx_* is a hardware-free cursor that walks the frame's segments and
 * hands out the next chunk no bigger than the free space the caller reports,
 * so the main loop can stream 32 KB through a 2 KB TX ring without blocking.
 */
#ifndef CAPTURE_FRAME_H
#define CAPTURE_FRAME_H

#include <stddef.h>
#include <stdint.h>

#define CAPTURE_MAGIC     0x50434B4Cu   /* bytes 'L' 'K' 'C' 'P' */
#define CAPTURE_VERSION   1u
#define CAPTURE_HDR_SIZE  60u
#define CAPTURE_PAIRS     8192u
#define CAPTURE_LINE_MAX  32u           /* "#CAPTURE <n>\n" incl. terminator */

_Static_assert(CAPTURE_HDR_SIZE % 4u == 0u, "header must be whole 32-bit words for CRC->DR");

typedef struct {
    uint32_t n_pairs;
    uint32_t fs_hz;
    uint32_t delta;
    uint32_t phase0;
    int32_t  amp;
    uint32_t seq;
    uint32_t alt_err;
    uint32_t adc_ovr;
    uint32_t cndtr_err;
    uint32_t dma_err;
    uint32_t dac_udr;
} capture_info_t;

/* Pack the header as explicit little-endian bytes (independent of struct layout). */
void capture_header_pack(uint8_t out[CAPTURE_HDR_SIZE], const capture_info_t *info);

/* Total frame bytes after the text line: header + payload + CRC trailer. */
static inline uint32_t capture_frame_bytes(uint32_t n_pairs)
{
    return CAPTURE_HDR_SIZE + 4u * n_pairs + 4u;
}

/* Write "#CAPTURE <frame_bytes>\n" into buf; returns its length (no NUL counted). */
size_t capture_line_format(char buf[CAPTURE_LINE_MAX], uint32_t frame_bytes);

#define CAPTURE_TX_SEGS 4u

typedef struct {
    const uint8_t *seg_ptr[CAPTURE_TX_SEGS];
    size_t         seg_len[CAPTURE_TX_SEGS];
    unsigned       seg;          /* current segment */
    size_t         off;          /* offset within it */
} capture_tx_t;

/* Segments: text line (sent only whole), header, payload, trailer. */
void capture_tx_init(capture_tx_t *tx,
                     const char *line, size_t line_len,
                     const uint8_t *hdr, const uint8_t *payload, size_t payload_len,
                     const uint8_t trailer[4]);

/* Next chunk of at most max_len bytes; returns its length (0 = wait or done).
 * The text line segment is only handed out whole. Call capture_tx_advance()
 * with the number of bytes actually written. */
size_t capture_tx_next(const capture_tx_t *tx, size_t max_len, const uint8_t **ptr);
void   capture_tx_advance(capture_tx_t *tx, size_t n);
int    capture_tx_done(const capture_tx_t *tx);

#endif /* CAPTURE_FRAME_H */
