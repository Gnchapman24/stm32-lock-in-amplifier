# Orchestrator Log (MFBT)

Read first on every wakeup. Newest entries at the bottom.

## State
- **Current block:** Phase 1 Stage C3 — binary burst capture + host loopback validation
- **Branch:** `mfbt-c3-burst-capture` (from `origin/mfbt` @ 8673155; PR #13 and #14 already merged, so no stack parent)
- **PR target:** `mfbt`
- **Last verified state:** `mfbt` @ 8673155 (C1/C2 merged; HIL 8/8 at time of #13)
- **Open questions / pending HW-REQUESTs:** logic-analyzer timing capture (PA9/PA2 probes) needs a HW-REQUEST; deferred to end of C3 so firmware work isn't blocked.

## Entries
- 2026-12-04: Loop started. Created C3 branch; delegated C3 firmware+host work to sub-agent.
