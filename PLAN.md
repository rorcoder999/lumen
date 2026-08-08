# LUMEN — Nucleo-L476RG Visible Firmware
## Claude Code Build Plan

**Target:** NUCLEO-L476RG (MB1136), ST-LINK/V2-1 onboard, Windows host
**Goal:** One firmware image, mode-switchable at runtime, where every feature is visible either on **LD2 (PA5)** or in the **ST-LINK VCP terminal**. Exactly one jumper wire is needed, and only for the final mode.

---

## 0. Hard board facts — treat as ground truth, do not re-derive

| Item | Value |
|---|---|
| MCU | STM32L476RGT6, Cortex-M4F, 1 MB dual-bank flash, 128 KB SRAM |
| LD2 (user LED) | **PA5**, active high. Also `TIM2_CH1` (AF1) and **`DAC1_OUT2`** (analog) |
| B1 (user button) | **PC13**, active **LOW**, `EXTI13`, weak onboard RC debounce |
| VCP UART | `USART2` on **PA2 (TX) / PA3 (RX)**, AF7, via SB13/SB14 to ST-LINK |
| LPUART on same pins | `LPUART1` = PA2/PA3 on **AF8** — enables wake-from-Stop2 on the same terminal |
| MCO | **PA8** (AF0) |
| DAC1_OUT1 | **PA4** (also `ADC1_IN9`) |
| ADC loopback input | **PA0** = `ADC1_IN5` |
| VREFINT | `ADC1_IN0` |
| Temp sensor | `ADC1_IN17` |
| VBAT/3 | `ADC1_IN18` |
| 96-bit UID | `0x1FFF7590` |
| `TS_CAL1` (30 °C) | `0x1FFF75A8` (uint16) |
| `VREFINT_CAL` | `0x1FFF75AA` (uint16) |
| `TS_CAL2` (130 °C) | `0x1FFF75CA` (uint16) |
| Cal reference VDDA | 3.0 V (**not** 3.3 V — this is the classic bug) |
| IDD measurement | JP6 jumper on MB1136 |

> **Phase 1 must verify the three cal addresses against RM0351 / the L476 datasheet before any temperature code is written.** If the read-back values are `0xFFFF` or wildly out of range (TS_CAL1 should land roughly 1000–1100 counts, VREFINT_CAL roughly 1500–1700), stop and re-check the addresses.

**Pin conflict to design around:** PA5 is LD2 **and** TIM2_CH1 **and** DAC1_OUT2. Mode switching must fully de-init the outgoing peripheral and reconfigure the GPIO mode before the incoming one starts. Build this as an explicit `pa5_claim(PA5_OWNER_GPIO | PWM | DAC)` function with an assert, not as ad-hoc code scattered through mode handlers.

---

## 1. Toolchain — decide once, then never touch it again

**Primary: PlatformIO CLI.** Chosen because every step is a shell command, which is what an agentic loop needs.

```ini
; platformio.ini
[env:nucleo_l476rg]
platform = ststm32
board = nucleo_l476rg
framework = stm32cube
upload_protocol = stlink
monitor_speed = 115200
monitor_filters = direct          ; REQUIRED — passes ANSI escapes through
build_flags =
    -DUSE_HAL_DRIVER
    -DSTM32L476xx
    -Wall -Wextra
    -Og -g3
    -u _printf_float
build_unflags = -Os
```

Commands Claude Code will use:

```bash
pio run                      # build
pio run -t upload            # flash
pio device list              # find the VCP COM port
pio device monitor           # terminal (Ctrl+C to exit)
pio run -t size              # flash/RAM usage
```

**Fallback if PlatformIO misbehaves:** STM32CubeCLT + CMake + `STM32_Programmer_CLI -c port=SWD -w .pio/build/.../firmware.elf -rst`. Do **not** switch mid-project; pick one in Phase 0 and record the decision in `CLAUDE.md`.

