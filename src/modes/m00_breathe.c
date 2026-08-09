/**
 * LUMEN — Mode 0: gamma-corrected breathe.
 *
 * The interesting thing about this mode is how little it does. enter() claims
 * PA5 and points the DMA at the gamma table; tick() is empty. The fade is
 * running entirely in hardware, which is what makes it immune to anything the
 * main loop is doing (try `busy 3000`).
 */

#include "generated/gamma_lut.h"
#include "lumen_config.h"
#include "modes/mode.h"
#include "viz/pa5.h"
#include "viz/pwm.h"

static void enter(void)
{
    (void)pa5_claim(PA5_OWNER_PWM);
    (void)pwm_start_lut(lumen_lut_gamma, (uint16_t)LUMEN_LUT_N,
                        LUMEN_BREATHE_MS);
}

static void tick(uint32_t dt_ms)
{
    (void)dt_ms;   /* nothing to do: TIM7 + DMA own the fade */
}

static void exit_(void)
{
    pwm_stop();
}

const mode_t m00_breathe = {
    "breathe",
    "gamma 2.2 fade, DMA-fed, zero CPU",
    enter,
    tick,
    exit_,
};
