/**
 * LUMEN — mode registry.
 *
 * All ten slots from PLAN.md exist from Phase 3 so the switching machinery,
 * the LD2 count-out and the CLI are real and testable now. Every slot is
 * currently a no-op placeholder; each later phase replaces its own entries with
 * a real mode module and drops the STUB() macro for those rows.
 */

#include "modes/mode.h"

#include "io/ansi.h"
#include "io/cli.h"
#include "io/vcp.h"
#include "lumen_config.h"

#include <stddef.h>

/* Shared do-nothing implementation for every not-yet-built slot. */
static void stub_enter(void) { }
static void stub_tick(uint32_t dt_ms) { (void)dt_ms; }
static void stub_exit(void) { }

#define STUB(nm, hlp) { (nm), (hlp), stub_enter, stub_tick, stub_exit }

static const mode_t s_modes[] = {
    STUB("breathe",   "Phase 4: PWM gamma breathe"),
    STUB("ramp",      "Phase 4: linear ramp, for gamma comparison"),
    STUB("thermal",   "Phase 6: LD2 brightness tracks die temperature"),
    STUB("blinkcode", "Phase 6: temperature as avionics-style blink code"),
    STUB("reaction",  "Phase 8: reaction timer game"),
    STUB("pov",       "Phase 8: persistence-of-vision wand"),
    STUB("lowpower",  "Phase 9: low-power ladder"),
    STUB("dash",      "Phase 7: live ANSI dashboard"),
    STUB("spark",     "Phase 8: scrolling temperature sparkline"),
    STUB("scope",     "Phase 10: DAC to ADC scope and FFT"),
};

_Static_assert((sizeof s_modes / sizeof s_modes[0]) == LUMEN_MODE_COUNT,
               "LUMEN_MODE_COUNT does not match the mode table");

static uint8_t           s_current;
static mode_flash_hook_t s_flash_hook;

uint8_t modes_current(void) { return s_current; }
uint8_t modes_count(void)   { return (uint8_t)LUMEN_MODE_COUNT; }

const char *modes_name(uint8_t index)
{
    return (index < LUMEN_MODE_COUNT) ? s_modes[index].name : "?";
}

void modes_set_flash_hook(mode_flash_hook_t hook)
{
    s_flash_hook = hook;
}

void modes_tick(uint32_t dt_ms)
{
    s_modes[s_current].tick(dt_ms);
}

static void announce(uint8_t index)
{
    /* A switch can arrive from the `mode` command or from a button press at an
     * arbitrary moment; the notify bracket handles both without duplicating the
     * prompt. */
    cli_notify_begin();
    vcp_printf(ANSI_ACCENT ANSI_BOLD "[mode %u] %s" ANSI_RESET
               ANSI_CHROME " - %s" ANSI_RESET "\r\n",
               (unsigned)index, s_modes[index].name, s_modes[index].help);
    cli_notify_end();
}

bool modes_switch(uint8_t index)
{
    if (index >= LUMEN_MODE_COUNT) {
        return false;
    }

    s_modes[s_current].exit();
    s_current = index;
    s_modes[s_current].enter();

    announce(index);

    if (s_flash_hook != NULL) {
        s_flash_hook((uint8_t)(index + 1U));   /* count out n+1 flashes */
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
                       (unsigned)i, s_modes[i].name, s_modes[i].help,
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
    s_modes[s_current].enter();
}
