# Implementation Roadmap & Next Steps

This document tracks the current project state and the concrete engineering steps
remaining for future sessions. Design rationale lives in [`decisions.md`](decisions.md),
and fixed-point rules live in [`../sim/Q31-RULES.md`](../sim/Q31-RULES.md).

---

## Completed Baseline

- **Phase 0 (`sim/`, `results/phase0/`):**
  - Float and bit-exact Q31 models (`q31`, `signals`, `nco`, `dac`, `demod`, `meas`, `pipeline`, `vectors`), including stateful block-streaming (`B = 64`) for boxcar (`M ≤ 64`, D40) and sync (`f_ref ≤ 2 kHz`, D40) filters.
  - Analytical validation experiments E1–E8 (`20/20` checks passing in [`../results/phase0/SUMMARY.md`](../results/phase0/SUMMARY.md)).
  - Deterministic golden test vectors (`basic_1k`, `sync_1030`, `harm2_order4`, `clip_edge`, `q31_edges`, `dac_map`) checked for byte-exact reproducibility in CI.
- **Phase 1 Stage A, B & C1–C2 (`firmware/`, `host/`, `results/phase1/`):**
  - Bare-metal STM32G474RE build (`CMakePresets.json` `target` + `host`, `-Werror`, ASan + UBSan on host tests in CI).
  - 170 MHz PLL boost-mode clock (`clock.c`, HSE default with HSI16 fallback, D19).
  - `.noinit` HardFault recorder + stack-bounds safety + HSI16 safe-mode reboot (`fault.c`).
  - LPUART1 921600-baud FIFO driver (`RXFNEIE` + 7/8-empty `TXFTIE`, D22/D41) and non-blocking human/host console (`telemetry.c`, `#END`/`#TRUNC`, D34).
  - Machine-on-Tether cooperative loop (`mot.c`, D33) and SysTick + DWT cycle counter (`tick.c`, D38).
  - `TIM2` 100 kHz sample clock (`sample_clock.c`, D27/D43): `TRGO` at `t = 0` for DAC, `CH2` rising edge at `+5.00 µs` for dual ADC, `CH3` on `PB10` verified at 48 MS/s (`results/phase1/DLA/`) and 99,998.8 Hz via UNO counter.
  - Hardware CORDIC q1.31 `sin`/`cos` (`cordic.c`, 53 cyc/call, 0 DAC code error) and buffered `DAC1` + `DMA1_Channel2` excitation (`dac_out.c`, D30/D43).
  - Dual simultaneous `ADC1 + ADC2` + `DMA1_Ch1`/`DMA1_Ch3` (`adc_in.c`, D20/D23/D25/D26/D29/D31/D39/D43): verified on hardware with `PA4 → 1.1 kΩ → PA0 & PA1` loopback (`max_diff = 3` LSB, `alt=0 ovr=0 cndtr=0 udr=0`, `isr_max = 26 µs` / 4.1% CPU, `results/phase1/hil/2026-12-03.md`).
  - Hardware-free `src/lib/` modules (`ringbuf.h`, `crc32.c`, `nco.h`, `dac_map.h`, `parse.h`, `cordic_check.c`, `dac_buf.c`, `dma_check.h`) with 8 host C unit tests (`firmware/tests/`).
  - Host tooling (`host/lockin_host/`): framed serial CLI, UNO counter reader, safe `mode=UR` flash wrapper, OS `.board-lock`, `--hw` HIL pytest suite (`13/13` pass incl. C3 capture), and desktop/webhook notifier.

---

## Next Steps

### 1. Phase 1, Stage C3 — Checksummed Binary Burst Capture & Logic-Analyzer Timing (complete)
- **Done (HIL-verified 2026-12-04, `results/phase1/capture/`):** D35 little-endian 60-byte versioned header (`src/lib/capture_frame.c`, host-tested), hardware CRC unit as zlib CRC-32 (`src/bsp/crc_hw.c`, self-test vs `crc32_update()` at boot and via `capture check`), 8192-pair packed payload + `~CRC->DR` trailer, streamed from `capture_poll()` in `serial_tx_free()`-bounded chunks after a `#CAPTURE <n>` line (host mode only, console input held while a frame is in flight).
- **Done:** `python -m lockin_host capture` + `lockin_host/capture.py` verify `zlib.crc32`, unpack `CH1`/`CH2`, and compute THD/SNR/ENOB, DAC-to-ADC delay and inter-channel skew; `--hw` tests in `host/tests/hw/test_hil_capture.py`. Measured at 1001 Hz: THD ≈ −65.5 dB, SNR ≈ 61.5 dB, delay = 10.0 µs (one sample, DAC DHR→DOR pipeline), skew 1–3 ns.
- **Done (HIL-verified 2026-12-04, `results/phase1/DLA/C3_*`):** logic-analyzer timing (CH0 `PB10`, CH1 `PA9` ISR busy, CH2 `PA10` TX busy). PB10 period 10.000 µs, sd 4 ns (jitter below LA resolution); ISR every 640.0 µs; PB10→PA9 latency 2.96 µs (≤ 5.4 µs under console TX); ISR 103.1 µs typ, 109.0 µs max (firmware counter max 108 µs); duty 16.1 % (16.4 % under TX). LPUART1 (priority 1) may preempt the ISR by design (D22/D31). The burst frame stream runs only after acquisition, so it never overlaps the ISR. *Method note (2026-12-04, user-approved):* 48 MS/s only in ISR-triggered ~0.2 ms bursts (this fx2lafw analyzer cannot stream 48 MS/s); statistics come from 24 MS/s continuous captures.
- **Done (2026-12-04):** the one-sample DAC→ADC offset is compensated in the Phase 2 demodulation reference (D43 note, user decision); D35 marked *Implemented*.

