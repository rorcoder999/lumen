/**
 * LUMEN — TIM2_CH1 PWM with a DMA-fed duty table.
 *
 * Why a second timer at all: TIM2's own update event fires at the carrier rate
 * (19.53 kHz), which would run a 256-entry table in 13 ms. A breathe needs the
 * table stepped at tens of hertz, so TIM7 provides the slow tick and its update
 * event is the DMA request.
 *
 * Resource note (RM0351 DMA1 request mapping): TIM7_UP is DMA1 Channel 4,
 * request 5 — the channel it shares with DAC_CH2. TIM6_UP / DAC_CH1 sit on
 * DMA1 Channel 3 request 6, which Phase 10 reserves for the DAC waveform
 * generator, hence TIM7 here rather than TIM6.
 *
 * Register-level rather than HAL_TIM here for the same reason as vcp.c: it is
 * short, it is explicit about who owns which bit, and Phase 10 reuses the shape.
 */

#include "viz/pwm.h"

#include "generated/gamma_lut.h"
#include "io/cli.h"
#include "io/vcp.h"
#include "lumen_config.h"
#include "stm32l4xx_hal.h"
#include "viz/pa5.h"

#include <stddef.h>

/* The generator reads its geometry from lumen_config.h; if that link ever
 * breaks, fail the build rather than play a mis-scaled table. */
_Static_assert(LUMEN_LUT_GENERATED_TOP == LUMEN_PWM_TOP,
               "generated LUT scale does not match LUMEN_PWM_TOP");
_Static_assert(LUMEN_LUT_GENERATED_N == LUMEN_LUT_N,
               "generated LUT length does not match LUMEN_LUT_N");

#define PA5_PIN_AF     GPIO_AF1_TIM2
#define LUT_DMA_CHAN   DMA1_Channel4
#define LUT_DMA_REQ    5U               /* TIM7_UP on DMA1 Channel 4 */

/* What to resume after a release/acquire cycle (e.g. the count-out overlay). */
typedef enum { PWM_IDLE = 0, PWM_LUT, PWM_STATIC } pwm_mode_t;

static pwm_mode_t      s_mode;
static const uint32_t *s_lut;
static uint16_t        s_lut_len;
static uint32_t        s_cycle_ms;
static uint32_t        s_static_duty;
static uint32_t        s_step_hz;

/* ---- low-level bring-up ------------------------------------------------- */

static void tim2_carrier_start(void)
{
    __HAL_RCC_TIM2_CLK_ENABLE();

    TIM2->CR1  = 0U;
    TIM2->PSC  = 0U;                       /* full 80 MHz into the counter */
    TIM2->ARR  = LUMEN_PWM_TOP;            /* 12-bit -> 19.53 kHz carrier */
    TIM2->CCR1 = 0U;

    /* Channel 1: PWM mode 1 (OC1M = 110) with preload, so a duty written
     * mid-period takes effect at the next update instead of glitching. */
    TIM2->CCMR1 = TIM_CCMR1_OC1M_2 | TIM_CCMR1_OC1M_1 | TIM_CCMR1_OC1PE;
    TIM2->CCER  = TIM_CCER_CC1E;
    TIM2->CR1  |= TIM_CR1_ARPE;
    TIM2->EGR   = TIM_EGR_UG;              /* load the shadow registers */
    TIM2->CR1  |= TIM_CR1_CEN;
}

static void tim2_carrier_stop(void)
{
    TIM2->CR1  &= ~TIM_CR1_CEN;
    TIM2->CCER &= ~TIM_CCER_CC1E;
    TIM2->CCR1  = 0U;
}

/**
 * Split `ticks` of 80 MHz into PSC and ARR, both of which must fit 16 bits.
 * Returns the achieved step rate in Hz.
 */