**Do not use STM32CubeMX.** This project writes its own `SystemClock_Config()` and peripheral init. Regenerating from CubeMX will clobber hand-written low-power and clock code.

---

## 2. Repo layout

```
lumen/
├── PLAN.md                  # this file
├── CLAUDE.md                # persistent agent instructions (see §3)
├── platformio.ini
├── include/
│   └── lumen_config.h       # all tunables, one place
└── src/
    ├── main.c
    ├── core/
    │   ├── clock.c/.h       # SystemClock_Config, MSI/HSI/LSE, MCO
    │   ├── sched.c/.h       # cooperative tick scheduler
    │   ├── button.c/.h      # PC13 debounce → short/long/double events
    │   └── faults.c/.h      # HardFault handler, reset-cause decode
    ├── io/
    │   ├── vcp.c/.h         # USART2 DMA TX ring + IT RX
    │   ├── cli.c/.h         # line editor + command table
    │   └── ansi.h           # escape-code macros, OLED-black palette
    ├── sense/
    │   ├── adc.c/.h         # scan+DMA: VREFINT, TEMP, VBAT, IN5
    │   └── calib.c/.h       # factory cal, VDDA correction, °C conversion
    ├── viz/
    │   ├── pa5.c/.h         # PA5 ownership arbiter (GPIO | PWM | DAC)
    │   ├── pwm.c/.h         # TIM2_CH1 + DMA gamma LUT
    │   ├── dac.c/.h         # DAC1 both channels, TIM6 trigger + DMA
    │   ├── dash.c/.h        # ANSI live dashboard
    │   └── chart.c/.h       # scrolling sparkline + FFT bar renderer
    └── modes/
        ├── mode.h           # mode vtable: enter/tick/exit/name
        └── m00_breathe.c ... m09_scope.c
```

Every mode is a struct with `enter()`, `tick(dt_ms)`, `exit()`, `name`, `help`. The mode table is the only place a new feature gets registered. This is what keeps the firmware from turning into a 3000-line `main.c`.

---

## 3. `CLAUDE.md` — write this file first, in Phase 0

```markdown
# LUMEN firmware — agent rules

## Build & verify loop
Every change: `pio run` must pass with zero warnings before flashing.
After `pio run -t upload`, state the expected *visible* result and ask the
user to confirm what they actually saw. Do not proceed on assumption.

## Hard rules
- Never call HAL_Delay() outside init. All timing goes through sched.c.
- No blocking, no printf, no HAL_*_Transmit inside any ISR.
- All UART output goes through vcp_write(); it is DMA-backed and non-blocking.
- PA5 is shared by GPIO/TIM2_CH1/DAC1_OUT2. Only pa5.c may configure it.
  Any other file touching PA5 is a bug.
- Magic numbers live in include/lumen_config.h, nowhere else.
- Factory calibration is scaled to 3.0 V VDDA, never 3.3 V.
- Before enabling any Stop/Standby mode, set DBGMCU->CR debug bits or the
  ST-LINK will drop and require a connect-under-reset to recover.

## Recovery procedure (tell the user, don't guess)
If flashing fails after a low-power mode: hold RESET, start
`pio run -t upload`, release RESET when erase begins. Or use
`STM32_Programmer_CLI -c port=SWD mode=UR`.

## Style
C11, `stdint.h` types, `static` by default, one public header per module.
Doxygen-style briefs on public functions only.
```

---

## 4. Phased build — each phase ends in something visible

### Phase 0 — Toolchain smoke test
- Init repo, write `platformio.ini` and `CLAUDE.md`.
- Minimal `main.c`: `HAL_Init()`, enable GPIOA, toggle PA5 in a crude `for` loop.
- **Visible:** LD2 blinks. Nothing else matters yet.
- **Gate:** `pio run -t upload` succeeds and blink is seen. Record the COM port in `CLAUDE.md`.

