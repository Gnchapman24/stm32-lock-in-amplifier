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
- **Phase 1 Stage A & B1–B2 (`firmware/`, `results/phase1/`):**
  - Bare-metal STM32G474RE build (`CMakePresets.json` `target` + `host`, `-Werror`, ASan + UBSan on host tests in CI).
  - 170 MHz PLL boost-mode clock (`clock.c`, HSE default with HSI16 fallback, D19).
  - `.noinit` HardFault recorder + stack-bounds safety + HSI16 safe-mode reboot (`fault.c`).
  - LPUART1 921600-baud FIFO driver (`RXFNEIE` + 7/8-empty `TXFTIE`, D22/D41) and non-blocking human/host console (`telemetry.c`, `#END`/`#TRUNC`, D34).
  - Machine-on-Tether cooperative loop (`mot.c`, D33) and SysTick + DWT cycle counter (`tick.c`, D38).
  - `TIM2` 100 kHz sample clock (`sample_clock.c`, D27/D43): `TRGO` at `t = 0` for DAC, `CH2` rising edge at `+5.00 µs` for dual ADC, `CH3` on `PB10` verified at 48 MS/s (`results/phase1/DLA/`).
  - Hardware-free `src/lib/` modules (`ringbuf.h`, `crc32.c`, `nco.h`, `dac_map.h`, `parse.h`) with host C unit tests (`firmware/tests/`).

---

## Next Steps

### 1. Phase 1, Stage B3–B4 — Hardware CORDIC & Buffered DAC Excitation

