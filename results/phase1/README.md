# Phase 1 — Hardware Bring-Up Captures

## Sample Clock Verification (`DLA/`)

Captured with PulseView / sigrok at **48 MS/s** (20.83 ns resolution) on `PB10` (`TIM2_CH3`, Arduino `D6`), with the PLL clocked from the 24 MHz HSE crystal (`SYSCLK = 170 MHz`, `FS_HZ = 100 kHz`, decisions D19 and D27):

- `DLA/PB10_HSE_48MHz.sr` — raw sigrok logic-analyzer capture (`D0 = PB10`).
- `DLA/PB10_HSE_48MHz.pvs` — PulseView session view with cursors across a 10.00 µs sample period (100.0 kHz, 50 % duty).
