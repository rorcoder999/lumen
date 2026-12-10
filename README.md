# LUMEN

Perceptually linear LED dimming on an STM32 Nucleo-L476RG, where the fade costs
no CPU at all.

Linear duty is not linear brightness — the eye is the nonlinear part of the
system. LUMEN runs a 256-entry, 12-bit gamma-corrected lookup driven by timer
DMA: TIM1's update event raises a DMA request and DMA1 Channel 4 writes the next
table entry straight into the compare register. The mode's tick function has
nothing to do.

Proved by shipping a blocking three-second command mid-fade. The breathe does
not stutter, because the main loop was never driving it.

| | |
|---|---|
| Board | NUCLEO-L476RG (MB1136), ST-LINK/V2-1 onboard |
| Framework | `stm32cube` via PlatformIO CLI |
| LUT | 256 entries, 12-bit, gamma 2.2 |
| Breathe cycle | 4 s |

One firmware image, mode-switchable at runtime, where every feature is visible
either on LD2 (PA5) or in the ST-LINK VCP terminal.

## Build and flash

```bash
pio run -t upload
pio device monitor
```

Build plan and phase log: **[PLAN.md](PLAN.md)**.
