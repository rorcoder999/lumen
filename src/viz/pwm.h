/**
 * LUMEN — TIM2_CH1 PWM on PA5, with a DMA-fed duty table.
 *
 * The fade costs literally zero CPU: TIM7 raises an update event at the LUT step
 * rate, DMA1 Channel 4 copies one table entry into TIM2->CCR1, and the channel
 * is circular with no transfer-complete interrupt enabled. Nothing in software
 * runs per step — not even an ISR.
 */
#ifndef LUMEN_VIZ_PWM_H
#define LUMEN_VIZ_PWM_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    bool     lut_running;
    bool     dma_enabled;
    uint32_t ccr1;          /**< live duty */
    uint32_t cndtr;         /**< DMA entries remaining in this lap */
    uint32_t carrier_hz;
    uint32_t step_hz;       /**< LUT entries per second */
    uint32_t cycle_ms;
    uint16_t lut_len;
} pwm_state_t;

/** @brief Prepare TIM2/TIM7/DMA and register as a PA5 claimant. Does not start
 *         anything, and does not take the pin. Call after clock_init(). */
void pwm_init(void);

/**
 * @brief Play `lut` (of `len` uint32_t duty values) on a loop.
 * @param cycle_ms Wall time for one full pass through the table.
 * @note Claim PA5 for PWM first, or this configures a peripheral that is not
 *       connected to the pin.
 */
bool pwm_start_lut(const uint32_t *lut, uint16_t len, uint32_t cycle_ms);

/** @brief Hold a fixed duty (0..LUMEN_PWM_TOP), stopping the LUT. Phase 6. */
void pwm_set_duty(uint32_t duty);

/** @brief Stop stepping and the carrier, leaving the output low. */
void pwm_stop(void);

void pwm_get_state(pwm_state_t *out);

/** @brief Register the `pwm` CLI command. Call after cli_init(). */
void pwm_register_cli(void);

#endif /* LUMEN_VIZ_PWM_H */
