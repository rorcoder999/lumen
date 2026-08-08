/**
 * LUMEN — B1 (PC13) debounce and gesture decode.
 *
 * PC13 is active LOW with a weak onboard RC filter. EXTI13 is enabled on both
 * edges, but only as a wake source and edge counter — the actual debounce runs
 * off the 1 ms SysTick, because timing a hold and a double-tap needs a clock,
 * not an edge.
 */
#ifndef LUMEN_CORE_BUTTON_H
#define LUMEN_CORE_BUTTON_H

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    BTN_NONE = 0,
    BTN_SHORT,    /**< press and release, no second press within the gap */
    BTN_LONG,     /**< emitted the moment the hold passes LUMEN_BTN_LONG_MS */
    BTN_DOUBLE,   /**< second release within LUMEN_BTN_DOUBLE_GAP_MS */
} btn_event_t;

typedef struct {
    uint32_t edges;      /**< raw EXTI edges seen, bounce included */
    uint32_t shorts;
    uint32_t longs;
    uint32_t doubles;
    uint32_t lost;       /**< events dropped because the queue was full */
} btn_stats_t;

/** @brief Configure PC13 with pull-up and both-edge EXTI. */
void button_init(void);

/** @brief 1 ms sampler. Install via sched_set_tick_isr(). ISR context. */
void button_sample_isr(void);

/** @brief Pop a decoded gesture. @return false if none pending. */
bool button_get_event(btn_event_t *out);

/** @brief Human-readable event name, for logging. */
const char *button_event_name(btn_event_t ev);

void button_get_stats(btn_stats_t *out);

/** @brief Register the `btn` CLI command. Call after cli_init(). */
void button_register_cli(void);

#endif /* LUMEN_CORE_BUTTON_H */
