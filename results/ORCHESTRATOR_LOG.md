# Orchestrator Log (MFBT)

Read first on every wakeup. Newest entries at the bottom.

## State
- **Current block:** Phase 2.1 — Q31 DSP port to firmware/src/lib (0 golden-vector mismatches)
- **Branch:** `mfbt-p2-q31-dsp-lib`, stacked on `mfbt-c3-burst-capture` (PR #15)
- **Stack (merge order):** #15 (C3 -> mfbt), then Phase 2.1 PR (-> mfbt-c3-burst-capture)
- **Last verified state:** C3 @ e721446 — target build clean, ctest 9/9, host pytest 59 pass, sim 202 pass, vectors no diff, HIL 13/13 on hardware
- **Open questions / pending HW-REQUESTs:**
  - HW-REQUEST 1 (pending, to send with daily summary): logic-analyzer probes PB10/PA9/PA2 for C3 timing capture.
  - Decision (D43): measured DAC->ADC delay is exactly 1 sample (ADC n sees DAC code n-1); Phase 2 reference must compensate. Needs user's call before Phase 2.2.
  - D35 can be marked Implemented (verified on HW in C3) — user/decisions edit.

## Entries
- 2026-12-04: Loop started. Created C3 branch; delegated C3 firmware+host work to sub-agent.
- 2026-12-04 17:25: C3 done (PR #15). Loopback THD ~-66 dB, SNR ~61 dB, delay 1 sample (9.995 us), skew 1-3 ns; HIL 13/13. Started Phase 2.1 stacked on C3.
