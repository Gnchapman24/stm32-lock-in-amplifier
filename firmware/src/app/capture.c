/*
 * capture.c - see capture.h
 */
#include "capture.h"
#include "adc_in.h"
#include "capture_frame.h"
#include "crc_hw.h"
#include "dac_map.h"
#include "parse.h"
#include "sample_clock.h"
#include "serial_port.h"
#include "tick.h"

#include <string.h>

#define CAPTURE_SETTLE_BLOCKS  16u      /* 10.24 ms after start before capturing */
#define CAPTURE_TIMEOUT_MS     500u     /* 82 ms burst + settle, generous */
#define CAPTURE_K_DEFAULT      82u      /* 82 * 100 kHz / 8192 = 1000.98 Hz */
#define CAPTURE_DELTA_SHIFT    19u      /* 2^32 / CAPTURE_PAIRS */

_Static_assert((1ull << 32) / CAPTURE_PAIRS == (1ull << CAPTURE_DELTA_SHIFT),
               "coherent-bin delta shift must match CAPTURE_PAIRS");

typedef enum { CAP_IDLE, CAP_ACQUIRE, CAP_SEND } cap_state_t;

static uint32_t     s_buf[CAPTURE_PAIRS];               /* 32 KB burst buffer */
static uint32_t     s_hdr_words[CAPTURE_HDR_SIZE / 4u]; /* word-aligned header */
static uint8_t      s_trailer[4];
static char         s_line[CAPTURE_LINE_MAX];
static capture_tx_t s_tx;
static cap_state_t  s_state;
static uint32_t     s_seq;
static uint32_t     s_t0_ms;
static uint32_t     s_delta;
static int32_t      s_amp;
static bool         s_crc_ok;
static uint32_t     s_crc_hw;
static uint32_t     s_crc_sw;

void capture_init(void)
{
    crc_hw_init();
    s_crc_ok = crc_hw_self_test(&s_crc_hw, &s_crc_sw);
    s_state  = CAP_IDLE;
    s_seq    = 0u;
}

static void send_error_line(void)
{
    /* No frame follows; the host sees a 0-byte capture and gives up. */
    static const char msg[] = "#CAPTURE 0\n";
    (void)serial_write((const uint8_t *)msg, sizeof msg - 1u);
}

static void build_frame(uint32_t phase0)
{
    adc_in_stats_t a;
    adc_in_get_stats(&a);
    adc_in_stop();

    capture_info_t info = {
        .n_pairs   = CAPTURE_PAIRS,
        .fs_hz     = sample_clock_expected_hz(),
        .delta     = s_delta,
        .phase0    = phase0,
        .amp       = s_amp,
        .seq       = s_seq++,
        .alt_err   = a.alt_err,
        .adc_ovr   = a.adc_ovr,
        .cndtr_err = a.cndtr_err,
        .dma_err   = a.dma_err,
        .dac_udr   = a.dac_udr,
    };
    uint8_t hdr[CAPTURE_HDR_SIZE];
    capture_header_pack(hdr, &info);
    memcpy(s_hdr_words, hdr, sizeof hdr);

    /* CRC over header + payload, 32-bit writes only (D35). */
    crc_hw_begin();
    crc_hw_feed(s_hdr_words, CAPTURE_HDR_SIZE / 4u);
    crc_hw_feed(s_buf, CAPTURE_PAIRS);
    uint32_t crc = crc_hw_end();
    s_trailer[0] = (uint8_t)crc;
    s_trailer[1] = (uint8_t)(crc >> 8);
    s_trailer[2] = (uint8_t)(crc >> 16);
    s_trailer[3] = (uint8_t)(crc >> 24);

    size_t ll = capture_line_format(s_line, capture_frame_bytes(CAPTURE_PAIRS));
    capture_tx_init(&s_tx, s_line, ll, (const uint8_t *)s_hdr_words,
                    (const uint8_t *)s_buf, sizeof s_buf, s_trailer);
}

void capture_poll(void)
{
    switch (s_state) {
    case CAP_IDLE:
        return;

    case CAP_ACQUIRE: {
        uint32_t phase0 = 0u;
        if (adc_in_capture_done(&phase0)) {
            build_frame(phase0);
            s_state = CAP_SEND;
        } else if ((millis() - s_t0_ms) > CAPTURE_TIMEOUT_MS || !adc_in_running()) {
            adc_in_capture_cancel();
            adc_in_stop();
            send_error_line();
            s_state = CAP_IDLE;
            tlm_hold_input(false);
        }
        return;
    }

    case CAP_SEND: {
        /* A few chunks per pass; each is bounded by the TX ring's free space. */
        for (unsigned i = 0u; i < 4u; i++) {
            const uint8_t *p = NULL;
            size_t n = capture_tx_next(&s_tx, serial_tx_free(), &p);
            if (n == 0u) { break; }
            capture_tx_advance(&s_tx, serial_write(p, n));
        }
        if (capture_tx_done(&s_tx)) {
            s_state = CAP_IDLE;
            tlm_hold_input(false);
        }
        return;
    }
    }
}

void capture_cmd(int argc, char **argv)
{
    if (argc >= 2 && argv[1][0] == 'c') {
        s_crc_ok = crc_hw_self_test(&s_crc_hw, &s_crc_sw);
        tlm_printf("capture check %s: crc_hw=0x%08lX crc_sw=0x%08lX hdr=%u B pairs=%u\n",
                   s_crc_ok ? "PASS" : "FAIL",
                   (unsigned long)s_crc_hw, (unsigned long)s_crc_sw,
                   (unsigned)CAPTURE_HDR_SIZE, (unsigned)CAPTURE_PAIRS);
        return;
    }
    if (!tlm_host_mode()) {
        tlm_printf("capture: binary frames need 'mode host'\n");
        return;
    }
    if (s_state != CAP_IDLE) {
        tlm_printf("capture busy\n");
        return;
    }
    if (!s_crc_ok) {
        tlm_printf("capture: CRC self-test failed, refusing\n");
        return;
    }

    uint32_t k = CAPTURE_K_DEFAULT;
    int32_t  amp = DAC_AMP;
    if (argc >= 2 && (!parse_u32(argv[1], &k) || k == 0u || k >= CAPTURE_PAIRS / 2u)) {
        tlm_printf("usage: capture [k (1..%u) [amp]] | check\n", (unsigned)(CAPTURE_PAIRS / 2u - 1u));
        return;
    }
    if (argc >= 3) {
        uint32_t amp_u = 0u;
        if (!parse_u32(argv[2], &amp_u) || amp_u > DAC_CODE_MAX || !dac_amp_ok((int32_t)amp_u)) {
            tlm_printf("bad amplitude '%s'\n", argv[2]);
            return;
        }
        amp = (int32_t)amp_u;
    }
    if (sample_clock_running() && !adc_in_running()) {
        tlm_printf("capture busy: stop sampling first\n");
        return;
    }

    s_delta = k << CAPTURE_DELTA_SHIFT;
    s_amp   = amp;
    if (!adc_in_start(s_delta, amp)
        || !adc_in_capture_arm(s_buf, CAPTURE_PAIRS, CAPTURE_SETTLE_BLOCKS)) {
        adc_in_stop();
        tlm_printf("capture start failed\n");
        return;
    }
    s_t0_ms = millis();
    s_state = CAP_ACQUIRE;
    tlm_hold_input(true);
    tlm_printf("capture armed: k=%lu delta=0x%08lX amp=%ld pairs=%u seq=%lu\n",
               (unsigned long)k, (unsigned long)s_delta, (long)amp,
               (unsigned)CAPTURE_PAIRS, (unsigned long)s_seq);
}
