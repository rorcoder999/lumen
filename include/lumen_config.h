/**
 * LUMEN — all tunables, one place.
 *
 * Rule (CLAUDE.md): magic numbers live here and nowhere else. Peripheral bit
 * encodings are not tunables and stay in their driver.
 */
#ifndef LUMEN_CONFIG_H
#define LUMEN_CONFIG_H

/* ===== Clock tree (Phase 1) ============================================= */

/* MSI at RCC_MSIRANGE_6. This is also the reset default, and — importantly for
 * Phase 9 — what the L4 wakes up on after Stop. */
#define LUMEN_MSI_HZ                 4000000UL

/* MSI -> /M -> xN -> /R -> SYSCLK.  4 MHz / 1 * 40 / 2 = 80 MHz.
 * On this HAL version PLLM/PLLN/PLLR are raw divider values, not encoded
 * macros, so these feed HAL_RCC_OscConfig() directly. */
#define LUMEN_PLL_M                  1U
#define LUMEN_PLL_N                  40U
#define LUMEN_PLL_R                  2U

#define LUMEN_SYSCLK_HZ              80000000UL
#define LUMEN_FLASH_LATENCY_WS       4U

/* MCO on PA8 = SYSCLK / 16 = 5 MHz — the scope-verifiable proof of 80 MHz. */
#define LUMEN_MCO_DIV                16U
#define LUMEN_MCO_HZ                 (LUMEN_SYSCLK_HZ / LUMEN_MCO_DIV)

/* ===== Phase 1 visible diagnostic rates ================================= */
/* No VCP until Phase 2, so LD2's *rate* is the whole status report.
 * Half-periods in ms; the resulting blink frequency is 500/half_ms Hz. */
#define LUMEN_BLINK_OK_HALF_MS       500U   /*  1 Hz — clock tree fully good  */
#define LUMEN_BLINK_NO_LSE_HALF_MS   250U   /*  2 Hz — 80 MHz up, LSE absent  */
#define LUMEN_BLINK_PANIC_HALF_MS     50U   /* 10 Hz — clock config failed    */

#endif /* LUMEN_CONFIG_H */
