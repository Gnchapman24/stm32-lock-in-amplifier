# Phase 2 results

## 2.1 Bit-exact Q31 DSP library (host-tested, 2026-12-04)

`firmware/src/lib/q31.h` and `demod.h/.c` (mixer, power-of-two boxcar, sync
filter, 1-4 pole Q62 IIR) checked against the Python Q31 model's vectors.
`tests/test_pipeline.c` feeds `adc/phase/sin/cos.bin` from every pipeline case
in `sim/vectors/` in B = 64 blocks, all state carried across blocks, and
compares every stage. Bit mismatches / samples compared:

| Case | M | sync | order | x_in | mix_i | mix_q | dec_i | dec_q | x | y |
|---|---|---|---|---|---|---|---|---|---|---|
| basic_1k     | 16 | no  | 2 | 0/4096 | 0/4096 | 0/4096 | 0/256  | 0/256  | 0/256  | 0/256  |
| sync_1030    | -  | yes | 3 | 0/4096 | 0/4096 | 0/4096 | 0/41   | 0/41   | 0/41   | 0/41   |
| harm2_order4 | 8  | no  | 4 | 0/4096 | 0/4096 | 0/4096 | 0/512  | 0/512  | 0/512  | 0/512  |
| clip_edge    | 32 | no  | 1 | 0/4096 | 0/4096 | 0/4096 | 0/128  | 0/128  | 0/128  | 0/128  |
| q31_edges    | 1  | no  | 4 | 0/4096 | 0/4096 | 0/4096 | 0/4096 | 0/4096 | 0/4096 | 0/4096 |

Mutation check: adding one Q31 LSB to the IIR update gives 256-8192
mismatches per case; adding 1 to the sync-period sum gives 2 in sync_1030.

How run:
- Native (Strawberry gcc, Windows): `cmake --preset host; cmake --build --preset host; ctest --preset host` - 12/12 pass.
- ASan + UBSan (`-fsanitize=address,undefined -fno-sanitize-recover=all`, same
  warning flags + `-Werror`): gcc 15.2 in WSL Ubuntu, all 12 test programs
  compiled directly (no cmake in WSL) - 12/12 pass. CI runs the same via
  `cmake --preset host -DLOCKIN_SANITIZE=ON`.
- Target build: `demod.c` is in `LIB_SOURCES`, builds with `-Werror`, not yet
  called by the ISR (Phase 2.2).
- HIL regression after flashing this image: `python -m lockin_host hil --phase 2`
  13/13 pass, report in `hil/2026-12-04.md` (UID redacted).

Not verified on hardware: the DSP itself (nothing calls it on target yet).

## 2.2 Two-channel lock-in in the DMA ISR + `meas` (HIL-verified, 2026-12-04)

The ADC DMA ISR computes `sin/cos(k * ref_phase)` with the hardware CORDIC
once per sample and runs `src/lib/lockin.c` (two `demod.c` chains against the
shared reference). The latest `(X1, Y1, X2, Y2)` goes to the main loop through
a seqlock snapshot; `meas?` computes R, theta, Vrms and H = Z2/Z1 in float
and prints scaled integers (no `_printf_float`, D42). The reference lags the
DAC NCO by one sample, `ref_phase(n) = (n - 1) * delta` (D43 note: ADC sample
n sees DAC code n - 1).

How taken: standing loopback PA4 -> 1.1 kOhm -> PA0 (CH1) and PA1 (CH2), DAC
amplitude 1600 codes, default filter M = 16, 2 poles, tau = 10 ms
(`alpha_q31` from the host, D10), read after the 99 % settling time.
`python -m lockin_host hil --phase 2 --report ../results/phase2/hil/2026-12-04-p2.2.md`
(build, flash, `pytest -s --hw tests/hw`): 33/33 pass, values below from that
run. Prediction: R = 1600 * 2^18 = 419430400 Q31, Vrms = 1600 * 3.3 / 4096 / sqrt(2)
= 0.911505 V.

| Test | CH1 | CH2 | H = Z2/Z1 |
|---|---|---|---|
| 1 kHz | R = 419365888 (-0.015 %), 0.911365 V, theta = +0.0036 deg | 0.911291 V, +0.0042 deg | abs 0.999920, angle +0.0006 deg |
| 10 kHz | R = 419388800 (-0.010 %), 0.911414 V, theta = +0.0021 deg | 0.911256 V, +0.0026 deg | abs 0.999826, angle +0.0006 deg |
| 1 kHz, `reflag 0` | theta = -3.5964 deg (expect -3.6) | -3.5961 deg | angle +0.0003 deg |
| 10 kHz, `reflag 0` | theta = -35.9971 deg (expect -36.0) | -35.9955 deg | angle +0.0016 deg |
| 1 kHz, sync filter, 3 poles | 0.911241 V, +0.0015 deg | | abs 0.999932, angle +0.0013 deg |
| 1 kHz, `harm 2` | R = 284400 (0.07 % of fundamental) | R = 262977 | |

Without the one-sample compensation theta is off by exactly -360 deg * f / fs;
with it theta is within 0.005 deg of 0. angle(H) is below 0.002 deg at both
frequencies (C3 skew 0.35-3 ns predicts < 0.011 deg at 10 kHz); |H| - 1 is
-0.008 % / -0.017 % (CH2 vs CH1 gain mismatch).

CORDIC reference vs model (D12): one ISR block (64 samples) latched with
`ref?`, compared on the host with round(sin/cos(2 pi k p / 2^32) * 2^31):
max error 2909 LSB (k = 1, 1 kHz), 2562 (k = 3, 7 kHz), 2566 (k = 2, 3 kHz,
lag 0), limit 4096 (q1.23 core, 2^-19). In every block p = (n - lag) * delta
exactly.

ISR time (DWT, includes UART pre-emption), 640 us per half-buffer:

| Firmware | Config | ISR max |
|---|---|---|
| Before (Phase 2.1 image, `adc start 1000` / `20000`) | DAC refill + scan only | 5099 / 5113 cyc = 30 us (4.7 %) |
| After | M = 16, 2 poles (default) | about 18450 cyc = 108.5 us (17 %) |
| After | M = 1, 4 poles, harm 4 (worst case) | about 44400 cyc = 261 us (41 %) |

D23 counters stayed 0 in all runs (alt, ovr, cndtr, dma, udr).

Host: `ctest --preset host` 14/14 (new: `test_lockin` - the two-channel engine
matches every sim vector case bit for bit in B = 64 blocks - and `test_meas`);
ASan + UBSan (gcc 15.2, WSL, direct compile as in 2.1) 14/14; host pytest 70
pass; sim pytest 202 pass; vectors regenerate with no diff.