static uint32_t tim7_start(uint32_t ticks)
{
    if (ticks < 2U) {
        ticks = 2U;
    }

    uint32_t psc_div = (ticks + 65535U) / 65536U;   /* at least 1 */
    if (psc_div > 65536U) {
        psc_div = 65536U;
    }
    uint32_t arr_div = ticks / psc_div;
    if (arr_div < 1U) {
        arr_div = 1U;
    }
    if (arr_div > 65536U) {
        arr_div = 65536U;
    }

    __HAL_RCC_TIM7_CLK_ENABLE();

    TIM7->CR1 = 0U;
    TIM7->PSC = (uint16_t)(psc_div - 1U);
    TIM7->ARR = (uint16_t)(arr_div - 1U);
    TIM7->EGR = TIM_EGR_UG;
    TIM7->SR  = 0U;
    TIM7->DIER = TIM_DIER_UDE;             /* update event -> DMA request */
    TIM7->CR1 = TIM_CR1_CEN;

    const uint32_t pclk = HAL_RCC_GetPCLK1Freq();
    return pclk / (psc_div * arr_div);
}

static void tim7_stop(void)
{
    TIM7->CR1  &= ~TIM_CR1_CEN;
    TIM7->DIER &= ~TIM_DIER_UDE;
}

static void lut_dma_stop(void)
{
    LUT_DMA_CHAN->CCR &= ~DMA_CCR_EN;
    DMA1->IFCR = DMA_IFCR_CGIF4;
}

static void lut_dma_start(const uint32_t *lut, uint16_t len)
{
    lut_dma_stop();

    DMA1_CSELR->CSELR = (DMA1_CSELR->CSELR & ~DMA_CSELR_C4S) |
                        (LUT_DMA_REQ << DMA_CSELR_C4S_Pos);

    LUT_DMA_CHAN->CPAR  = (uint32_t)&TIM2->CCR1;
    LUT_DMA_CHAN->CMAR  = (uint32_t)lut;
    LUT_DMA_CHAN->CNDTR = len;

    /* Memory -> peripheral, 32-bit both ends (CCR1 is 32-bit on TIM2 and the
     * table is uint32_t), increment the table, wrap forever. No TCIE: with a
     * circular channel there is nothing for software to do, which is what makes
     * the fade free. */
    LUT_DMA_CHAN->CCR = DMA_CCR_DIR | DMA_CCR_MINC | DMA_CCR_CIRC |
                        DMA_CCR_PSIZE_1 | DMA_CCR_MSIZE_1 | DMA_CCR_PL_0;
    LUT_DMA_CHAN->CCR |= DMA_CCR_EN;
}

/* ---- PA5 claimant ------------------------------------------------------- */

static void pwm_acquire(void)
{
    __HAL_RCC_GPIOA_CLK_ENABLE();

    GPIO_InitTypeDef gpio = {
        .Pin       = GPIO_PIN_5,
        .Mode      = GPIO_MODE_AF_PP,
        .Pull      = GPIO_NOPULL,
        .Speed     = GPIO_SPEED_FREQ_HIGH,
        .Alternate = PA5_PIN_AF,
    };
    HAL_GPIO_Init(GPIOA, &gpio);

    tim2_carrier_start();

    /* Resume whatever we were doing before the pin was taken away. */
    switch (s_mode) {
    case PWM_LUT:
        if (s_lut != NULL && s_lut_len != 0U) {
            const uint32_t pclk  = HAL_RCC_GetPCLK1Freq();
            const uint32_t ticks = (uint32_t)(((uint64_t)pclk * s_cycle_ms) /
                                              (1000ULL * s_lut_len));
            lut_dma_start(s_lut, s_lut_len);
            s_step_hz = tim7_start(ticks);
        }
        break;
    case PWM_STATIC:
        TIM2->CCR1 = s_static_duty;
        break;
    default:
        break;
    }
}

static void pwm_release(void)
{
    /* Full de-init of the outgoing peripheral, per the arbiter's contract. */
    lut_dma_stop();
    tim7_stop();
    tim2_carrier_stop();
}

static const pa5_ops_t s_ops = { pwm_acquire, pwm_release };

/* ---- public ------------------------------------------------------------- */

void pwm_init(void)
{
    __HAL_RCC_DMA1_CLK_ENABLE();
    s_mode = PWM_IDLE;
    pa5_register(PA5_OWNER_PWM, &s_ops);
}

