# Phase 1 — Hardware Bring-Up Captures

## Sample Clock Verification (`DLA/`)

Captured with PulseView / sigrok at **48 MS/s** (20.83 ns resolution) on `PB10` (`TIM2_CH3`, Arduino `D6`), with the PLL clocked from the 24 MHz HSE crystal (`SYSCLK = 170 MHz`, `FS_HZ = 100 kHz`, decisions D19 and D27):

- `DLA/PB10_HSE_48MHz.sr` — raw sigrok logic-analyzer capture (`D0 = PB10`).
- `DLA/PB10_HSE_48MHz.pvs` — PulseView session view with cursors across a 10.00 µs sample period (100.0 kHz, 50 % duty).

## Stage C3 Logic-Analyzer Timing (`DLA/C3_*`, 2026-12-04)

**How taken.** fx2lafw "Saleae Logic" clone (USB 0925:3881), `sigrok-cli` 0.7.2. The probes are the
user's standing LA wiring (`docs/bench.md`): `D0 = PB10` (TIM2_CH3 sample clock), `D1 = PA9`
(`DBG_ISR`, high while `DMA1_Channel1_IRQHandler` runs), `D2 = PA10` (`DBG_AUX`, high from
`serial_write` until LPUART1 TC). The firmware was the tip of PR #19, with the lock-in at its default config
(`freq 1001`: harm 1, decim 16, order 2, reflag 1), driven with `host/.venv` and `--port COM8`. Example:

```
sigrok-cli --driver fx2lafw --config samplerate=24m --channels D0,D1,D2 --time 2000 -o C3_steady_24MHz_2s.sr
sigrok-cli --driver fx2lafw --config samplerate=48m:captureratio=5 --channels D0,D1,D2 \
           --triggers D1=r --samples 100000 -o C3_steady_48MHz_trigISR_1.sr
python analyze_la.py *.sr      # stdlib only; output saved in C3_analysis_output.txt
```

**Method note (2026-12-04, user-approved).** The roadmap asked for 48 MS/s throughout. This
analyzer cannot stream 48 MS/s over USB 2.0: each 48 MS/s run stops after ~9–18 k samples (~0.2–0.4 ms), and some
of those runs carry corrupted samples. So the work is split:
- **48 MS/s bursts, triggered on the PA9 rising edge** (`C3_steady_48MHz_trigISR_{1,2,3}.sr`, three clean runs). These give the clock period and PB10→PA9 latency at 20.8 ns resolution.
- **24 MS/s continuous** (41.7 ns resolution, the fastest rate that streams without loss) for the statistics. 24 MS/s streams fully at 1–4 s.

| File | Condition |
|---|---|
| `C3_steady_48MHz_trigISR_{1,2,3}.sr` | lock-in running, idle console; 48 MS/s, ~0.2 ms around one ISR |
| `C3_steady_24MHz_2s.sr` | lock-in running, idle console; 2 s |
| `C3_lockin_plus_queries_24MHz_2s.sr` | lock-in running while the host loops `meas?` + `help` (167 pairs in 3 s, TX busy 41 % of the time) |
| `C3_burst_capture_24MHz_4s.sr` | `python -m lockin_host capture` (k default) during the 4 s window |

**Results** (all measured, LA resolution ±1 sample):

| Quantity | Value |
|---|---|
| Sample clock PB10 | 10.000 µs median, min/max 9.958/10.042 µs (±1 LA sample), sd 4 ns; high time 5.000 µs. Jitter below LA resolution. The LA reads 99,997 Hz on its own timebase (UNO counter: 99,998.8 Hz) |
| ISR period (PA9 rise to rise) | **640.000 µs**, i.e. a 64-sample half-block at 100 kHz. Settles the Phase 2.2 640 µs figure; the earlier "~2.2 ms" estimate was wrong |
| PB10 rise → PA9 rise (latency) | 2.958 µs typ (48 MS/s: 2.958 µs in all three bursts); idle range 2.917–3.000 µs |
| ISR duration, idle console | min 103.04 / typ 103.13 / max 103.25 µs |
| ISR duration, under console TX | min 103.04 / typ 103.25 / max 109.00 µs; ISRs starting while TX is busy: 104.5–109.0 µs |
| ISR latency under TX | up to 5.375 µs (+2.4 µs) |
| ISR duty | 16.12 % idle, 16.38 % under TX |
| Firmware's own ISR counter (`adc`) | 17470..18481 cycles = 102.8..108.7 µs ("max 108 us") after the TX run, matching the LA max within the pin-toggle overhead |

**Does TX delay the ISR?** Yes, slightly, and by design. LPUART1 has a higher NVIC priority (1) than
DMA1_Ch1 (2) (D22, `board.h`). A TX FIFO refill or TC interrupt therefore either delays the ISR's entry
(latency up to +2.4 µs) or preempts it (PA9 high time up to +5.9 µs). The worst case of 109 µs is 17 % of the 640 µs
budget, and no `d23` error counters moved (`alt=0 ovr=0 cndtr=0 dma=0 udr=0`).

**Burst `capture` stream.** The capture stops the lock-in, restarts the sample clock (one 42 µs PB10 gap and
one 1022 µs ISR gap at the restart), and acquires 143 ISRs at 105.7–105.9 µs each. The capture copy adds
~2.7 µs per ISR. The first ISR (108.2 µs) overlaps the command-reply TX. The 356.5 ms binary frame
stream (PA10 high) starts 0.46 ms after the last acquisition ISR has ended, and no ISR runs while it streams.
So the burst stream itself never competes with the acquisition ISR. Only short console replies can (see above).
After a capture the ADC is left stopped (`adc stopped`), as designed.
