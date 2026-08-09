/**
 * LUMEN — PA5 ownership arbiter.
 *
 * PA5 is LD2 *and* TIM2_CH1 *and* DAC1_OUT2. Three peripherals want the same
 * ball of silicon, and the classic failure is a mode that forgets to de-init
 * the outgoing one, leaving the LED stuck on, stuck off, or worse driven by two
 * things at once.
 *
 * So: **this is the only module allowed to configure PA5.** Everything else
 * registers a claimant and asks for the pin. Each claimant supplies acquire()
 * (configure the pin and the peripheral, resuming whatever it was doing) and
 * release() (stop the peripheral and leave the pin safe). The arbiter
 * guarantees release-then-acquire ordering on every transition.
 */
#ifndef LUMEN_VIZ_PA5_H
#define LUMEN_VIZ_PA5_H

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    PA5_OWNER_NONE = 0,
    PA5_OWNER_GPIO,       /**< plain push-pull LD2, driven by this module */
    PA5_OWNER_PWM,        /**< TIM2_CH1, viz/pwm.c */
    PA5_OWNER_DAC,        /**< DAC1_OUT2, viz/dac.c (Phase 10 if used) */
    PA5_OWNER__COUNT,
} pa5_owner_t;

typedef struct {
    void (*acquire)(void);   /**< configure pin + peripheral, resume state */
    void (*release)(void);   /**< stop peripheral; pin will be reconfigured */
} pa5_ops_t;

/** @brief Configure the arbiter and take the pin as a plain GPIO output. */
void pa5_init(void);

/** @brief Register a claimant's handlers. Must be called before pa5_claim(). */
void pa5_register(pa5_owner_t owner, const pa5_ops_t *ops);

/**
 * @brief Hand PA5 to `owner`, releasing whoever holds it first.
 * @return false if `owner` is out of range or has no registered handlers.
 */
bool pa5_claim(pa5_owner_t owner);

pa5_owner_t pa5_owner(void);
const char *pa5_owner_name(pa5_owner_t owner);

/** @brief Count of rejected claims — should stay zero. */
uint32_t pa5_reject_count(void);

/* ---- GPIO-owner drive (no effect unless the GPIO claimant holds the pin) -- */

void pa5_gpio_set(bool on);
void pa5_gpio_toggle(void);

/* ---- indicator overlay -------------------------------------------------- */

/**
 * @brief Blink LD2 `flashes` times, then hand the pin back to its previous
 *        owner (which resumes exactly where it left off).
 *
 * This is what lets the mode-change count-out work even when the incoming mode
 * drives PA5 with PWM or the DAC.
 */
void pa5_flash(uint8_t flashes);

/** @brief Heartbeat half-period in ms while the GPIO claimant idles; 0 = off. */
void pa5_set_heartbeat(uint32_t half_period_ms);

/** @brief Scheduler task driving the flash count-out and the heartbeat. */
void pa5_tick(uint32_t dt_ms);

/** @brief Register the `pa5` CLI command. Call after cli_init(). */
void pa5_register_cli(void);

#endif /* LUMEN_VIZ_PA5_H */
