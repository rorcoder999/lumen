/**
 * LUMEN — cooperative tick scheduler.
 *
 * Tick ownership lives here from Phase 3 onward: this module defines
 * SysTick_Handler, which must keep calling HAL_IncTick() because the HAL's own
 * timeout loops (the LSE wait in clock_init(), for one) spin on HAL_GetTick().
 */

#include "core/sched.h"

#include "io/cli.h"
#include "io/vcp.h"
#include "lumen_config.h"
#include "stm32l4xx_hal.h"

#include <stddef.h>

typedef struct {
    const char *name;
    sched_fn    fn;
    uint32_t    period_ms;
    uint32_t    next_due;
    uint32_t    last_run;
    uint32_t    runs;
    uint32_t    max_late_ms;
} task_t;

static task_t  s_tasks[LUMEN_SCHED_MAX_TASKS];
static uint8_t s_count;

static void (*volatile s_tick_isr)(void);

static uint32_t s_loops;
static uint32_t s_idles;

void SysTick_Handler(void)
{
    HAL_IncTick();

    void (*fn)(void) = s_tick_isr;
    if (fn != NULL) {
        fn();
    }
}

void sched_set_tick_isr(void (*fn)(void))
{
    s_tick_isr = fn;
}

bool sched_add(const char *name, uint32_t period_ms, sched_fn fn)
{
    if (s_count >= LUMEN_SCHED_MAX_TASKS || period_ms == 0U || fn == NULL) {
        return false;
    }

    const uint32_t now = HAL_GetTick();
    task_t *t = &s_tasks[s_count++];

    t->name        = name;
    t->fn          = fn;
    t->period_ms   = period_ms;
    t->last_run    = now;
    t->next_due    = now + period_ms;
    t->runs        = 0U;
    t->max_late_ms = 0U;
    return true;
}

void sched_run(void)
{
    for (;;) {
        const uint32_t now = HAL_GetTick();
        bool           ran = false;

        for (uint8_t i = 0U; i < s_count; i++) {
            task_t *t = &s_tasks[i];

            if ((int32_t)(now - t->next_due) < 0) {
                continue;
            }

            const uint32_t late = now - t->next_due;
            if (late > t->max_late_ms) {
                t->max_late_ms = late;
            }

            const uint32_t dt = now - t->last_run;
            t->last_run = now;
            t->next_due += t->period_ms;

            /* If we fell more than a whole period behind, resync instead of
             * bursting to catch up — a catch-up burst would only make the
             * overload worse and would lie about dt. */
            if ((int32_t)(now - t->next_due) >= 0) {
                t->next_due = now + t->period_ms;
            }

            t->runs++;
            t->fn(dt);
            ran = true;
        }

        s_loops++;
        if (!ran) {
            s_idles++;
            __WFI();   /* SysTick alone guarantees a wake within 1 ms */
        }
    }
}

uint8_t sched_task_count(void)
{
    return s_count;
}

bool sched_task_info(uint8_t index, sched_task_info_t *out)
{
    if (index >= s_count) {
        return false;
    }
    out->name        = s_tasks[index].name;
    out->period_ms   = s_tasks[index].period_ms;
    out->runs        = s_tasks[index].runs;
    out->max_late_ms = s_tasks[index].max_late_ms;
    return true;
}

void sched_get_loop_stats(uint32_t *loops, uint32_t *idles)
{
    *loops = s_loops;
    *idles = s_idles;
}

/* ---- CLI ---------------------------------------------------------------- */

static int cmd_tasks(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    vcp_printf("%-10s %8s %10s %9s\r\n", "task", "period", "runs", "max late");
    for (uint8_t i = 0U; i < s_count; i++) {
        vcp_printf("%-10s %6lu ms %10lu %6lu ms\r\n",
                   s_tasks[i].name,
                   (unsigned long)s_tasks[i].period_ms,
                   (unsigned long)s_tasks[i].runs,
                   (unsigned long)s_tasks[i].max_late_ms);
    }

    uint32_t loops, idles;
    sched_get_loop_stats(&loops, &idles);
    vcp_printf("loops %lu, idle (WFI) %lu (%lu%%)\r\n",
               (unsigned long)loops, (unsigned long)idles,
               (unsigned long)(loops ? (idles * 100UL / loops) : 0UL));
    return 0;
}

/**
 * Deliberately hog the dispatch loop. This is the Phase 4 gate instrument: run
 * `busy 3000` and the CLI freezes for three seconds while a DMA-fed PWM fade
 * carries on without a flicker, because no software is involved in it.
 */
static int cmd_busy(int argc, char **argv)
{
    uint32_t ms = 1000U;

    if (argc >= 2) {
        uint32_t v = 0U;
        for (const char *p = argv[1]; *p != '\0'; p++) {
            if (*p < '0' || *p > '9') {
                vcp_puts("usage: busy [ms]\r\n");
                return -1;
            }
            v = (v * 10U) + (uint32_t)(*p - '0');
        }
        ms = v;
    }
    if (ms > 10000U) {
        ms = 10000U;
    }

    vcp_printf("blocking the scheduler for %lu ms - watch LD2\r\n",
               (unsigned long)ms);

    /* Let that line reach the wire before we stop servicing anything. */
    const uint32_t flush = HAL_GetTick();
    while ((HAL_GetTick() - flush) < 20U) {
    }

    const uint32_t t0 = HAL_GetTick();
    while ((HAL_GetTick() - t0) < ms) {
        /* burn it */
    }

    vcp_printf("blocked %lu ms; check 'tasks' for the jitter it caused\r\n",
               (unsigned long)(HAL_GetTick() - t0));
    return 0;
}

static const cli_cmd_t s_cmds[] = {
    { "tasks", "scheduler task table and jitter",        cmd_tasks },
    { "busy",  "busy [ms] - stall the loop on purpose",  cmd_busy  },
};

void sched_register_cli(void)
{
    (void)cli_register(s_cmds, (uint8_t)(sizeof s_cmds / sizeof s_cmds[0]));
}
