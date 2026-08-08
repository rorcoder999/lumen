# LUMEN firmware — agent rules

Read `PLAN.md` first. Work **one phase per session**. At the end of each phase,
append anything learned about *this specific board or host* to §Board log below.

## Toolchain (LOCKED — decided Phase 0, do not migrate)

**PlatformIO CLI**, `framework = stm32cube`. The fallback (CubeCLT + CMake +
`STM32_Programmer_CLI`) is *not* to be adopted mid-project.

`pio` is **not on PATH** on this host. Always invoke it by full path:

```
& "$env:USERPROFILE\.platformio\penv\Scripts\pio.exe" run
```

| Command | Purpose |
|---|---|
| `pio run` | build |
| `pio run -t upload` | flash |
| `pio run -t size` | flash/RAM usage |
| `pio device list` | find the VCP COM port |
| `pio device monitor` | terminal (Ctrl+C to exit) |

**Do not use STM32CubeMX.** This project hand-writes `SystemClock_Config()` and
all peripheral init. Regenerating would clobber the low-power and clock code.

## Build & verify loop

Every change: `pio run` must pass with **zero warnings** before flashing.
After `pio run -t upload`, state the expected *visible* result and ask the user
to confirm what they actually saw. Do not proceed on assumption.

## Hard rules

- Never call `HAL_Delay()` outside init. All timing goes through `sched.c`.
- No blocking, no `printf`, no `HAL_*_Transmit` inside any ISR.
- All UART output goes through `vcp_write()`; it is DMA-backed and non-blocking.
- PA5 is shared by GPIO / TIM2_CH1 / DAC1_OUT2. **Only `src/viz/pa5.c` may
  configure it.** Any other file touching PA5 is a bug.
- Magic numbers live in `include/lumen_config.h`, nowhere else.
- Factory calibration is scaled to **3.0 V** VDDA, never 3.3 V.
- Before enabling any Stop/Standby mode, set `DBGMCU->CR` debug bits or the
  ST-LINK will drop and require a connect-under-reset to recover.

## Known pitfalls

1. **Cal is referenced to 3.0 V, board runs at 3.3 V.** Every internal-channel
   reading must be scaled through `VREFINT_CAL` first.
2. **Internal ADC channels need long sample times** — 247.5 cycles minimum for
   TEMP/VREFINT. Fast sampling yields plausible-looking wrong numbers, which is
   worse than obvious failure.
3. **L4 wakes from Stop on MSI.** Reconfigure the clock tree in the wake path or
   every UART byte after wake is corrupt.
4. **The debugger blocks low-power modes** unless `DBGMCU` bits are set — and
   setting them ruins the current measurement. Two build configs, not one
   (`LUMEN_DEBUG` flag).
5. **PA5 triple-duty.** Enforce ownership in one file or you will chase a stuck
   LED for an hour.
6. **`monitor_filters = direct`** — without it PlatformIO's terminal eats ANSI
   escapes and the dashboard renders as garbage.
7. **DAC output buffer** must be enabled to drive the LED; it limits swing near
   the rails so the fade will not reach true zero. Expected — document it in the
   mode's help text rather than "fixing" it.
8. **B1 is active low** and floats high via the onboard pull-up. Configure as
   `GPIO_PULLUP`, trigger on falling.

## Recovery procedure (tell the user, don't guess)

If flashing fails after a low-power mode: hold RESET, start `pio run -t upload`,
release RESET when erase begins. Or:

```
STM32_Programmer_CLI -c port=SWD mode=UR
```

## Style

C11, `stdint.h` types, `static` by default, one public header per module.
Doxygen-style briefs on public functions only.

---

## Board log — facts verified on *this* hardware and host

### Phase 0 (host + board identification)

- **VCP COM port: `COM12`** — enumerates as "STMicroelectronics STLink Virtual
  COM Port (COM12)", USB `VID_0483&PID_374B` (ST-LINK/V2-1 composite).
  The debug interface enumerates separately as "ST-Link Debug".