### Phase 1 — Clock tree + proof on a pin
- `SystemClock_Config()`: MSI 4 MHz → PLL (M=1, N=40, R=2) → **80 MHz** SYSCLK, AHB/APB1/APB2 ÷1. Flash latency **4 WS**, and enable prefetch + ICACHE + DCACHE + ART.
- Enable **LSE** (32.768 kHz crystal is fitted on MB1136, X3) for RTC.
- Enable **MSI PLL-mode** (`RCC_MSIRANGE` autotrim against LSE) — this is the L4 party trick.
- Route SYSCLK/16 to **MCO on PA8**.
- Blink LD2 at exactly 1 Hz derived from SysTick.
- **Visible:** LED at a believably exact 1 Hz. If it runs 20× slow, PLL didn't engage and you're still on MSI.
- **Gate:** Verify `SystemCoreClock == 80000000`. If they own a scope or logic analyser, confirm 5 MHz on PA8.

### Phase 2 — VCP + CLI shell
- USART2, 115200 8N1, **DMA1 TX** (circular ring buffer, `vcp_write()` never blocks) and **interrupt RX** into a line buffer.
- CLI with backspace handling, command table, `help` auto-generated from the table.
- Initial commands: `help`, `uid`, `clocks`, `reset`, `resetcause`, `ver`.
- `resetcause` decodes `RCC->CSR` (POR / PIN / SW / IWDG / WWDG / LPWR) and `PWR->SR1`, then clears the flags.
- **Visible:** A working prompt in `pio device monitor`. Typing `uid` prints the 96-bit ID.
- **Gate:** Flood-test — send 200 lines back to back, confirm no dropped or garbled characters (proves the DMA ring is correct).

### Phase 3 — Scheduler + button events
- SysTick 1 ms tick, cooperative task table (`{period_ms, next_due, fn}`), main loop dispatch, `WFI` when idle.
- PC13 via EXTI13 falling+rising, 20 ms software debounce state machine on the tick, emitting `BTN_SHORT` / `BTN_LONG` (>800 ms) / `BTN_DOUBLE` (<300 ms gap).
- Mode registry: `BTN_SHORT` = next mode, `BTN_LONG` = mode 0, CLI `mode <n>` = jump.
- On every mode change, print the new mode name in colour and flash LD2 *n+1* times.
- **Visible:** Press the button, LED counts out the mode number, terminal names it.
- **Gate:** No double-triggering across 50 presses. No missed long-press.

### Phase 4 — Mode 0/1: PWM breathe, done properly
- TIM2_CH1 PWM, ~20 kHz carrier, 12-bit resolution, **DMA-fed 256-entry gamma LUT** (γ ≈ 2.2, generated at build time by a small Python script in `tools/`, not hand-typed).
- Mode 0 = breathe. Mode 1 = same LUT rendered as a **linear** ramp for comparison.
- **Visible:** Mode 0 is a smooth organic fade. Mode 1 visibly bunches at the bright end. This is the gamma lesson, and it is obvious to the naked eye.
- **Gate:** Zero CPU in the fade loop — DMA does all of it. Verify by adding a busy task and confirming the fade doesn't stutter.

### Phase 5 — ADC + honest calibration
- ADC1, 12-bit, scan mode, DMA, sampling **VREFINT / TEMP / VBAT**. Long sample time (**247.5 cycles minimum** for the internal channels — short sample times silently produce garbage here).
- Enable `VREFEN`, `TSEN`, `VBATEN` in `ADC123_COMMON->CCR`, then wait the sensor startup time (~120 µs for temp).
- `calib.c`:
  - `vdda_mv = 3000 * VREFINT_CAL / vrefint_raw`
  - Scale the raw temp reading to the cal reference before interpolating between TS_CAL1/TS_CAL2.
  - `vbat_mv = 3 * raw * vdda_mv / 4095`
- CLI: `temp`, `vdda`, `vbat`, `adc` (raw dump).
- **Visible:** `temp` reads plausibly (die runs ~5–10 °C above ambient). Pinch the chip between two fingers and the number climbs within seconds.
- **Gate:** VDDA must read 3250–3350 mV. If it reads ~3000 the cal scaling is wrong; if it reads garbage the cal addresses are wrong.

