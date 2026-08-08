/**
 * LUMEN — Phase 1: clock tree at 80 MHz, proven on a pin and in the blink rate.
 *
 * There is still no VCP (Phase 2), so LD2's *rate* carries the status:
 *
 *    1 Hz  — 80 MHz off MSI+PLL, LSE running, MSI PLL-mode engaged. All good.
 *    2 Hz  — 80 MHz is up but LSE never started, so no MSI autotrim. The core
 *            is fine; the RTC in Phase 9 would have to fall back to LSI.
 *   10 Hz  — clock configuration failed outright. Still on MSI; do not trust
 *            anything timing-related.
 *
 * A ~0.7 Hz lopsided blink means this build did not take and Phase 0 is still
 * in flash.
 */

#include "core/clock.h"
#include "lumen_config.h"
#include "stm32l4xx_hal.h"

/* LD2 = PA5, active high. Phase 4 introduces src/viz/pa5.c as the sole owner of
 * this pin (it is also TIM2_CH1 and DAC1_OUT2); this direct GPIO use must move
 * there at that point. Until then there is exactly one claimant. */
#define LD2_PORT GPIOA
#define LD2_PIN  GPIO_PIN_5

/**
 * The only time base in the firmware. HAL's timeout loops (including the 5 s
 * LSE wait inside clock_init()) block forever without this, and the startup
 * file's weak default would silently trap.
 * Phase 3 moves tick ownership into core/sched.c.
 */
void SysTick_Handler(void)
{
    HAL_IncTick();
}

static void ld2_init(void)
{
    __HAL_RCC_GPIOA_CLK_ENABLE();

    GPIO_InitTypeDef gpio = {
        .Pin   = LD2_PIN,
        .Mode  = GPIO_MODE_OUTPUT_PP,
        .Pull  = GPIO_NOPULL,
        .Speed = GPIO_SPEED_FREQ_LOW,
    };
    HAL_GPIO_Init(LD2_PORT, &gpio);
}

/** Decide the blink rate that reports what the clock tree actually became. */
static uint32_t blink_half_period_ms(void)
{
    if (!clock_init()) {
        return LUMEN_BLINK_PANIC_HALF_MS;
    }

    const clock_info_t *ci = clock_info();

    /* Trust the read-back, not the request. SystemCoreClock is what SysTick
     * was actually re-based on, so check it too — that is the Phase 1 gate. */
    if (!ci->pll_on_sysclk ||
        ci->sysclk_hz != LUMEN_SYSCLK_HZ ||
        SystemCoreClock != LUMEN_SYSCLK_HZ ||
        ci->flash_latency_ws != LUMEN_FLASH_LATENCY_WS) {
        return LUMEN_BLINK_PANIC_HALF_MS;
    }

    if (!ci->lse_ready || !ci->msi_pll_mode) {
        return LUMEN_BLINK_NO_LSE_HALF_MS;
    }

    return LUMEN_BLINK_OK_HALF_MS;
}

int main(void)
{
    HAL_Init();

    /* Before clock_init(), so a failure still has a way to speak. */
    ld2_init();

    const uint32_t half_ms = blink_half_period_ms();

    uint32_t next = HAL_GetTick() + half_ms;

    for (;;) {
        /* Signed difference so the comparison survives the 32-bit tick wrap. */
        if ((int32_t)(HAL_GetTick() - next) >= 0) {
            HAL_GPIO_TogglePin(LD2_PORT, LD2_PIN);
            next += half_ms;   /* advance the schedule, never drifts */
        }
    }
}