bool pwm_start_lut(const uint32_t *lut, uint16_t len, uint32_t cycle_ms)
{
    if (lut == NULL || len == 0U || cycle_ms == 0U) {
        return false;
    }

    s_mode     = PWM_LUT;
    s_lut      = lut;
    s_lut_len  = len;
    s_cycle_ms = cycle_ms;

    if (pa5_owner() != PA5_OWNER_PWM) {
        /* Not ours yet — acquire() will start it when the pin arrives. */
        return true;
    }

    const uint32_t pclk  = HAL_RCC_GetPCLK1Freq();
    const uint32_t ticks = (uint32_t)(((uint64_t)pclk * cycle_ms) /
                                       (1000ULL * len));
    lut_dma_start(lut, len);
    s_step_hz = tim7_start(ticks);
    return true;
}

void pwm_set_duty(uint32_t duty)
{
    if (duty > LUMEN_PWM_TOP) {
        duty = LUMEN_PWM_TOP;
    }

    s_mode        = PWM_STATIC;
    s_static_duty = duty;

    lut_dma_stop();
    tim7_stop();
    s_step_hz = 0U;

    if (pa5_owner() == PA5_OWNER_PWM) {
        TIM2->CCR1 = duty;
    }
}

void pwm_stop(void)
{
    s_mode    = PWM_IDLE;
    s_lut     = NULL;
    s_lut_len = 0U;
    s_step_hz = 0U;

    lut_dma_stop();
    tim7_stop();
    if (pa5_owner() == PA5_OWNER_PWM) {
        TIM2->CCR1 = 0U;
    }
}

void pwm_get_state(pwm_state_t *out)
{
    const uint32_t pclk = HAL_RCC_GetPCLK1Freq();

    out->lut_running = (s_mode == PWM_LUT);
    out->dma_enabled = (LUT_DMA_CHAN->CCR & DMA_CCR_EN) != 0U;
    out->ccr1        = TIM2->CCR1;
    out->cndtr       = LUT_DMA_CHAN->CNDTR;
    out->carrier_hz  = pclk / (LUMEN_PWM_TOP + 1U);
    out->step_hz     = s_step_hz;
    out->cycle_ms    = s_cycle_ms;
    out->lut_len     = s_lut_len;
}

/* ---- CLI ---------------------------------------------------------------- */

static int cmd_pwm(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    pwm_state_t st;
    pwm_get_state(&st);

    vcp_printf("carrier   %lu Hz (top %u, 12-bit)\r\n",
               (unsigned long)st.carrier_hz, (unsigned)LUMEN_PWM_TOP);
    vcp_printf("lut       %s, %u entries, %lu ms/cycle, %lu steps/s\r\n",
               st.lut_running ? "running" : "stopped",
               (unsigned)st.lut_len, (unsigned long)st.cycle_ms,
               (unsigned long)st.step_hz);
    vcp_printf("dma ch4   %s, CNDTR %lu\r\n",
               st.dma_enabled ? "enabled" : "disabled",
               (unsigned long)st.cndtr);
    vcp_printf("CCR1      %lu / %u\r\n",
               (unsigned long)st.ccr1, (unsigned)LUMEN_PWM_TOP);
    vcp_printf("pa5 owner %s\r\n", pa5_owner_name(pa5_owner()));

    /* Sample CNDTR twice: if the DMA request mapping were wrong the channel
     * would sit still, which is otherwise invisible. */
    const uint32_t a = LUT_DMA_CHAN->CNDTR;
    const uint32_t t0 = HAL_GetTick();
    while ((HAL_GetTick() - t0) < 60U) {
        /* deliberate short spin; this is a diagnostic, not a hot path */
    }
    const uint32_t b = LUT_DMA_CHAN->CNDTR;
    vcp_printf("CNDTR moved %s (%lu -> %lu over 60 ms)\r\n",
               (a != b) ? "YES" : "NO", (unsigned long)a, (unsigned long)b);
    return 0;
}

static const cli_cmd_t s_cmds[] = {
    { "pwm", "PWM carrier, LUT and DMA state", cmd_pwm },
};

void pwm_register_cli(void)
{
    (void)cli_register(s_cmds, (uint8_t)(sizeof s_cmds / sizeof s_cmds[0]));
}