1. **CORDIC sine/cosine driver (`firmware/src/bsp/cordic.h/.c`, D12, D30, D42):**
   - Enable `RCC_AHB1ENR_CORDICEN`; configure `CORDIC->CSR` once for `FUNC = COSINE` (or `SINE`), `PRECISION = 6` (24 iterations, full q1.31 accuracy), `NARGS = 0` (1 write: angle), `NRES = 1` (2 reads: cos then sin, or sin then cos), `ARGSIZE = 0`, `RESSIZE = 0` (32-bit q1.31).
   - Keep CORDIC **exclusively owned by the real-time path** (never touched by the main loop once streaming starts, D42).
   - Add a bring-up console command (`cordic` or self-check) that feeds NCO angles across `[−π, π)`, compares hardware `sin`/`cos` against known values, and reports max LSB error (verifying D12's tolerance assumption on silicon).
2. **DAC1 + circular DMA replay (`firmware/src/bsp/dac_out.h/.c`, D25 note, D26, D30, D31, D43):**
   - Configure `PA4` analog mode, enable `DAC1` clock, set **`DAC_MCR.HFSEL = 10`** (required at `HCLK = 170 MHz`), output buffer ON, external trigger `LL_DAC_TRIG_EXT_TIM2_TRGO` (`TSEL1 = 0100`, `TEN1 = 1`), `DMAEN1 = 1`.
   - Wait `t_WAKEUP` after `EN1 = 1` before starting triggers.
   - Configure `DMA1_Channel2` + `DMAMUX1_Channel1` (`LL_DMAMUX_REQ_DAC1_CH1`): circular mode, memory increment, **`MSIZE = 16-bit` (`uint16_t dac_buf[2 * B]`, `B = 64`), `PSIZE = 32-bit` (`&DAC1->DHR12R1`)**, priority High, no DMA interrupts (D25/D43).
   - For Stage B4 standalone test: fill `dac_buf[128]` from `nco` + `CORDIC` + `dac_code_from_sin()` using an exact-cycle increment `Δ = k · 2²⁵` (`nco_is_periodic(delta, 128)`), call `sample_clock_start()`, and verify clean sine output and amplitude on `PA4` (`A2`).

### 2. Phase 1, Stage C — Dual Simultaneous ADC, Deadline Monitors & Burst Capture

1. **Dual simultaneous `ADC1 + ADC2` + circular DMA (`firmware/src/bsp/adc_in.h/.c`, D3, D20, D26, D29, D31, D43):**
   - Configure `PA0` (`ADC1_IN1`) and `PA1` (`ADC2_IN2`) in analog mode.
   - Exit deep power-down (`DEEPPWD = 0`), enable internal voltage regulators (`ADVREGEN = 1`), wait `t_ADCVREG_STUP` (≥ 20 µs), run single-ended calibration (`ADCAL = 1`) on both ADCs while `ADEN = 0`.
   - Set common clock `CKMODE = HCLK/4` (42.5 MHz synchronous, D20), dual regular simultaneous mode (`DUAL = 00110`), `MDMA = 10` (packed 32-bit `CDR`: `ADC1` low half, `ADC2` high half), `DMACFG = 1` (circular).
   - Set sampling time `92.5` ADC cycles (2.18 µs, D29) on `ADC1` rank 1 (`IN1`) and `ADC2` rank 1 (`IN2`).
   - Trigger master `ADC1` from **`LL_ADC_REG_TRIG_EXT_TIM2_CH2`** (rising edge at `+5.00 µs` after DAC `TRGO`, D43).
   - Configure `DMA1_Channel1` + `DMAMUX1_Channel0` (`LL_DMAMUX_REQ_ADC1`): `ADC12_COMMON->CDR -> uint32_t adc_buf[2 * B]`, 32/32-bit circular, priority Very High, `HTIE | TCIE` enabled at NVIC priority `IRQ_PRIO_DMA_ADC` (`2`).
   - Arm order: preload `dac_buf[0 .. 2B-1]`, enable DAC DMA + DAC, enable ADC DMA + `ADSTART`, and call `sample_clock_start()` **last**.
2. **Unified `DMA1_Channel1_IRQHandler`, DAC refill, D23 checks & DWT timing (D23, D25, D28, D38, D43):**
   - Drive `PA9` (`DBG_ISR`) high at ISR entry and low at exit (`PIN_HIGH`/`PIN_LOW`), and record min/max/mean cycle counts via `cycles()`.
   - Run all three D23 deadline checks:
     1. Alternation check (`HTIF1` vs `TCIF1` strict alternation; neither both set nor repeated).
     2. `ADC1`/`ADC2` `ISR.OVR` overrun check.
     3. Exit `CNDTR` position check on both `DMA1_Channel1` (ADC) and `DMA1_Channel2` (DAC).
   - Refill the inactive half of `dac_buf` (`B = 64` samples) at NCO phase `phase_adc + 2B·Δ`, enabling arbitrary NCO `Δ` (23 µHz resolution).
   - Record the 48 MS/s logic-analyzer timing capture (`PB10` sample/ADC edge, `PA9` ISR busy, `PA2` LPUART1 TX) into `results/phase1/`.
3. **Checksummed binary burst capture & Python host receiver (`firmware/src/app/capture.h/.c`, `host/`, D24, D35, D39):**
   - Implement the little-endian versioned capture header (`sizeof(header) % 4 == 0` for 32-bit hardware `CRC->DR` writes; verify hardware CRC output against `crc32_update()` during self-test) + raw `uint32_t` `CDR` payload (`8192` pairs = 32 KB) + zlib CRC-32 trailer (`~CRC->DR`).
   - Stream non-blockingly in `poll()` via `serial_write()` chunks bounded by `serial_tx_free()` (preceded by a text header line in `mode host`, D24/D34).
   - Create `host/` (`pyproject.toml`, `pyserial` client) to enter `mode host`, trigger burst captures, verify `zlib.crc32`, unpack `CH1`/`CH2`, and validate dual-jumper loopback (`PA4 -> PA0 + PA1`, D39): amplitude, THD/SNR, DAC-to-ADC delay, and zero inter-channel phase skew.

### 3. Phase 2 — Bit-Exact Q31 Lock-In DSP in Firmware

1. **Port hardware-free DSP stages into `firmware/src/lib/` (D5–D11, D13, D40):**
   - `q31.h`: `q31_mul` (round-half-up + `__SSAT` / portable fallback on host), `q31_adc_from_code` (`(code - 2048) << 19`), `q31_shr_round`, `q31_div_round`.
   - `demod.h/.c`: mixer (`mix_i`, `mix_q`), power-of-two boxcar (`M ∈ {1..64}`), streaming sync filter (exact state machine from `sim/Q31-RULES.md` §7), and 1–4 pole Q62 wide-state IIR (`s += (int64_t)alpha * e`).
   - Host C tests (`firmware/tests/test_q31.c`, `test_demod.c`, `test_pipeline.c`): feed `adc.bin`, `phase.bin`, `sin.bin`, `cos.bin` from **every** pipeline case in `sim/vectors/` (`basic_1k`, `sync_1030`, `harm2_order4`, `clip_edge`, `q31_edges`) in `B = 64` blocks under ASan + UBSan and assert **0 bit mismatches** across `x_in`, `mix_i/q`, `dec_i/q`, and `x/y`.
2. **Integrate two-channel lock-in into DMA ISR + main-loop measurement device (D3, D14, D16, D42):**
   - Demodulate `CH1` and `CH2` against the shared CORDIC `sin(k·phase)` / `cos(k·phase)` reference inside the DMA ISR, publishing decimated `(X₁, Y₁, X₂, Y₂)` snapshots lock-free to the main loop.
   - Compute `R, θ`, Volts RMS, and complex ratio `H = Z₂ / Z₁` in float on the Cortex-M4F in the main loop (`meas`), formatted with integer-scaled output (no `-u _printf_float`, D42).
   - Add SCPI-style configuration commands (`freq`, `harm`, `decim`, `sync`, `alpha`, `order`, `meas?`) and verify hardware CORDIC + loopback accuracy against Phase 0 predictions.

### 4. Phase 3 & Phase 4 — Analog Front-End & Bode / Impedance Analyzer

- **Phase 3 (AFE breadboard → KiCad shield, D15, D29):**
  - Build matched two-channel differential AC-coupled INA stages biased to `V_mid ≈ 1.65 V`.
  - Size the output anti-alias RC (`R ≈ 100–330 Ω`, `C ≈ 10–22 nF`, `f_c ≈ 22–48 kHz`) to isolate the INA from capacitive load instability while absorbing SAR ADC sampling kickback within the 2.18 µs aperture.
  - Measure noise floor, CMRR vs frequency (AC-coupling leg mismatch), crosstalk, and dynamic reserve.
- **Phase 4 (Host Bode / impedance sweeps & optical validation demo, D3, D14):**
  - Implement logarithmic frequency sweeps with automatic `10.05 τ` settling waits, `H_cal(f)` through-calibration storage, Bode plots, impedance mode, and the two-photodiode optical absorbance demo.
