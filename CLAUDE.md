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

---

### Phase 1 — clock tree, verified on hardware over SWD

**Result: full pass.** RAM 552 B, Flash 14524 B. Build clean.

`PLAN.md` §0's LSE claim is **confirmed on this board**: `RCC_BDCR = 0x3`
(LSEON|LSERDY), so **X3 32.768 kHz is fitted and starts at the default
(lowest) LSEDRIVE**. No need to raise `__HAL_RCC_LSEDRIVE_CONFIG()` — and don't,
because drive strength is Phase 9 current budget.

Known-good register baseline at 80 MHz (compare against this whenever a later
phase makes the clock tree suspect, especially Phase 9 wake paths):

| Register | Value | Decode |
|---|---|---|
| `SystemCoreClock` | `0x04C4B400` | **80 000 000** — the Phase 1 gate |
| `RCC_CR` | `0x0300006F` | MSION/MSIRDY, **MSIPLLEN=1**, MSIRGSEL=1, MSIRANGE=6 (4 MHz), PLLON/PLLRDY |
| `RCC_CFGR` | `0x4100000F` | SW=3, **SWS=3 (PLL actually driving SYSCLK)**, HPRE/PPRE1/PPRE2 = ÷1, MCOSEL=SYSCLK, MCOPRE=÷16 |
| `RCC_PLLCFGR` | `0x01002801` | PLLSRC=MSI, M=1, N=40, R=2, PLLREN=1 |
| `RCC_BDCR` | `0x00000003` | LSEON, LSERDY |
| `FLASH_ACR` | `0x00000704` | LATENCY=4, PRFTEN, ICEN, DCEN |

Independent timing check (does not trust any register decode): `uwTick`
advanced **5010 ms across ~5000 ms of host wall-clock** — 1:1, so SysTick really
is 1 ms at 80 MHz. A PLL that failed to engage would show a ~20× error here.

**`MSIPLLEN=1` means SYSCLK is LSE-accurate (~20 ppm), not MSI-accurate (~1%).**
Every baud rate and timebase from here on inherits that for free — no HSE
needed. The hardware interlock is real: MSIPLLEN will not set unless LSE is
already ready, which is why `clock_init()` starts LSE *before* the PLL switch.

#### L4 has no separate "ART" bit
`PLAN.md` §Phase 1 asks for "prefetch + ICACHE + DCACHE + ART". On STM32L4
**ART *is* those three** — there is no fourth enable (that's F7's `ARTEN`).
Also note `FLASH_ACR`'s reset value is `0x600`, i.e. **ICEN and DCEN are already
on at reset**; only `PRFTEN` actually needed setting.

#### Inspecting a running board over SWD (no UART required)
This worked and is the tool of choice until Phase 2, and again whenever the VCP
is untrustworthy (Phase 9 wake bugs):

```bash
openocd -s <pkg>/openocd/scripts -f interface/stlink.cfg -c "transport select swd" -f target/stm32l4x.cfg -f gate.tcl
```

