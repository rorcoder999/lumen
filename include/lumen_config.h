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

/* ===== VCP / CLI (Phase 2) ============================================== */

#define LUMEN_VERSION                "0.2.0"   /* Phase 11 adds the git hash */

#define LUMEN_VCP_BAUD               115200UL

/* Ring sizes must be powers of two — the indices wrap by masking.
 * TX is sized to swallow a whole burst of dashboard/flood output without the
 * producer having to stall; RX only ever holds a typed line. */
#define LUMEN_VCP_TX_RING_BYTES      4096U
#define LUMEN_VCP_RX_RING_BYTES      256U

/* vcp_printf() formats into this on the caller's stack before queueing. */
#define LUMEN_VCP_PRINTF_BUF         192U

/* Largest run handed to the DMA in one go.
 *
 * This is not an efficiency knob, it is a latency bound. The ring tail only
 * advances when a transfer *completes*, so a producer waiting on a full ring is
 * blocked for the whole duration of the transfer in flight. An uncapped run can
 * be the entire ring: 4095 bytes at 115200 8N1 is 356 ms, which overruns
 * LUMEN_VCP_WRITE_TIMEOUT_MS and makes vcp_write_all() drop perfectly good
 * bytes. Capping at 256 bounds that stall to ~22 ms at the cost of one extra
 * interrupt per 256 bytes (~45/s at this baud). */
#define LUMEN_VCP_TX_CHUNK_MAX       256U

/* How long vcp_write_all() will retry a full ring before giving up and
 * counting the remainder as dropped. Guards against a wedged UART. */
#define LUMEN_VCP_WRITE_TIMEOUT_MS   200U

#define LUMEN_CLI_LINE_MAX           96U
#define LUMEN_CLI_MAX_ARGS           8U
#define LUMEN_CLI_MAX_CMD_GROUPS     8U    /* modules that register commands */
#define LUMEN_CLI_PROMPT             "lumen> "

/* `flood` gate: default line count, per PLAN.md Phase 2. */
#define LUMEN_FLOOD_DEFAULT_LINES    200U
#define LUMEN_FLOOD_MAX_LINES        5000U

/* ===== Scheduler (Phase 3) ============================================== */

#define LUMEN_TICK_HZ                1000U   /* SysTick; 1 ms is assumed widely */
#define LUMEN_SCHED_MAX_TASKS        12U

/* Task periods. The CLI is polled fastest so typing feels immediate; nothing
 * here is latency-critical enough to belong in an ISR. */
#define LUMEN_CLI_TASK_MS            2U
#define LUMEN_BTN_TASK_MS            5U
#define LUMEN_LED_TASK_MS            10U
#define LUMEN_MODE_TASK_MS           10U

/* ===== Button B1 / PC13 (Phase 3) ======================================= */

/* B1 is active LOW with a weak onboard RC filter; the pin still needs a
 * software debounce because the RC is nowhere near 20 ms. */
#define LUMEN_BTN_DEBOUNCE_MS        20U
#define LUMEN_BTN_LONG_MS            800U   /* hold this long -> BTN_LONG */
#define LUMEN_BTN_DOUBLE_GAP_MS      300U   /* second press within -> DOUBLE */
#define LUMEN_BTN_EVENT_QUEUE        8U     /* power of two */

/* ===== LD2 indicator (Phase 3) ========================================== */

/* Mode-change count-out: n+1 flashes, then the clock-status heartbeat resumes. */
#define LUMEN_LED_FLASH_ON_MS        80U
#define LUMEN_LED_FLASH_OFF_MS       120U

/* ===== Modes (Phase 3) ================================================== */

#define LUMEN_MODE_COUNT             10U    /* slots 0..9 per PLAN.md */

/* ===== PWM / gamma LUT (Phase 4) ======================================== */

/* TIM2_CH1 on PA5. PSC=0, ARR=TOP gives true 12-bit resolution and a carrier
 * of 80 MHz / 4096 = 19.53 kHz — above flicker fusion and above audible. */
#define LUMEN_PWM_TOP                4095U

/* LUT geometry. tools/gen_gamma_lut.py *parses these three values out of this
 * file*, so this stays the single source of truth. Change them here only. */
#define LUMEN_LUT_N                  256U
#define LUMEN_GAMMA_X100             220U   /* gamma 2.20, as an integer */

/* One full breathe cycle (dark -> bright -> dark) across all LUT entries. */
#define LUMEN_BREATHE_MS             4000U

#endif /* LUMEN_CONFIG_H */
