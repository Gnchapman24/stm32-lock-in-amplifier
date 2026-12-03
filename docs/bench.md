# Standing Bench Wiring

This document defines the **permanent standing wiring** left connected on the NUCLEO-G474RE
bench during autonomous MFBT runs (`AGENTS.md §5`). Anything outside this table requires
a `HW-REQUEST` (`AGENTS.md §6`) before an agent assumes it is connected.

## 1. Standing connections

| STM32 pin | Arduino / Morpho | Function (Decision) | Series protection | Connected to | Direction & "must not drive" rule |
|---|---|---|---|---|---|
| `PA4` | `A2` | `DAC1_OUT1` excitation (D26, D30, D43) | 470 Ω–1 kΩ per leg | `PA0 (A0)` and `PA1 (A1)` | Analog DAC output (0..3.3 V). Never short directly to `PA0`/`PA1` without series resistors. |
| `PA0` | `A0` / CN7-28 | `ADC1_IN1` CH1 loopback (D26, D39) | via `PA4` leg (470 Ω–1 kΩ) | `PA4 (A2)` | **Must remain analog input** — never configure as push-pull output while wired to `PA4`. Not 5 V-tolerant (`TT_a`). |
| `PA1` | `A1` / CN7-30 | `ADC2_IN2` CH2 loopback (D26, D39) | via `PA4` leg (470 Ω–1 kΩ) | `PA4 (A2)` | **Must remain analog input** — never configure as push-pull output while wired to `PA4`. Not 5 V-tolerant (`TT_a`). |
| `PB10` | `D6` | `TIM2_CH3` 100 kHz sample clock (D27, D43) | 1 kΩ–4.7 kΩ | Arduino UNO `D5` (`T1`) | STM32 AF1 output (3.3 V) → UNO `D5` input (`pinMode(5, INPUT)`). UNO must never drive `D5` as an output. |
| `GND` | `GND` | Common ground reference | direct | Arduino UNO `GND` | Required whenever the UNO counter is connected. |

### Why the series resistors are required
- **Loopback (`PA4 → R → PA0`, `PA4 → R → PA1`, 470 Ω–1 kΩ):** Limits fault current to
  ≤ 3.3–7 mA if a firmware bug ever configures `PA0` or `PA1` as a push-pull output against
  the buffered DAC on `PA4`. A 1 kΩ series resistor stays well within D29's `< 4.7 kΩ` ADC
  source-impedance budget at 100 kS/s.
- **Counter (`PB10 → R → UNO D5`, 1 kΩ–4.7 kΩ):** `PB10` is 5 V-tolerant (`FT`) while VDD
  is present, and the UNO runs at 5 V (`V_IH ≥ 3.0 V` at 5 V, so 3.3 V reads HIGH). The
  series resistor protects both MCUs against accidental output contention or back-powering
  if the Nucleo is unpowered while the UNO is plugged in.

## 2. Unwired debug pins (probe on demand via `HW-REQUEST`)

| STM32 pin | Arduino header | Function (Decision) | Notes |
|---|---|---|---|
| `PA9` | `D8` | `DBG_ISR` — high while DMA ISR runs (D28) | Free for logic analyzer probe; UCPD dead-battery pull-downs disabled in `gpio.c`. |
| `PA10` | `D2` | `DBG_AUX` — spare marker (D28) | Free for logic analyzer probe. |
| `PA5` | `D13` | `LD2` green user LED (SB6 ON) | Slow blink = OK, fast blink = clock/fault error. |

## 3. Reserved pins (never reconfigure or wire externally)

- `PA2` / `PA3`: LPUART1 TX/RX to ST-LINK VCP (921600 8N1).
- `PA13` / `PA14`: SWD debug/flash interface to ST-LINK.
- `PC13`: USER pushbutton.
- `PF0` / `PF1`: 24 MHz HSE crystal (`X3`, SB25/SB26 ON).

## 4. Power-up & electrical safety rules

1. **Power-up order:** Power the NUCLEO-G474RE (USB ST-LINK) **before or at the same time as**
   the Arduino UNO so 5 V logic is never applied to an unpowered STM32.
2. **Voltage limits:** Analog pins (`PA0`, `PA1`, `PA4`) must stay within `0..3.3 V`
   (`V_DDA`). Never connect an external signal generator without a `HW-REQUEST` confirming
   amplitude, DC offset, and source impedance.
3. **Local bench secrets:** USB serial numbers and COM port overrides live only in
   gitignored `.bench.local.toml` (see `.bench.example.toml`), never in this file.