Two hard-won details:
- **`transport select hla_swd` fails** on this ST-LINK ("Debug adapter doesn't
  support 'hla_swd'"). Use `transport select swd` (dapdirect). Omitting it works
  but emits a DEPRECATED warning.
- **`mdw` output never reaches a redirected log.** Use a `-f` script with
  `read_memory` + `echo [format ...]` instead. A working `gate.tcl` pattern:
  `set v [lindex [read_memory $addr 32 1] 0]`.
- Halt/read/`resume` is safe here; SWD clock settles at 480 kHz (500 kHz is
  not matchable and openocd says so — harmless).
- ST-LINK firmware on this board: **V2J48M35**.

#### Free data point for Phase 5
ST-LINK reports **target voltage 3.26 V**. That is consistent with the Phase 5
gate expecting VDDA in 3250–3350 mV, and is an independent cross-check when the
factory-cal maths is being debugged.

#### Phase 1 additions to platformio.ini
Added `-Isrc` so modules can include as `"core/clock.h"`.
`_Static_assert` compiles, so the toolchain is in a **C11** dialect (gnu11) —
compile-time PLL range checks in `clock.c` are legal.

#### Debt deliberately carried, do not forget
- `main.c` still configures **PA5 directly**. That is legal only while exactly
  one claimant exists. **Phase 4 must move it into `src/viz/pa5.c`** when
  TIM2_CH1/DAC1_OUT2 arrive, per the hard rule above.
- `SysTick_Handler()` lives in `main.c` and only calls `HAL_IncTick()`.
  **Phase 3 moves tick ownership into `core/sched.c`.** Note it must exist
  *before* `clock_init()` runs: the HAL's 5 s LSE wait spins on `HAL_GetTick()`,
  so without this handler the board hangs in clock init instead of failing.
- The blink loop polls `HAL_GetTick()` in `main()`. Not a `HAL_Delay()` (so the
  hard rule holds), but Phase 3 replaces it with a scheduler task.

---

### Phase 2 — VCP + CLI, gate passed

**Result: pass.** RAM 5252 B, Flash 23444 B. Build clean.
Gate: 200/200 flood lines intact, and a 10× stress run of **2000 lines /
154 KB with `dropped=0 errors=0`**. Sustained ~11.5 KB/s once the host-side
quiet-timeout is subtracted — i.e. the link is saturated at 115200 8N1.

#### The bug this phase actually taught (do not reintroduce)
First implementation **failed its own gate**: 198/200 lines, `dropped=132`.
Cause was not the ring logic but **DMA chunk size**. `tx_start_locked()` handed
the DMA the whole contiguous run, which with a full ring and `tail == 0` is 4095
bytes. **The ring tail only advances when a transfer completes**, so a producer
waiting on a full ring is blocked for the entire in-flight transfer — 4095 bytes
at 115200 8N1 is **356 ms**, overrunning `vcp_write_all()`'s 200 ms no-progress
timeout, which then discarded good bytes mid-line.

Fix: `LUMEN_VCP_TX_CHUNK_MAX = 256`, bounding the stall to ~22 ms. There is now a
`_Static_assert` in `vcp.c` that fails the build if the chunk time ever exceeds
half the write timeout, so changing the baud or the cap cannot silently
reintroduce this. **The general lesson for Phase 7/10: with a linear DMA
draining a ring, chunk size is a latency bound on the producer, not just a
throughput knob.**

Ring high-water sitting at `4095/4096` is **normal and not a warning** — the
producer always outruns a 115200 line. What matters is `dropped == 0`.

#### Verified peripheral mapping
- **USART2_TX = DMA1 Channel 7, request 2** (`DMA1_CSELR` field `C7S`, pos 24).
  Confirmed working. DMA1 Channel 6 / request 2 is USART2_RX if ever needed.
- RX is per-byte `RXNEIE`; **ORE must be cleared explicitly via `ICR`** or RXNE
  never fires again. Handled in `USART2_IRQHandler`.
- IRQ priorities: USART2 = 5, DMA1_Ch7 = 6, both below SysTick (0).
- The HAL is used only for GPIO + `HAL_UART_Init()` (to get BRR from PCLK1); the
  HAL UART *API* is never used, so there is no HAL state machine in the path.
  Baud stays correct even if `clock_init()` fails, because the HAL derives the
  divisor from the actual PCLK1 — the terminal survives to diagnose the failure.

#### Automated hardware testing from the host — use this in later phases
Driving the CLI from PowerShell beats eyeballing `pio device monitor`, and it is
how the Phase 2 gate was actually proven. Working harnesses are kept at
`scratchpad/clitest.ps1` and `scratchpad/stress.ps1`. Essentials:

- `New-Object System.IO.Ports.SerialPort 'COM12',115200,'None',8,'One'`
- **Set `$p.ReadBufferSize = 1048576` *before* `Open()`** — it cannot be changed
  afterwards, and the 4 KB default can lose bytes on a long flood, which
  produces a fake device-side failure.
- Read with a *quiet-timeout* loop (drain while `BytesToRead > 0`, stop after N
  ms of silence). Remember that quiet period is included in any elapsed-time
  measurement.
- **`pio device monitor` must not be running** — it holds the port exclusively.
- Send commands with a bare `\r`; the CLI swallows a following `\n`.

#### Reset-cause behaviour observed on this board
- Flashing via openocd leaves **`PIN`** (it asserts NRST). Not `BOR`, because the
  board never lost power.
- `NVIC_SystemReset()` reports **`SW PIN`** — both, because on STM32 an internal
  reset source also drives the NRST pin low. Expected, not a decode bug.
- `RCC_CSR` low bits read `0x600` — that is **`MSISRANGE` (range 6 = 4 MHz)**,
  not reset flags. Only bits 23–31 are causes.
- L4 has **no `PORRSTF`**; a true power-on reset shows up as `BOR`.

#### Not a bug: truncated boot banner
If the terminal attaches *after* boot, the banner appears cut mid-word
("`sysclk 80000000 H`"). That is the ST-LINK VCP's buffer being overwritten
before the host attached. Captured with the port already open (via the `reset`
command) the banner is complete. **Don't chase this.**

#### This board's identity
`uid` = `203339583942500500400032`
(w2=`20333958` w1=`39425005` w0=`00400032`). Handy if a second Nucleo ever
appears on the bench.

#### Debt carried into Phase 3
- `cli_poll()` is called directly from the `main()` loop; Phase 3 makes it a
  scheduler task.
- Commands are registered via `cli_register()`, so later modules add their own
  tables instead of editing `cli.c`. `LUMEN_CLI_MAX_CMD_GROUPS` is 8 — raise it
  when the mode modules start registering.
- `ver` has no git hash yet; Phase 11 injects it as a build flag.

---

### Phase 3 — scheduler, button gestures, mode registry

**Result: pass on everything testable from the host.** RAM 5672 B, Flash 28036 B.
Build clean. The one remaining item needs a human: the 50-physical-press gate.

#### Tick ownership moved
`SysTick_Handler()` now lives in **`core/sched.c`**, not `main.c`. It calls
`HAL_IncTick()` (still mandatory — HAL timeout loops spin on `HAL_GetTick()`)
then one optional callback installed with `sched_set_tick_isr()`. Only the button
debounce uses that hook.

Measured with cli 2 ms / btn 5 ms / led 10 ms / mode 10 ms:
**max dispatch lateness 0–1 ms, and 62 % of main-loop iterations idle in `WFI`.**
`tasks` prints this live — it is the quickest way to spot a task that has started
hogging the loop, and Phase 4's gate (fade must not stutter under load) will use
it.

The dispatcher **resyncs rather than burst-catching-up** when a task falls more
than a period behind. A catch-up burst would worsen an overload and would lie
about `dt_ms`.

#### Button: EXTI for wake, tick for timing
EXTI13 is enabled on both edges but **deliberately does no decoding** — its ISR
only counts edges (visible as `edges` in `btn`, bounce included) and exists to be
a Phase 9 wake source. All debounce and gesture timing runs off the 1 ms tick,
because timing a hold and a double-tap needs a clock, not an edge.

Two behaviours that look like bugs but are intended:
- **`BTN_LONG` fires the moment the hold passes 800 ms**, not on release. The
  release is then suppressed so it cannot also read as a short press.
- **`BTN_SHORT` is necessarily deferred by `LUMEN_BTN_DOUBLE_GAP_MS` (300 ms).**
  Until that window closes, a short press is indistinguishable from the first
  half of a double. This is inherent to supporting double-tap at all — do not
  "fix" the 300 ms lag.

#### `btn test` — debounce verified without touching the board
The decode is a state machine taking `(raw_level, now_ms)`, so it can be driven
from a synthetic 1 ms clock. `btn test` scripts six scenarios and **all six pass**:
clean short, bouncy short (5 contact toggles in 10 ms), 8 ms glitch rejected,
900 ms hold, double tap, two separate shorts. Re-run it after any timing change
to `lumen_config.h` — it is far faster than pressing a button.

#### Async printing: use the notify bracket
Phase 3 hit and fixed a real defect worth remembering, because Phases 6, 7 and 9
all print asynchronously. A mode banner printed from inside the `mode` command
called `cli_reprompt()` while `s_len` still held the typed line, producing
`lumen> mode 7lumen>` — a redrawn stale line plus a duplicated prompt. The line
had also already been chopped up with NULs by `tokenize()`.

Fixes now in place:
- `cli.c` retires the input line (`s_len = 0`) **before** invoking the handler.
- `cli_notify_begin()` / `cli_notify_end()` bracket any output that is not the
  echo of the current command. Both are no-ops while a command is executing
  (`cli_poll()` prints the prompt itself on return) and break/restore the line
  when the trigger was asynchronous.
- **Rule for later phases: never call `vcp_*` for unsolicited output without the
  notify bracket.**

#### Mode registry
All ten slots from `PLAN.md` exist now as shared no-op stubs, named per the plan
(`breathe ramp thermal blinkcode reaction pov lowpower dash spark scope`), each
with help text naming the phase that implements it. Every later phase replaces
its own rows and drops `STUB()` for them. A `_Static_assert` ties
`LUMEN_MODE_COUNT` to the table length so they cannot drift.

Mode changes call a **flash hook** (`modes_set_flash_hook`) rather than touching
the LED, so `mode.c` stays free of PA5 — which is what makes the Phase 4 move to
`viz/pa5.c` a small change.

`cli_register()` groups in use: builtins, sched, button, modes = **4 of 8**.
Phase 5 (adc), Phase 9 (lowpower) and Phase 10 (scope) will want three more.

#### Debt carried into Phase 4
- **PA5 is still owned by `main.c`** (`ld2_init/ld2_set/led_task`), which now runs
  *two* behaviours on it: the clock-status heartbeat and the mode count-out.
  Phase 4 adds PWM and DAC as claimants — that is the point at which
  `src/viz/pa5.c` must take over, and `led_task` moves with it.
