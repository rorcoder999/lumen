/**
 * LUMEN — mode registry.
 *
 * All ten slots from PLAN.md exist so the switching machinery, the LD2 count-out
 * and the CLI are real and testable. Slots not yet built share a stub; each
 * later phase adds its module and swaps its own row for a real `&mNN_name`.
 */

#include "modes/mode.h"

#include "io/ansi.h"
#include "io/cli.h"
#include "io/vcp.h"
#include "lumen_config.h"
#include "viz/pa5.h"

#include <stddef.h>

/* Implemented modes, defined in their own translation units. */
extern const mode_t m00_breathe;
extern const mode_t m01_ramp;

/* Shared implementation for every not-yet-built slot. It still claims PA5 as a
 * plain GPIO, which releases whatever the previous mode was driving and lets the
 * clock-status heartbeat resume — so an unimplemented slot is visibly inert
 * rather than leaving the previous mode's output running. */
static void stub_enter(void) { (void)pa5_claim(PA5_OWNER_GPIO); }
static void stub_tick(uint32_t dt_ms) { (void)dt_ms; }
static void stub_exit(void) { }

#define STUB_DEF(sym, nm, hlp) \
    static const mode_t sym = { (nm), (hlp), stub_enter, stub_tick, stub_exit }

STUB_DEF(s_thermal,   "thermal",   "Phase 6: LD2 brightness tracks die temperature");
STUB_DEF(s_blinkcode, "blinkcode", "Phase 6: temperature as avionics blink code");
STUB_DEF(s_reaction,  "reaction",  "Phase 8: reaction timer game");
STUB_DEF(s_pov,       "pov",       "Phase 8: persistence-of-vision wand");
STUB_DEF(s_lowpower,  "lowpower",  "Phase 9: low-power ladder");
STUB_DEF(s_dash,      "dash",      "Phase 7: live ANSI dashboard");
STUB_DEF(s_spark,     "spark",     "Phase 8: scrolling temperature sparkline");
STUB_DEF(s_scope,     "scope",     "Phase 10: DAC to ADC scope and FFT");

static const mode_t *const s_modes[] = {
    &m00_breathe,   /* 0 */
    &m01_ramp,      /* 1 */
    &s_thermal,     /* 2 */
    &s_blinkcode,   /* 3 */
    &s_reaction,    /* 4 */
    &s_pov,         /* 5 */
    &s_lowpower,    /* 6 */
    &s_dash,        /* 7 */
    &s_spark,       /* 8 */
    &s_scope,       /* 9 */
};

_Static_assert((sizeof s_modes / sizeof s_modes[0]) == LUMEN_MODE_COUNT,
               "LUMEN_MODE_COUNT does not match the mode table");

static uint8_t           s_current;
static mode_flash_hook_t s_flash_hook;

uint8_t modes_current(void) { return s_current; }
uint8_t modes_count(void)   { return (uint8_t)LUMEN_MODE_COUNT; }

const char *modes_name(uint8_t index)
{
    return (index < LUMEN_MODE_COUNT) ? s_modes[index]->name : "?";
}

void modes_set_flash_hook(mode_flash_hook_t hook)
{
    s_flash_hook = hook;
}

void modes_tick(uint32_t dt_ms)
{
    s_modes[s_current]->tick(dt_ms);
}

static void announce(uint8_t index)
{
    /* A switch can arrive from the `mode` command or from a button press at an
     * arbitrary moment; the notify bracket handles both without duplicating the
     * prompt. */
    cli_notify_begin();
    vcp_printf(ANSI_ACCENT ANSI_BOLD "[mode %u] %s" ANSI_RESET
               ANSI_CHROME " - %s" ANSI_RESET "\r\n",
               (unsigned)index, s_modes[index]->name, s_modes[index]->help);
    cli_notify_end();
}

bool modes_switch(uint8_t index)
{
    if (index >= LUMEN_MODE_COUNT) {
        return false;
    }

    s_modes[s_current]->exit();
    s_current = index;
    s_modes[s_current]->enter();

    announce(index);

    /* After enter(), so the count-out overlay records the incoming mode as the
     * owner to hand PA5 back to. */
    if (s_flash_hook != NULL) {
        s_flash_hook((uint8_t)(index + 1U));
    }
    return true;
}

void modes_next(void)
{
    (void)modes_switch((uint8_t)((s_current + 1U) % LUMEN_MODE_COUNT));
}

/* ---- CLI ---------------------------------------------------------------- */

static int cmd_mode(int argc, char **argv)
{
    if (argc < 2) {
        for (uint8_t i = 0U; i < LUMEN_MODE_COUNT; i++) {
            const bool cur = (i == s_current);
            vcp_printf("%s%u %-10s %s%s\r\n",
                       cur ? ANSI_ACCENT "* " : "  ",
                       (unsigned)i, s_modes[i]->name, s_modes[i]->help,
                       cur ? ANSI_RESET : "");
        }
        return 0;
    }

    uint32_t n = 0U;
    for (const char *p = argv[1]; *p != '\0'; p++) {
        if (*p < '0' || *p > '9') {
            vcp_puts("usage: mode [0-9]\r\n");
            return -1;
        }
        n = (n * 10U) + (uint32_t)(*p - '0');
    }

    if (!modes_switch((uint8_t)n)) {
        vcp_printf("no such mode; 0..%u\r\n", (unsigned)(LUMEN_MODE_COUNT - 1U));
        return -1;
    }
    return 0;
}

static const cli_cmd_t s_cmds[] = {
    { "mode", "list modes, or 'mode <n>' to switch", cmd_mode },
};

void modes_init(void)
{
    (void)cli_register(s_cmds, (uint8_t)(sizeof s_cmds / sizeof s_cmds[0]));

    s_current = 0U;
    s_modes[s_current]->enter();
}
