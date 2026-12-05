# Orchestrator Log (MFBT)

Read first on every wakeup. Keep **State** current; append to **History** (newest last).

## State

- **Status:** WAITING on HW-REQUEST 2 (Phase 3 analog front-end bring-up).
- **Top of stack:** `mfbt-host-stlink-port-fallback` (PR #21). Branch the next block from it.
- **Merge order (none merged yet):**

  | # | PR | Branch | Base |
  |---|---|---|---|
  | 1 | #15 C3 binary burst capture | `mfbt-c3-burst-capture` | `mfbt` |
  | 2 | #16 Phase 2.1 Q31 DSP lib | `mfbt-p2-q31-dsp-lib` | #15 |
  | 3 | #17 AGENTS.md: autonomous intent-preserving decisions | `mfbt-agents-auto-decisions` | #16 |
  | 4 | #18 Phase 2.2 two-channel lock-in in ISR | `mfbt-p2-lockin-isr` | #17 |
  | 5 | #19 PA10 marks LPUART1 TX busy *(opened outside the loop; user to review)* | `mfbt-c3-dbg-aux-uart-tx` | #18 |
  | 6 | #20 C3 logic-analyzer timing | `mfbt-c3-la-timing` | #19 |
  | 7 | #21 ST-LINK port lookup fallback | `mfbt-host-stlink-port-fallback` | #20 |

- **Last verified state (top of stack, on hardware):** target build clean, host ctest 14/14
  (+ ASan/UBSan), host pytest 74 pass, sim 202 pass, vectors no diff,
  `lockin_host hil` (build + flash + `--hw`) 33/33.
- **Roadmap:** Phase 1 (C1–C3) and Phase 2 complete. Next: Phase 3 (AFE, hands-on).
- **Open items:**
  - HW-REQUEST 2 (sent 2026-12-04): AFE breadboard, see below.
  - INA part not yet chosen (planning notes list AD623 / INA333 / INA826/828). Recommended AD623 in HW-REQUEST 2; record as a D15 note once the user confirms parts.
  - D29 sampling time to be revisited once the anti-alias R/C is fixed.
  - Sync-filter ISR time not measured on its own; no ISR time budget exists in the decisions.
  - Local bench: Windows reports the ST-LINK VCP's instance ID, not its serial; `.bench.local.toml` keeps the probe serial (needed by the flash wrapper), and #21 makes port lookup fall back to the single ST-LINK.

### HW-REQUEST 2 (pending)

```
HW-REQUEST 2: Breadboard the two-channel AC-coupled INA front end (Phase 3, D15) and feed it from the DAC
Setup:   Remove the 1.1 kΩ loopback from PA0 (A0) and PA1 (A1); keep it on PA4 (A2) as the test source.
         Per channel (CH1 -> PA0, CH2 -> PA1), one INA (recommend AD623, DIP), supplied from the Nucleo 3V3 + GND only:
           IN+ : 1.1 kΩ from PA4 -> C_c 2.2 µF film -> INA IN+, R_b 100 kΩ (1 %) IN+ -> V_mid
           IN- : C_c 2.2 µF film to GND -> INA IN-, R_b 100 kΩ (1 %) IN- -> V_mid   (f_c ≈ 0.72 Hz)
           Gain: G = 1 (no R_G) for bring-up
           REF : V_mid ≈ 1.65 V from 2 × 10 kΩ divider on 3V3 + 10 µF, buffered by an op-amp follower
           OUT : 220 Ω -> ADC pin (PA0 / PA1), 22 nF from ADC pin to GND   (f_c ≈ 33 kHz)
         Keep the logic analyzer (PB10/PA9/PA10) and UNO counter wiring as is.
Safety:  INA and buffer on 3V3 only, never 5 V (ADC pins are not 5 V tolerant, max 3.3 V).
         Nothing else may drive PA0/PA1; disconnect the PA4 loopback resistor from them first.
         Use matched parts across both channels (same C_c batch, 1 % R_b).
Reply:   "done" plus the parts you actually used (INA part, C_c, R_b, R/C values, buffer op-amp),
         or tell me which INA/parts you have so I can redo the values.
```

## History

- **2026-12-04**
  - Loop started at Phase 1 C3. PR #13/#14 were already merged, so C3 based on `mfbt`.
  - C3 burst capture (#15): loopback 1 kHz THD ≈ −66 dB, SNR ≈ 61 dB (ENOB 9.6–9.7), gain 0.9999, DAC→ADC delay exactly 1 sample, CH skew 1–3 ns. HIL 13/13.
  - Phase 2.1 (#16): Q31 lib bit-exact, 0 mismatches on all 5 vector cases. `q31_mul` saturates by compare, not `__SSAT` (64-bit operand).
  - User decided D43: compensate the 1-sample delay in the reference, and asked MFBT to take such intent-preserving decisions itself → AGENTS.md §3.2 (#17). Merges happen at most once a day.
  - Phase 2.2 (#18): lock-in in ISR. |H| 0.99983–0.99992, angle(H) 0.0006°, θ ≈ 0.003° with lag (−3.6° at 1 kHz without). ISR 108.5 µs default / 261 µs worst of 640 µs. D35, D16, D42 marked Implemented. HIL 33/33.
  - C3 LA timing (#20, on #19). Analyzer wired CH0→PB10, CH1→PA9, CH2→PA10 (PA2 is on no header). Method (user-approved): 48 MS/s bursts + 24 MS/s continuous; the FX2 clone can't stream 48 MS/s and drops off the bus when PulseView grabs it. Results: sample clock 10.000 µs, ISR every 640 µs, 103.1 µs typ / 109 µs max, latency 2.96 µs (≤ 5.4 µs while TX), duty 16 %. Burst stream never overlaps the ISR. HIL 33/33.
  - Bench config: ST-LINK serial restored in `.bench.local.toml`; port-lookup fallback (#21), HIL 33/33 incl. flash.
  - Log cleaned up; HW-REQUEST 2 sent for Phase 3.

## Daily summary 2026-12-04

- **Merge in order:** #15 → #16 → #17 → #18 → #19 → #20 → #21 (review #19 first; it was opened outside the loop).
- **Verified on hardware:** C3 capture + loopback quality; Phase 2.2 lock-in on both channels at 1 and 10 kHz; C3 ISR/sample-clock timing on the logic analyzer; flash + full HIL 33/33 at the top of the stack.
- **Decisions taken (§3.2, reversible):** D43 note (user-decided lag); D35/D16/D42 Implemented; `reflag`/`ref?` debug commands; default τ = 10 ms; config changes reset filters; sync at exactly 2000 Hz rejected; LA method split (user-approved); port-lookup fallback.
- **Needs you:** HW-REQUEST 2 (AFE breadboard), including the INA part choice.
- **Surprising:** `adc check` busy-waits 50 ms; worst-case ISR load 41 % with no defined budget; the analyzer is unreliable through two USB hubs.