### Phase 6 — Mode 2/3: the LED as an instrument
- **Mode 2 — thermal bar.** LD2 brightness maps linearly across a configurable window (default 25–45 °C) via the PWM LUT. Terminal simultaneously prints the numeric value.
- **Mode 3 — blink-code telemetry.** Encode temperature as avionics-style fault code: long pulse = tens digit, short pulse = units, 2 s gap, repeat. Decoding it by eye is the point.
- **Visible:** Warm the chip with a finger and mode 2 brightens continuously; mode 3 changes its pulse pattern.
- **Gate:** Both modes hand PA5 back cleanly — switching 2→3→2 twenty times must not leave the LED stuck.

### Phase 7 — Mode 7/8: terminal as a display
- `ansi.h`: cursor save/restore/goto, clear-to-EOL, hide cursor, 24-bit colour. **True-black `\e[48;2;0;0;0m` background**, single accent colour, dim grey chrome.
- **Mode 7 — live dashboard**, redrawn in place at 5 Hz, never scrolling: die temp, VDDA, VBAT, uptime, SYSCLK source, last reset cause, current mode, free stack watermark.
- **Mode 8 — scrolling sparkline**, 60 columns of temperature history using block glyphs `▁▂▃▄▅▆▇█`, auto-ranging Y axis with the min/max printed.
- **Visible:** A static, flicker-free instrument panel. Blow on the chip and the sparkline visibly dips.
- **Gate:** No flicker at 5 Hz — that means differential redraw or a single write per frame, not a full clear-and-repaint.

### Phase 8 — Mode 4/5: interaction and persistence-of-vision
- **Mode 4 — reaction timer.** Enable the **RNG** peripheral for the random 1–5 s delay. TIM5 (32-bit) at 1 µs tick measures latency. LED replies with brightness inversely proportional to reaction time; exact milliseconds plus a running best/mean/σ table go to the terminal.
- **Mode 5 — POV wand.** Blink LD2 at ~600 Hz from a column bitmap of a 5×7 font, string configurable via CLI `pov <text>`. Wave the board through the air in a dark room.
- **Visible:** Mode 4 gives a satisfying game loop. Mode 5 floats text in mid-air.
- **Gate:** Reaction timing accurate to ±1 ms; POV column rate stable enough that the text doesn't shear.

### Phase 9 — Mode 6: low-power ladder you can watch
This is the flagship mode and the most L4-specific thing on the board.

- Set `DBGMCU->CR |= DBG_SLEEP | DBG_STOP | DBG_STANDBY` **only when a `LUMEN_DEBUG` build flag is set** — leave it off for real current measurement, because the debug clocks dominate the µA figure.
- RTC on LSE, wakeup timer for the sleep interval.
- Ladder, stepped by button or `lp <mode>`: **Run 80 MHz → Run MSI 2 MHz → LP-Run → Sleep → Stop 1 → Stop 2 → Standby → Shutdown**.
- Visible protocol on each rung: **three fast flashes** = entering, board goes fully dark for 10 s, **two flashes** = awake, then the terminal prints the mode just exited and the wake source decoded from `PWR->SR1`.
- After Standby/Shutdown, prove persistence: a boot counter kept in an **RTC backup register** survives, and `resetcause` reports the low-power exit.
- Re-entry from Stop 2 must reconfigure the clock tree — the L4 wakes on **MSI**, not on your PLL. Forgetting this is the single most common bug in this phase and shows up as a terminal spewing garbage after wake.
- Optional stretch: remap PA2/PA3 to **LPUART1 (AF8)**, enable start-bit wakeup, and wake the board from Stop 2 by typing a character. Sub-10 µA and still listening.
- **Visible:** The board genuinely dies and comes back on its own. With JP6 pulled and a multimeter inline, the µA/mode table is real data for the APOGEE payload budget.
- **Gate:** All eight rungs enter and exit without a lockup. If the ST-LINK drops, use the recovery procedure in `CLAUDE.md` — that's expected, not a failure.

