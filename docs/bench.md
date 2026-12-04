# Standing Bench Wiring

This document defines the **permanent standing wiring** left connected on the NUCLEO-G474RE
bench during autonomous MFBT runs (`AGENTS.md §5`). Anything outside this table requires
a `HW-REQUEST` (`AGENTS.md §6`) before an agent assumes it is connected.

## 1. Standing connections

| STM32 pin | Arduino / Morpho | Function (Decision) | Series protection | Connected to | Direction & "must not drive" rule |
|---|---|---|---|---|---|
| `PA4` | `A2` | `DAC1_OUT1` excitation (D26, D30, D43) | 1.1 kΩ | `PA0 (A0)` and `PA1 (A1)` | Analog DAC output (0..3.3 V). Never short directly to `PA0`/`PA1` without series protection. |
| `PA0` | `A0` / CN7-28 | `ADC1_IN1` CH1 loopback (D26, D39) | via 1.1 kΩ from `PA4` | `PA4 (A2)` | **Must remain analog input** — never configure as push-pull output while wired to `PA4`. Not 5 V-tolerant (`TT_a`). |
| `PA1` | `A1` / CN7-30 | `ADC2_IN2` CH2 loopback (D26, D39) | via 1.1 kΩ from `PA4` | `PA4 (A2)` | **Must remain analog input** — never configure as push-pull output while wired to `PA4`. Not 5 V-tolerant (`TT_a`). |
| `PB10` | `D6` | `TIM2_CH3` 100 kHz sample clock (D27, D43) | 1.5 kΩ | Arduino UNO `D5` (`T1`) | STM32 AF1 output (3.3 V) → UNO `D5` input (`pinMode(5, INPUT)`). UNO must never drive `D5` as an output. |
| `GND` | `GND` | Common ground reference | direct | Arduino UNO `GND` | Required whenever the UNO counter is connected. |
| `PB10` | `D6` | `TIM2_CH3` sample clock (D27) | none (LA input) | Logic analyzer `CH0` (user's bench setup, 2026-12-04) | LA input is high-impedance; shares the node with the UNO counter. |
| `PA9` | `D8` / CN10-21 | `DBG_ISR`, high while DMA ISR runs (D28) | none (LA input) | Logic analyzer `CH1` (user's bench setup) | Firmware push-pull output into a high-impedance LA input. Driving it is safe only while nothing else is connected. |
| `PA10` | `D2` / CN10-33 | `DBG_AUX`, LPUART1 TX busy (D28) | none (LA input) | Logic analyzer `CH2` (user's bench setup) | Same as `PA9`. |
| `GND` | `GND` | Common ground reference | direct | Logic analyzer `GND` | Required whenever the LA is connected. |

### Why the series resistors are required
- **Loopback (`PA4 → 1.1 kΩ → PA0 & PA1`):** Limits fault current to ≤ 3.0 mA if a
  firmware bug ever configures `PA0` or `PA1` as a push-pull output against the buffered
  DAC on `PA4`. 1.1 kΩ stays well within D29's `< 4.7 kΩ` ADC source-impedance budget at
  100 kS/s. (Note: `PA0` and `PA1` share the node after the 1.1 kΩ resistor, so neither
  pin may ever be driven as a digital output.)
- **Counter (`PB10 → 1.5 kΩ → UNO D5`):** `PB10` is 5 V-tolerant (`FT`) while VDD is
  present, and the UNO runs at 5 V (`V_IH ≥ 3.0 V` at 5 V, so 3.3 V reads HIGH). The
  1.5 kΩ series resistor protects both MCUs against accidental output contention or
  back-powering if the Nucleo is unpowered while the UNO is plugged in.

## 2. Debug pins

`PA9` and `PA10` are on the standing logic-analyzer wiring above (fx2lafw clone at 0925:3881, used with sigrok-cli; see `results/phase1/README.md`).

| STM32 pin | Arduino header | Function (Decision) | Notes |
|---|---|---|---|
| `PA9` | `D8` / CN10-21 | `DBG_ISR` — high while DMA ISR runs (D28) | Free for logic analyzer probe; UCPD dead-battery pull-downs disabled in `gpio.c`. |
| `PA10` | `D2` / CN10-33 | `DBG_AUX` — high while LPUART1 TX is busy, from `serial_write` until TC (D28) | Stands in for `PA2`, which is on no header with SB17/SB23 ON (UM2505 Table 11). |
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
