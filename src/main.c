/**
 * LUMEN — Phase 4: PWM breathe on a DMA-fed gamma LUT.
 *
 * main.c is wiring only. Note what is *no longer* here: PA5. From this phase on,
 * src/viz/pa5.c is the sole configurer of that pin, because it is now genuinely
 * contested (LD2 / TIM2_CH1 / DAC1_OUT2).
 *
 * LD2 behaviour by mode:
 *   modes 0,1  PWM owns the pin and fades it from a hardware table.
 *   modes 2-9  still stubs, so the pin is a plain GPIO and the clock-status
 *              heartbeat runs (1 Hz good / 2 Hz no LSE / 10 Hz clock failure).
 * The mode-change count-out works in either case: the arbiter lends the pin to
 * the indicator and then hands it back.
 */

#include "core/button.h"
#include "core/clock.h"
#include "core/faults.h"
#include "core/sched.h"
#include "io/ansi.h"
#include "io/cli.h"
#include "io/vcp.h"
#include "lumen_config.h"
#include "modes/mode.h"
#include "stm32l4xx_hal.h"
#include "viz/pa5.h"
#include "viz/pwm.h"

/* ---- button policy ----------------------------------------------------- */

static void btn_task(uint32_t dt_ms)
{
    (void)dt_ms;

    btn_event_t ev;
    while (button_get_event(&ev)) {
        switch (ev) {
        case BTN_SHORT:
            modes_next();
            break;
        case BTN_LONG:
            (void)modes_switch(0U);
            break;
        case BTN_DOUBLE:
            /* No action assigned yet — surfaced so the gesture is visibly
             * decoded, and reserved for a per-mode action later. */
            cli_notify_begin();
            vcp_puts(ANSI_CHROME "[btn] double" ANSI_RESET "\r\n");
            cli_notify_end();
            break;
        default:
            break;
        }
    }
}

static void cli_task(uint32_t dt_ms)
{
    (void)dt_ms;
    cli_poll();
}

/* ---- clock status ------------------------------------------------------ */

/** Decide the heartbeat rate that reports what the clock tree actually became. */
static uint32_t blink_half_period_ms(void)
{
    if (!clock_init()) {
        return LUMEN_BLINK_PANIC_HALF_MS;
    }

    const clock_info_t *ci = clock_info();

    /* Trust the read-back, not the request. */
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

    /* First, before anything can clear the sticky reset flags. */
    faults_init();

    /* Before clock_init(), so a clock failure still has a way to speak. */
    pa5_init();

    pa5_set_heartbeat(blink_half_period_ms());

    vcp_init();     /* needs the final PCLK1 for the baud divisor */
    cli_init();     /* banner only; the prompt comes last */

    pwm_init();     /* registers the PWM claimant; starts nothing yet */

    sched_register_cli();
    button_register_cli();
    pa5_register_cli();
    pwm_register_cli();
    button_init();

    modes_set_flash_hook(pa5_flash);
    modes_init();

    /* The debounce needs a deterministic 1 ms sample, so it rides the tick
     * rather than the dispatch loop. Everything else is a task. */
    sched_set_tick_isr(button_sample_isr);

    (void)sched_add("cli",  LUMEN_CLI_TASK_MS,  cli_task);
    (void)sched_add("btn",  LUMEN_BTN_TASK_MS,  btn_task);
    (void)sched_add("pa5",  LUMEN_LED_TASK_MS,  pa5_tick);
    (void)sched_add("mode", LUMEN_MODE_TASK_MS, modes_tick);

    vcp_printf(ANSI_ACCENT "[mode %u] %s" ANSI_RESET "\r\n",
               (unsigned)modes_current(), modes_name(modes_current()));
    pa5_flash((uint8_t)(modes_current() + 1U));
    cli_reprompt();

    sched_run();
}
