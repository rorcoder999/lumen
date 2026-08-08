/**
 * LUMEN — Phase 3: scheduler, button gestures, mode registry.
 *
 * main.c is now only wiring: bring up the hardware, register tasks, hand the
 * core to sched_run(). Every behaviour lives in its own module.
 *
 * LD2 carries two jobs until Phase 4 introduces the PA5 arbiter:
 *   - a heartbeat whose *rate* reports the clock tree (1 Hz good / 2 Hz no LSE
 *     / 10 Hz clock failure), and
 *   - a mode-change count-out of n+1 flashes.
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

/* LD2 = PA5, active high. Phase 4 introduces src/viz/pa5.c as the sole owner of
 * this pin (it is also TIM2_CH1 and DAC1_OUT2); everything in this file that
 * touches PA5 must move there at that point. */
#define LD2_PORT GPIOA
#define LD2_PIN  GPIO_PIN_5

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

static void ld2_set(bool on)
{
    HAL_GPIO_WritePin(LD2_PORT, LD2_PIN, on ? GPIO_PIN_SET : GPIO_PIN_RESET);
}

/* ---- LD2 indicator task ------------------------------------------------- */

static uint32_t s_hb_half_ms;    /* heartbeat half-period; set once at boot */
static uint32_t s_phase_ms;
static uint8_t  s_flash_left;
static bool     s_flash_on;

/** Mode-change hook: count out `flashes` blinks, then resume the heartbeat. */
static void led_request_flashes(uint8_t flashes)
{
    s_flash_left = flashes;
    s_flash_on   = false;
    s_phase_ms   = 0U;
    ld2_set(false);
}

static void led_task(uint32_t dt_ms)
{
    s_phase_ms += dt_ms;

    if (s_flash_left != 0U) {
        const uint32_t dur = s_flash_on ? LUMEN_LED_FLASH_ON_MS
                                        : LUMEN_LED_FLASH_OFF_MS;
        if (s_phase_ms >= dur) {
            s_phase_ms = 0U;
            if (s_flash_on) {
                s_flash_on = false;
                ld2_set(false);
                s_flash_left--;      /* one full on/off pair = one flash */
            } else {
                s_flash_on = true;
                ld2_set(true);
            }
        }
        return;
    }

    if (s_phase_ms >= s_hb_half_ms) {
        s_phase_ms = 0U;
        HAL_GPIO_TogglePin(LD2_PORT, LD2_PIN);
    }
}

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

/* ---- CLI polling task -------------------------------------------------- */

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
    ld2_init();

    s_hb_half_ms = blink_half_period_ms();

    vcp_init();     /* needs the final PCLK1 for the baud divisor */
    cli_init();     /* banner only; the prompt comes last */

    sched_register_cli();
    button_register_cli();
    button_init();

    modes_set_flash_hook(led_request_flashes);
    modes_init();

    /* The debounce needs a deterministic 1 ms sample, so it rides the tick
     * rather than the dispatch loop. Everything else is a task. */
    sched_set_tick_isr(button_sample_isr);

    (void)sched_add("cli",  LUMEN_CLI_TASK_MS,  cli_task);
    (void)sched_add("btn",  LUMEN_BTN_TASK_MS,  btn_task);
    (void)sched_add("led",  LUMEN_LED_TASK_MS,  led_task);
    (void)sched_add("mode", LUMEN_MODE_TASK_MS, modes_tick);

    vcp_printf(ANSI_ACCENT "[mode %u] %s" ANSI_RESET "\r\n",
               (unsigned)modes_current(), modes_name(modes_current()));
    led_request_flashes((uint8_t)(modes_current() + 1U));
    cli_reprompt();

    sched_run();
}
