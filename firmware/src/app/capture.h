/*
 * capture.h - burst-capture device (decisions D24, D34, D35).
 *
 * "capture <k> [amp]" (host mode only) starts the DAC at the coherent bin k
 * (delta = k * 2^32 / CAPTURE_PAIRS, so exactly k cycles fit in the burst),
 * lets the loopback settle, captures CAPTURE_PAIRS packed ADC1/ADC2 words
 * in the DMA ISR, stops sampling, and then streams from poll():
 *
 *     #CAPTURE <frame_bytes>\n  header  payload  CRC-32 trailer
 *
 * through serial_write() in chunks bounded by serial_tx_free(), so the main
 * loop never blocks. The frame CRC is computed by the hardware CRC unit.
 * "capture check" runs the hardware-vs-software CRC self-test.
 */
#ifndef CAPTURE_H
#define CAPTURE_H

#include "telemetry.h"

void capture_init(void);
void capture_poll(void);
void capture_cmd(int argc, char **argv);

#endif /* CAPTURE_H */
