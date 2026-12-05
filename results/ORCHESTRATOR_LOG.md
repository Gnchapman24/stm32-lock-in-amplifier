# Orchestrator Log (MFBT)

Read first on every wakeup. Newest entries at the bottom.

## State
- **Current block:** STOPPED — Phase 2 complete; Phase 3 (analog front-end) needs the user
- **Branch:** `mfbt-p2-lockin-isr`, stacked on `mfbt-agents-auto-decisions` (PR #17)
- **Stack (merge order):** #15 (C3) -> #16 (P2.1) -> #17 (AGENTS auto-decisions) -> #18 (P2.2)
- **Last verified state:** P2.1 @ cc9b11d — ctest 12/12 (also under ASan+UBSan), 0 mismatches on all 5 vector cases, sim 202, vectors no diff, HIL 13/13 (no-regression only). C3 @ e721446 — target build clean, ctest 9/9, host pytest 59 pass, sim 202 pass, vectors no diff, HIL 13/13 on hardware
- **Open questions / pending HW-REQUESTs:**
  - HW-REQUEST 1 (sent): logic-analyzer probes PB10 (CN10-25) / PA9 (CN10-21) / PA10 (CN10-33, TX busy; PA2 is on no header per UM2505 Table 11) for C3 timing capture.
  - Decision (D43): measured DAC->ADC delay is exactly 1 sample (ADC n sees DAC code n-1); Phase 2 reference must compensate. Needs user's call before Phase 2.2.
  - D35 can be marked Implemented (verified on HW in C3) — user/decisions edit.

## Entries
- 2026-12-04: Loop started. Created C3 branch; delegated C3 firmware+host work to sub-agent.
- 2026-12-04 17:25: C3 done (PR #15). Loopback THD ~-66 dB, SNR ~61 dB, delay 1 sample (9.995 us), skew 1-3 ns; HIL 13/13. Started Phase 2.1 stacked on C3.
- 2026-12-04 17:30: P2.1 done (PR #16). Bit-exact on all vectors; q31_mul uses compare-saturation, not __SSAT (64-bit operand). Stopped: Phase 2.2 needs D43 decision.

## Daily summary 2026-12-04
- **Merge in order:** 1. #15 C3 burst capture (-> mfbt); 2. #16 Phase 2.1 Q31 DSP lib (-> mfbt-c3-burst-capture).
- **Verified on hardware:** C3 loopback capture at 1 kHz: THD ~-66 dB, SNR ~61 dB (ENOB 9.6-9.7), gain 0.9999, delay exactly 1 sample (9.995 us), CH skew 1-3 ns; HIL 13/13. P2.1 flashed, HIL 13/13 (no regression; DSP not yet called on target).
- **Needs you:**
  1. ~~D43~~ RESOLVED by user: compensate in reference. (was: D43 decision blocking Phase 2.2): ADC sample n sees DAC code n-1. Recommendation: keep D43, add a note and compensate in the reference phase (lag the NCO by one sample in the ISR).
  2. HW-REQUEST 1 (non-blocking): logic-analyzer probes on PB10 (sample clock), PA9 (ISR busy), PA2 (LPUART1 TX) at 48 MS/s for the C3 timing capture.
  3. D35 can be marked Implemented (verified in C3).
- **Surprising:** the existing `adc check` busy-waits 50 ms (the longest main-loop pass); capture raises the DMA ISR maximum from 26-27 to 30 us; `__SSAT` can't saturate the 64-bit product, so the roadmap's wording is slightly off.
- 2026-12-04: User resolved D43 (compensate 1-sample delay in reference) and asked MFBT to take such decisions itself; AGENTS.md updated (PR #17). Merges at most daily. Started Phase 2.2.
- 2026-12-04: P2.2 done (PR #18). HIL 33/33, ctest 14/14 (+sanitizers), sim 202, vectors no diff. Loopback |H| 0.99992, angle(H) +0.0006 deg, theta ~0.004 deg with lag (-3.6 deg at 1 kHz without). ISR max 108.5 us default / 261 us worst of 640 us. Stopped at Phase 3 per loop rules.

## Daily summary 2026-12-04 (update)
- **Merge in order:** #15 -> #16 -> #17 -> #18.
- **Verified on hardware (P2.2):** two-channel lock-in in the ISR on loopback, 1 and 10 kHz: R within 0.015 % of prediction, |H| 0.99983-0.99992, angle(H) 0.0006 deg, theta ~0.003 deg with the one-sample reference lag. CORDIC vs model max 2909 LSB (D12 limit 4096).
- **Decisions taken (§3.2, reversible):** D43 note (user-decided lag); D35, D16, D42 marked Implemented; added `reflag`/`ref?` debug commands; default alpha tau = 10 ms; config changes reset filters; sync at exactly 2000 Hz rejected (matches sim).
- **Needs you:** Phase 3 (analog front-end) is hands-on, so the loop stopped. HW-REQUEST 1 (logic-analyzer probes PB10/PA9/PA2) is still open.
- **Surprising:** ISR load is 17 % by default and 41 % worst case (M=1, 4 poles, harm 4); no ISR budget exists in the decisions. Sync-filter ISR time not measured on its own.
- 2026-12-04: PA2 is not on any header with SB17/SB23 ON (UM2505 Tables 11, 16); per user, DBG_AUX (PA10) now marks LPUART1 TX busy (serial_write -> TC). Target build clean, ctest 14/14, HIL 33/33. HW-REQUEST 1 rewritten with exact pins.
- 2026-12-04 evening: C3 LA timing done (PR #20, on #19): ISR every 640 us, 103 us typ / 109 us max, latency 2.96 us, duty 16 %; HIL 33/33. Capture method: 48 MS/s bursts + 24 MS/s continuous (user-approved). PR #19 (PA10 TX marker) was opened outside this loop; user to review. PR #21: ST-LINK port lookup falls back to the single ST-LINK when Windows hides its serial; HIL 33/33 incl. flash via probe serial.
- **Stack (merge order):** #15 -> #16 -> #17 -> #18 -> #19 -> #20 -> #21. Next: Phase 3 needs the user (hands-on).
