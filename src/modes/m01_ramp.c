/**
 * LUMEN — Mode 1: linear duty ramp, for comparison with mode 0.
 *
 * Identical in every respect to mode 0 except the table: same 256 entries, same
 * cycle time, same traversal curve. Only the transfer function differs — duty
 * follows the curve directly instead of raised to gamma.
 *
 * Switch 0 -> 1 and watch: the linear ramp rushes to half brightness in the
 * first quarter of the cycle and then appears to hang near the top, because the
 * eye's response is roughly logarithmic. Mode 0 spends its time where the eye
 * can actually see change. That is the entire lesson, and it needs no
 * instrumentation to observe.
 */

#include "generated/gamma_lut.h"
#include "lumen_config.h"
#include "modes/mode.h"
#include "viz/pa5.h"
#include "viz/pwm.h"

static void enter(void)
{
    (void)pa5_claim(PA5_OWNER_PWM);
    (void)pwm_start_lut(lumen_lut_linear, (uint16_t)LUMEN_LUT_N,
                        LUMEN_BREATHE_MS);
}

static void tick(uint32_t dt_ms)
{
    (void)dt_ms;
}

static void exit_(void)
{
    pwm_stop();
}

const mode_t m01_ramp = {
    "ramp",
    "linear duty, same LUT traversal - bunches at the top",
    enter,
    tick,
    exit_,
};
