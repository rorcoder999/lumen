/**
 * LUMEN — PA5 ownership arbiter. The only module that configures PA5.
 *
 * The indicator overlay (mode-change count-out, clock-status heartbeat) is a
 * claimant like any other: pa5_flash() remembers who holds the pin, takes it as
 * GPIO for the duration of the count-out, then gives it back. Because handing it
 * back goes through acquire(), a PWM or DAC owner resumes on its own terms
 * rather than needing the arbiter to know anything about timers.
 */

#include "viz/pa5.h"

#include "io/cli.h"
#include "io/vcp.h"
#include "lumen_config.h"
#include "stm32l4xx_hal.h"

#include <stddef.h>

#define PA5_PORT GPIOA
#define PA5_BIT  GPIO_PIN_5

static const pa5_ops_t *s_ops[PA5_OWNER__COUNT];
static pa5_owner_t      s_owner = PA5_OWNER_NONE;
static uint32_t         s_rejects;

/* indicator state */
static uint8_t     s_flash_left;
static bool        s_flash_on;
static uint32_t    s_phase_ms;
static uint32_t    s_hb_half_ms;
static pa5_owner_t s_flash_restore = PA5_OWNER_NONE;

/* ---- the GPIO claimant (implemented here; PA5 config lives only here) ---- */

static void gpio_acquire(void)
{
    __HAL_RCC_GPIOA_CLK_ENABLE();

    GPIO_InitTypeDef gpio = {
        .Pin   = PA5_BIT,
        .Mode  = GPIO_MODE_OUTPUT_PP,
        .Pull  = GPIO_NOPULL,
        .Speed = GPIO_SPEED_FREQ_LOW,
    };
    HAL_GPIO_Init(PA5_PORT, &gpio);
    HAL_GPIO_WritePin(PA5_PORT, PA5_BIT, GPIO_PIN_RESET);
}

static void gpio_release(void)
{
    /* Park low so the LED cannot be left glowing during a handover. */
    HAL_GPIO_WritePin(PA5_PORT, PA5_BIT, GPIO_PIN_RESET);
}

static const pa5_ops_t s_gpio_ops = { gpio_acquire, gpio_release };

/* ---- arbitration -------------------------------------------------------- */

void pa5_register(pa5_owner_t owner, const pa5_ops_t *ops)
{
    if (owner > PA5_OWNER_NONE && owner < PA5_OWNER__COUNT) {
        s_ops[owner] = ops;
    }
}

bool pa5_claim(pa5_owner_t owner)
{
    if (owner <= PA5_OWNER_NONE || owner >= PA5_OWNER__COUNT ||
        s_ops[owner] == NULL) {
        s_rejects++;
        return false;
    }

    if (owner == s_owner) {
        return true;
    }

    /* Release first, always. This ordering is the entire point of the module. */
    if (s_owner != PA5_OWNER_NONE && s_ops[s_owner] != NULL &&
        s_ops[s_owner]->release != NULL) {
        s_ops[s_owner]->release();
    }

    s_owner = owner;
    if (s_ops[owner]->acquire != NULL) {
        s_ops[owner]->acquire();
    }
    return true;
}

pa5_owner_t pa5_owner(void) { return s_owner; }

uint32_t pa5_reject_count(void) { return s_rejects; }

const char *pa5_owner_name(pa5_owner_t owner)
{
    switch (owner) {
    case PA5_OWNER_GPIO: return "GPIO";
    case PA5_OWNER_PWM:  return "PWM";
    case PA5_OWNER_DAC:  return "DAC";
    case PA5_OWNER_NONE: return "none";
    default:             return "?";
    }
}

void pa5_gpio_set(bool on)
{
    if (s_owner == PA5_OWNER_GPIO) {
        HAL_GPIO_WritePin(PA5_PORT, PA5_BIT, on ? GPIO_PIN_SET : GPIO_PIN_RESET);
    }
}

void pa5_gpio_toggle(void)
{
    if (s_owner == PA5_OWNER_GPIO) {
        HAL_GPIO_TogglePin(PA5_PORT, PA5_BIT);
    }
}

/* ---- indicator overlay -------------------------------------------------- */

void pa5_set_heartbeat(uint32_t half_period_ms)
{
    s_hb_half_ms = half_period_ms;
}

void pa5_flash(uint8_t flashes)
{
    if (flashes == 0U) {
        return;
    }

    /* Only remember the owner on the first flash of a burst, so back-to-back
     * mode changes cannot lose the real owner behind GPIO. */
    if (s_flash_left == 0U) {
        s_flash_restore = s_owner;
    }

    s_flash_left = flashes;
    s_flash_on   = false;
    s_phase_ms   = 0U;

    (void)pa5_claim(PA5_OWNER_GPIO);
    pa5_gpio_set(false);
}

void pa5_tick(uint32_t dt_ms)
{
    s_phase_ms += dt_ms;

    if (s_flash_left != 0U) {
        const uint32_t dur = s_flash_on ? LUMEN_LED_FLASH_ON_MS
                                        : LUMEN_LED_FLASH_OFF_MS;
        if (s_phase_ms < dur) {
            return;
        }
        s_phase_ms = 0U;

        if (s_flash_on) {
            s_flash_on = false;
            pa5_gpio_set(false);
            s_flash_left--;                     /* one on/off pair = one flash */

            if (s_flash_left == 0U &&
                s_flash_restore != PA5_OWNER_NONE &&
                s_flash_restore != PA5_OWNER_GPIO) {
                (void)pa5_claim(s_flash_restore);
                s_flash_restore = PA5_OWNER_NONE;
            }
        } else {
            s_flash_on = true;
            pa5_gpio_set(true);
        }
        return;
    }

    /* Heartbeat only runs when nothing more interesting owns the pin. */
    if (s_owner == PA5_OWNER_GPIO && s_hb_half_ms != 0U &&
        s_phase_ms >= s_hb_half_ms) {
        s_phase_ms = 0U;
        pa5_gpio_toggle();
    }
}

void pa5_init(void)
{
    pa5_register(PA5_OWNER_GPIO, &s_gpio_ops);
    (void)pa5_claim(PA5_OWNER_GPIO);
}

/* ---- CLI ---------------------------------------------------------------- */

static int cmd_pa5(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    vcp_printf("pa5 owner    %s\r\n", pa5_owner_name(s_owner));
    vcp_printf("registered   GPIO=%c PWM=%c DAC=%c\r\n",
               s_ops[PA5_OWNER_GPIO] ? 'y' : 'n',
               s_ops[PA5_OWNER_PWM]  ? 'y' : 'n',
               s_ops[PA5_OWNER_DAC]  ? 'y' : 'n');
    vcp_printf("rejects      %lu\r\n", (unsigned long)s_rejects);
    vcp_printf("heartbeat    %lu ms half-period\r\n",
               (unsigned long)s_hb_half_ms);
    return 0;
}

static const cli_cmd_t s_cmds[] = {
    { "pa5", "PA5 arbiter: current owner and rejects", cmd_pa5 },
};

void pa5_register_cli(void)
{
    (void)cli_register(s_cmds, (uint8_t)(sizeof s_cmds / sizeof s_cmds[0]));
}
