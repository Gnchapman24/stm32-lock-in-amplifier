# Stage C3 — Burst Capture Loopback Measurements (2026-12-04)

**How taken:** NUCLEO-G474RE, SYSCLK 170 MHz from HSE, f_s = 100 kHz, standing
loopback `PA4 (DAC1_OUT1) → 1.1 kΩ → PA0 (ADC1) & PA1 (ADC2)` (docs/bench.md).
Firmware at the C3 branch, flashed over SWD by `python -m lockin_host hil`, then
three back-to-back captures with

    cd host; python -m lockin_host capture --k 82 --out ../results/phase1/capture/loopback_k82_<n>.bin

Each capture: DAC at coherent bin k = 82 (Δ = 82·2¹⁹, f = 1000.977 Hz, exactly
82 cycles in 8192 samples), amplitude 1600 codes, 16 settle blocks (10.24 ms)
skipped, then 8192 simultaneous ADC1/ADC2 pairs. The host verified the zlib
CRC-32 of every frame (`*.bin` = the raw frame after the `#CAPTURE` line,
`*.json` = parsed header + analysis). Analysis is a rectangular-window
single-bin DFT (coherent, no leakage): THD over harmonics 2–10, SNR = fundamental
vs. everything else except DC and those harmonics.

| Capture (seq) | CRC-32 | CH1 THD | CH2 THD | CH1 SNR | CH2 SNR | CH1 ENOB | Delay CH1 / CH2 | Skew CH2−CH1 | max \|CH1−CH2\| |
|---|---|---|---|---|---|---|---|---|---|
| 1 (2) | 0x012732BB | −65.5 dB | −66.6 dB | 61.9 dB | 61.9 dB | 9.72 | 9.995 / 9.996 µs | 1.0 ns | 6 LSB |
| 2 (3) | 0x10B94C58 | −65.5 dB | −66.8 dB | 61.7 dB | 61.6 dB | 9.70 | 9.994 / 9.997 µs | 3.2 ns | 6 LSB |
| 3 (4) | 0x19B5BA2F | −65.6 dB | −66.6 dB | 60.9 dB | 61.0 dB | 9.61 | 9.994 / 9.996 µs | 1.4 ns | 5 LSB |

Fundamental 1599.8 codes (gain 0.9999 vs. DAC amp 1600), DC ≈ 2045 codes.
All D23 counters in every header were 0.

**DAC-to-ADC delay ≈ 10.0 µs = exactly one sample.** "Delay" is measured
relative to the DAC code with the *same* index as the ADC sample (header
`phase0`, D35). With the DAC DMA-triggered on TRGO, each TRGO latches the code
that DMA loaded into DHR on the previous trigger, so ADC sample *n* (+5 µs)
sees DAC code *n − 1*. The residual −6 ns is the analog path and noise.
Phase 2 demodulation/phase calibration must account for this one-sample offset
(open item; D43's NCO-lead text does not yet state it).

**Inter-channel skew:** 1–3 ns (simultaneous dual sampling, D20); HIL bound 50 ns.

**Main-loop / ISR cost:** longest main-loop pass during a capture 347 µs (the one
pass that builds the header and runs the hardware CRC over 32 KB); DMA ISR max
5141 cycles (30 µs) while copying into the capture buffer, vs. 26–27 µs without.
A full capture (arm → frame received) takes about 0.5 s at 921600 baud.

Not done here: the 48 MS/s logic-analyzer timing capture (PB10 / PA9 / PA2)
needs probes connected (HW-REQUEST), so it is still open.
