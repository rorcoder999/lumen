/**
 * LUMEN — cooperative tick scheduler.
 *
 * One 1 ms SysTick, one task table, one dispatch loop, `WFI` when nothing is
 * due. Tasks run to completion in main context and must never block: that is
 * the whole reason HAL_Delay() is banned outside init.
 */
#ifndef LUMEN_CORE_SCHED_H
#define LUMEN_CORE_SCHED_H

#include <stdbool.h>
#include <stdint.h>

/** @param dt_ms Milliseconds actually elapsed since this task last ran. */
typedef void (*sched_fn)(uint32_t dt_ms);

typedef struct {
    const char *name;
    uint32_t    period_ms;
    uint32_t    runs;
    uint32_t    max_late_ms;   /**< worst dispatch lateness seen */
} sched_task_info_t;

/** @brief Register a periodic task. @return false if the table is full. */
bool sched_add(const char *name, uint32_t period_ms, sched_fn fn);

/**
 * @brief Install a callback invoked from the SysTick ISR every 1 ms.
 *
 * For the few things that genuinely need deterministic 1 ms sampling rather
 * than main-loop dispatch — currently only the button debounce. ISR rules
 * apply: no blocking, no printing.
 */
void sched_set_tick_isr(void (*fn)(void));

/** @brief Dispatch loop. Never returns. */
void sched_run(void) __attribute__((noreturn));

/** @brief Register the `tasks` CLI command. Call after cli_init(). */
void sched_register_cli(void);

uint8_t sched_task_count(void);
bool    sched_task_info(uint8_t index, sched_task_info_t *out);

/** @brief Main-loop iterations, and how many of those idled in WFI. */
void sched_get_loop_stats(uint32_t *loops, uint32_t *idles);

#endif /* LUMEN_CORE_SCHED_H */