- Host: Windows 11, PowerShell 5.1 primary shell. Python 3.14.6 and git 2.55 on
  PATH (Python is available for the Phase 4 gamma-LUT generator in `tools/`).
- PlatformIO Core 6.1.19, installed but **not on PATH** (see §Toolchain).
- Only the `espressif32` platform was pre-installed; `ststm32` + the STM32Cube
  L4 framework download on the first `pio run` (several hundred MB, one-time).
- **Deviation from `PLAN.md` §1:** the plan's `-u _printf_float` is written as
  `-Wl,-u,_printf_float` in `platformio.ini`. PlatformIO puts `build_flags` into
  CCFLAGS *and* LINKFLAGS; `-u` is linker-only, and the bare form leaks into
  compile lines. `-Wl,` keeps it linker-scoped, which the zero-warnings rule
  requires. Same effect on float `printf`. Verified: build is warning-free.

### Phase 0 — resolved toolchain versions

| Package | Version |
|---|---|
| platform ST STM32 | 19.7.1 |
| framework-stm32cubel4 | 1.18.1 |
| toolchain-gccarmnoneeabi | 1.70201.0 → **GCC 7.2.1** |
| tool-openocd | 3.1200.7 (0.12.0+dev) |

**GCC is 7.2.1 — old.** The `ststm32` platform pins
`>=1.60301.0,<1.80000.0`, so a newer arm-gcc cannot be used without unpinning.
Consequences to remember: C11 is fine, but do not reach for C17/C23 constructs
or newer diagnostics. Relevant again at Phase 10 (CMSIS-DSP).

### Phase 0 — RAM figure differs from PLAN.md, and PLAN.md is not wrong

PlatformIO reports **98304 bytes (96 KB)** of RAM, while `PLAN.md` §0 says
128 KB. Both are correct: the L476RG has 96 KB SRAM1 + 32 KB SRAM2 = 128 KB, and
the stock `tool-ldscripts-ststm32` linker script maps **only SRAM1**. SRAM2 is
unused unless a custom ldscript is supplied. Matters at Phase 7/11 when
reporting the stack high-water mark — the ceiling is 96 KB, not 128 KB.

### Phase 0 — host quirks that will recur

- **openocd writes its normal progress to stderr.** Under PowerShell 5.1 this
  surfaces as a red `NativeCommandError` block even on a completely successful
  flash. **Trust `$LASTEXITCODE` and the `[SUCCESS]` line, not the red text.**
  Do not add `2>&1` to native calls (it makes this worse); redirect the whole
  command to a log file and read the file.
- **First-run package download hung once**, stalling at 40 MB with the process
  alive and the network fine. Fix that worked: kill the `pio`/`python`
  processes, delete `~/.platformio/.cache/downloads/tmp*` and `*.lock`, re-run.
  It then downloaded and built normally. If a first build sits silent for
  minutes, check for a stalled tmp file before assuming a slow link. Note that
  Windows reports **stale size/mtime for open handles** — get the true size via
  `[System.IO.File]::Open(path,'Open','Read','ReadWrite').Length`.
- **Never pipe `pio` through `Select-Object`/`Tee-Object` for a long build** —
  the pipe buffers until exit, so a backgrounded build shows no interim output.
  Redirect to a file instead.
- Cold build (full HAL) ≈ 120 s; flash+verify ≈ 35 s.

### Phase 0 — measured baseline

- Firmware: **RAM 520 B**, **Flash 11276 B** (blink only).
- No `SystemClock_Config()` yet, so the MCU runs on its reset default
  **MSI 4 MHz**; `HAL_Init()` does not change this.
- `crude_delay()` disassembles to a 14-cycle loop body × 200000 iterations
  ≈ 2.8 Mcycles ≈ 0.7 s per half-period → observed blink ≈ **0.7 Hz**
  (~1.4 s period). This is approximate on purpose; Phase 1 replaces it with an
  exact SysTick-derived 1 Hz at 80 MHz.