### 3. Phase 2 — Bit-Exact Q31 Lock-In DSP in Firmware

1. **Port hardware-free DSP stages into `firmware/src/lib/` (D5–D11, D13, D40):**
   - `q31.h`: `q31_mul` (round-half-up + `__SSAT` / portable fallback on host), `q31_adc_from_code` (`(code - 2048) << 19`), `q31_shr_round`, `q31_div_round`.
   - `demod.h/.c`: mixer (`mix_i`, `mix_q`), power-of-two boxcar (`M ∈ {1..64}`), streaming sync filter (exact state machine from `sim/Q31-RULES.md` §7), and 1–4 pole Q62 wide-state IIR (`s += (int64_t)alpha * e`).
   - Host C tests (`firmware/tests/test_q31.c`, `test_demod.c`, `test_pipeline.c`): feed `adc.bin`, `phase.bin`, `sin.bin`, `cos.bin` from **every** pipeline case in `sim/vectors/` (`basic_1k`, `sync_1030`, `harm2_order4`, `clip_edge`, `q31_edges`) in `B = 64` blocks under ASan + UBSan and assert **0 bit mismatches** across `x_in`, `mix_i/q`, `dec_i/q`, and `x/y`.
   - **Done (host-tested, 2026-12-04):** 0 bit mismatches on all 7 stages × 5 cases, B = 64 blocks, native + ASan/UBSan; target build clean (library not yet called by the ISR); `--hw` regression 13/13 after flashing. Details: `results/phase2/README.md`.
2. **Integrate two-channel lock-in into DMA ISR + main-loop measurement device (D3, D14, D16, D42):**
   - Demodulate `CH1` and `CH2` against the shared CORDIC `sin(k·phase)` / `cos(k·phase)` reference inside the DMA ISR, publishing decimated `(X₁, Y₁, X₂, Y₂)` snapshots lock-free to the main loop.
   - Compute `R, θ`, Volts RMS, and complex ratio `H = Z₂ / Z₁` in float on the Cortex-M4F in the main loop (`meas`), formatted with integer-scaled output (no `-u _printf_float`, D42).
   - Add SCPI-style configuration commands (`freq`, `harm`, `decim`, `sync`, `alpha`, `order`, `meas?`) and verify hardware CORDIC + loopback accuracy against Phase 0 predictions.
   - **Done (HIL-verified 2026-12-04, `results/phase2/`):** `src/lib/lockin.c` (bit-exact vs all sim vectors), seqlock snapshot, `meas?` / `ref?` and the config commands (plus `reflag` for the D43 compensation). Loopback: |H| = 0.99992 / 0.99983 and angle(H) < 0.002° at 1 / 10 kHz, R within 0.015 % of the DAC prediction, θ within 0.005° of 0 (−36.00° at 10 kHz without the lag), CORDIC reference ≤ 2909 LSB from the model (D12 limit 4096). ISR max 108 µs default, 261 µs worst case (M = 1, 4 poles) of 640 µs; `--hw` 33/33.

### 4. Phase 3 & Phase 4 — Analog Front-End & Bode / Impedance Analyzer

- **Phase 3 (AFE breadboard → KiCad shield, D15, D29):**
  - Build matched two-channel differential AC-coupled INA stages biased to `V_mid ≈ 1.65 V`.
  - Size the output anti-alias RC (`R ≈ 100–330 Ω`, `C ≈ 10–22 nF`, `f_c ≈ 22–48 kHz`) to isolate the INA from capacitive load instability while absorbing SAR ADC sampling kickback within the 2.18 µs aperture.
  - Measure noise floor, CMRR vs frequency (AC-coupling leg mismatch), crosstalk, and dynamic reserve.
- **Phase 4 (Host Bode / impedance sweeps & optical validation demo, D3, D14):**
  - Implement logarithmic frequency sweeps with automatic `10.05 τ` settling waits, `H_cal(f)` through-calibration storage, Bode plots, impedance mode, and the two-photodiode optical absorbance demo.