### Phase 10 — Mode 9: the one-wire oscilloscope
**Only external part in the project: one jumper, PA4 → PA0.**

- DAC1_OUT1 (PA4) fed by **TIM6 TRGO + DMA** from a waveform buffer: sine, square, triangle, and a linear chirp. Frequency and amplitude set by CLI.
- ADC1_IN5 (PA0) sampled by **TIM3 TRGO + DMA** into a 256-point buffer.
- Render captured waveform as ASCII art in the terminal, then run **CMSIS-DSP `arm_rfft_fast_f32`** (256-point) and draw the magnitude spectrum as a horizontal bar graph.
- CLI: `gen sine 1000`, `gen chirp 100 5000`, `scope`, `fft`.
- **Visible:** You generate a signal and see both its waveform and its spectrum drawn in the terminal, on the same chip, over one wire. Move the chirp and watch the FFT peak walk across the bars.
- **Gate:** A 1 kHz sine must produce a single dominant bin at the correct index. If the peak is at the wrong frequency, the TIM3 sample rate is misconfigured — check the prescaler arithmetic, not the FFT.

### Phase 11 — Hardening and polish
- **IWDG** enabled with a `kick` task; CLI `hang` deliberately stalls to prove the watchdog resets and `resetcause` reports IWDG.
- HardFault handler that dumps the stacked frame (PC, LR, PSR, CFSR/HFSR decode) over VCP before resetting.
- `stats` command: uptime, loop rate, max task jitter, stack high-water mark.
- Boot banner with an ASCII logo, firmware version, git hash injected as a build flag, and the mode list.
- README with a photo of each mode and the measured µA table.

---

## 5. Known pitfalls — put these in `CLAUDE.md` too

1. **Cal is referenced to 3.0 V, board runs at 3.3 V.** Every internal-channel reading must be scaled through `VREFINT_CAL` first.
2. **Internal ADC channels need long sample times.** 247.5 cycles minimum for temp/VREFINT. Fast sampling gives plausible-looking wrong numbers, which is worse than obvious failure.
3. **L4 wakes from Stop on MSI.** Reconfigure the clock in the wake path or every UART byte after wake is corrupt.
4. **The debugger blocks low-power modes** unless DBGMCU bits are set — and setting them ruins your current measurement. Two build configs, not one.
5. **PA5 triple-duty.** Enforce ownership in one file or you will chase a stuck LED for an hour.
6. **`monitor_filters = direct`** — without it, PlatformIO's terminal eats ANSI escapes and the dashboard renders as garbage.
7. **DAC output buffer** must be enabled for driving the LED; it limits swing near the rails, so the fade won't reach true zero. That's expected — mention it in the mode's help text rather than "fixing" it.
8. **B1 is active low** and floats high via onboard pull-up. Configure as `GPIO_PULLUP`, trigger on falling.

---

## 6. Suggested Claude Code session opener

```
Read PLAN.md and CLAUDE.md. We are building LUMEN on a NUCLEO-L476RG that is
already connected and flashable from this machine.

Start at Phase 0 only. Do not write any code beyond Phase 0's scope.
Create the repo skeleton, platformio.ini, CLAUDE.md, and a minimal blink.
Then build, flash, and tell me exactly what I should see on the board.

Wait for my confirmation before starting Phase 1. Work one phase per
session; at the end of each phase, update CLAUDE.md with anything you
learned about this specific board that a future session would need.
```

---

## 7. Optional escalation

If you later add a **0.96" SSD1306 I²C OLED** (PB8/PB9, ~₹150), every mode above gains a real screen — the sparkline, FFT, and low-power ladder all become graphical, and the reaction timer becomes a proper game. The architecture already supports it: add a `viz/oled.c` renderer and give each mode an optional `draw()` method alongside `tick()`. Nothing else changes.
