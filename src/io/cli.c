/**
 * LUMEN — line editor and command table.
 *
 * Everything here runs in main context: the RX ISR only enqueues bytes, so all
 * parsing, echoing and command output happens under cli_poll(). That is what
 * keeps the "no output from an ISR" rule easy to honour.
 */

#include "io/cli.h"

#include "core/clock.h"
#include "core/faults.h"
#include "io/vcp.h"
#include "lumen_config.h"
#include "stm32l4xx_hal.h"

#include <stddef.h>

#define CRLF "\r\n"

/* ---- command registry --------------------------------------------------- */

typedef struct {
    const cli_cmd_t *cmds;
    uint8_t          count;
} cmd_group_t;

static cmd_group_t s_groups[LUMEN_CLI_MAX_CMD_GROUPS];
static uint8_t     s_group_count;

bool cli_register(const cli_cmd_t *cmds, uint8_t count)
{
    if (s_group_count >= LUMEN_CLI_MAX_CMD_GROUPS) {
        return false;
    }
    s_groups[s_group_count].cmds  = cmds;
    s_groups[s_group_count].count = count;
    s_group_count++;
    return true;
}

static bool str_eq(const char *a, const char *b)
{
    while (*a != '\0' && *a == *b) {
        a++;
        b++;
    }
    return *a == *b;
}

static const cli_cmd_t *lookup(const char *name)
{
    for (uint8_t g = 0U; g < s_group_count; g++) {
        for (uint8_t i = 0U; i < s_groups[g].count; i++) {
            if (str_eq(name, s_groups[g].cmds[i].name)) {
                return &s_groups[g].cmds[i];
            }
        }
    }
    return NULL;
}

/** Minimal unsigned parse; avoids dragging in strtoul. */
static bool parse_u32(const char *s, uint32_t *out)
{
    uint32_t v = 0U;
    if (*s == '\0') {
        return false;
    }
    for (; *s != '\0'; s++) {
        if (*s < '0' || *s > '9') {
            return false;
        }
        v = (v * 10U) + (uint32_t)(*s - '0');
    }
    *out = v;
    return true;
}

/* ---- built-in commands -------------------------------------------------- */

static int cmd_help(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    vcp_puts("commands:" CRLF);
    for (uint8_t g = 0U; g < s_group_count; g++) {
        for (uint8_t i = 0U; i < s_groups[g].count; i++) {
            vcp_printf("  %-12s %s" CRLF,
                       s_groups[g].cmds[i].name,
                       s_groups[g].cmds[i].help);
        }
    }
    return 0;
}

static int cmd_ver(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    vcp_printf("LUMEN %s  built %s %s" CRLF, LUMEN_VERSION, __DATE__, __TIME__);
    vcp_printf("target STM32L476RGT6 on NUCLEO-L476RG (MB1136)" CRLF);
    return 0;
}

static int cmd_uid(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    const volatile uint32_t *uid = (const volatile uint32_t *)UID_BASE;
    const uint32_t w0 = uid[0], w1 = uid[1], w2 = uid[2];

    vcp_printf("uid  %08lX%08lX%08lX" CRLF,
               (unsigned long)w2, (unsigned long)w1, (unsigned long)w0);
    /* RM0351 layout: w0 = X/Y wafer coords, w1 = lot[3:0] + wafer number,
     * w2 = lot[6:4]. Printed raw as well so it can be cross-checked. */
    vcp_printf("     w0=%08lX w1=%08lX w2=%08lX  wafer=%lu" CRLF,
               (unsigned long)w0, (unsigned long)w1, (unsigned long)w2,
               (unsigned long)(w1 & 0xFFU));
    return 0;
}

static int cmd_clocks(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    const clock_info_t *ci = clock_info();

    vcp_printf("sysclk   %lu Hz (%s)" CRLF,
               (unsigned long)ci->sysclk_hz,
               ci->pll_on_sysclk ? "PLL" : "not PLL");
    vcp_printf("hclk     %lu Hz" CRLF, (unsigned long)ci->hclk_hz);
    vcp_printf("pclk1    %lu Hz" CRLF, (unsigned long)ci->pclk1_hz);
    vcp_printf("pclk2    %lu Hz" CRLF, (unsigned long)ci->pclk2_hz);
    vcp_printf("mco  PA8 %lu Hz (sysclk/%u)" CRLF,
               (unsigned long)ci->mco_hz, (unsigned)LUMEN_MCO_DIV);
    vcp_printf("flash    %lu wait states" CRLF,
               (unsigned long)ci->flash_latency_ws);
    vcp_printf("lse      %s" CRLF, ci->lse_ready ? "ready" : "ABSENT");
    vcp_printf("msi trim %s" CRLF,
               ci->msi_pll_mode ? "PLL-mode (LSE-locked)" : "free-running");
    vcp_printf("SystemCoreClock %lu" CRLF, (unsigned long)SystemCoreClock);
    return 0;
}

static int cmd_resetcause(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    const reset_cause_t *rc = faults_reset_cause();
    char                 tokens[64];

    faults_format_reset(tokens, sizeof tokens);
    vcp_printf("reset    %s" CRLF, tokens);
    vcp_printf("RCC_CSR  0x%08lX" CRLF, (unsigned long)rc->rcc_csr);
    vcp_printf("PWR_SR1  0x%08lX" CRLF, (unsigned long)rc->pwr_sr1);
    vcp_puts("note: L4 has no PORRSTF - a power-on reset reports as BOR" CRLF);
    return 0;
}

/** Give DMA a chance to push the last bytes out before the core disappears. */
static void drain_tx(uint32_t timeout_ms)
{
    const uint32_t deadline = HAL_GetTick() + timeout_ms;
    while (!vcp_tx_idle() && (int32_t)(HAL_GetTick() - deadline) < 0) {
        /* spin */
    }
}

static int cmd_reset(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    vcp_puts("resetting..." CRLF);
    drain_tx(100U);
    NVIC_SystemReset();
    return 0;   /* not reached */
}

static int cmd_stats(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    vcp_stats_t st;
    vcp_get_stats(&st);

    vcp_printf("uptime   %lu ms" CRLF, (unsigned long)HAL_GetTick());
    vcp_printf("tx       %lu bytes, %lu dropped" CRLF,
               (unsigned long)st.tx_bytes, (unsigned long)st.tx_dropped);
    vcp_printf("rx       %lu bytes, %lu dropped" CRLF,
               (unsigned long)st.rx_bytes, (unsigned long)st.rx_dropped);
    vcp_printf("errors   %lu" CRLF, (unsigned long)st.errors);
    vcp_printf("tx ring  %u/%u used, high water %u" CRLF,
               (unsigned)st.tx_used, (unsigned)LUMEN_VCP_TX_RING_BYTES,
               (unsigned)st.tx_high_water);
    return 0;
}

/* The Phase 2 gate. Fixed payload so any corruption is obvious by eye, and a
 * monotonic index so a dropped line leaves a visible gap. */
static int cmd_flood(int argc, char **argv)
{
    static const char payload[] =
        "0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ";

    uint32_t lines = LUMEN_FLOOD_DEFAULT_LINES;

    if (argc >= 2 && !parse_u32(argv[1], &lines)) {
        vcp_puts("usage: flood [lines]" CRLF);
        return -1;
    }
    if (lines > LUMEN_FLOOD_MAX_LINES) {
        lines = LUMEN_FLOOD_MAX_LINES;
    }

    vcp_stats_t before;
    vcp_get_stats(&before);

    vcp_printf("FLOOD BEGIN n=%lu" CRLF, (unsigned long)lines);
    for (uint32_t i = 0U; i < lines; i++) {
        vcp_printf("FLOOD %06lu %s" CRLF, (unsigned long)i, payload);
    }

    vcp_stats_t after;
    vcp_get_stats(&after);
    vcp_printf("FLOOD END lines=%lu dropped=%lu errors=%lu hw=%u/%u" CRLF,
               (unsigned long)lines,
               (unsigned long)(after.tx_dropped - before.tx_dropped),
               (unsigned long)(after.errors - before.errors),
               (unsigned)after.tx_high_water,
               (unsigned)LUMEN_VCP_TX_RING_BYTES);
    return 0;
}

static const cli_cmd_t s_builtins[] = {
    { "help",       "list commands",                        cmd_help       },
    { "ver",        "firmware version and build stamp",     cmd_ver        },
    { "uid",        "96-bit unique device ID",              cmd_uid        },
    { "clocks",     "clock tree as read back from the hw",  cmd_clocks     },
    { "resetcause", "why the board last booted",            cmd_resetcause },
    { "stats",      "uptime and VCP ring counters",         cmd_stats      },
    { "flood",      "flood [n] lines - VCP DMA ring test",  cmd_flood      },
    { "reset",      "software reset",                       cmd_reset      },
};

/* ---- line editor -------------------------------------------------------- */

static char     s_line[LUMEN_CLI_LINE_MAX];
static uint16_t s_len;
static bool     s_last_was_cr;
static bool     s_overflow;
static bool     s_executing;   /* inside a command handler right now */

static void prompt(void)
{
    vcp_puts(LUMEN_CLI_PROMPT);
}

void cli_reprompt(void)
{
    prompt();
    if (s_len != 0U) {
        (void)vcp_write_all(s_line, s_len);
    }
}

void cli_notify_begin(void)
{
    if (!s_executing) {
        vcp_puts(CRLF);
    }
}

void cli_notify_end(void)
{
    if (!s_executing) {
        cli_reprompt();
    }
}

static int tokenize(char *line, char **argv, int max_args)
{
    int   argc = 0;
    char *p    = line;

    while (*p != '\0' && argc < max_args) {
        while (*p == ' ' || *p == '\t') {
            *p++ = '\0';
        }
        if (*p == '\0') {
            break;
        }
        argv[argc++] = p;
        while (*p != '\0' && *p != ' ' && *p != '\t') {
            p++;
        }
    }
    return argc;
}

static void execute(char *line)
{
    char *argv[LUMEN_CLI_MAX_ARGS];
    const int argc = tokenize(line, argv, (int)LUMEN_CLI_MAX_ARGS);

    if (argc == 0) {
        return;
    }

    const cli_cmd_t *cmd = lookup(argv[0]);
    if (cmd == NULL) {
        vcp_printf("unknown command '%s' - try 'help'" CRLF, argv[0]);
        return;
    }
    (void)cmd->fn(argc, argv);
}

static void handle_char(uint8_t c)
{
    /* Enter. miniterm sends CR; swallow a LF that immediately follows one so
     * CRLF terminals do not execute twice / double-prompt. */
    if (c == '\r' || c == '\n') {
        if (c == '\n' && s_last_was_cr) {
            s_last_was_cr = false;
            return;
        }
        s_last_was_cr = (c == '\r');

        vcp_puts(CRLF);
        s_line[s_len] = '\0';

        /* Retire the input line *before* running the handler: tokenize() writes
         * NULs into s_line, so any reprompt during execution must not try to
         * redraw it. */
        const bool     overflowed = s_overflow;
        const uint16_t len        = s_len;
        s_len      = 0U;
        s_overflow = false;

        if (overflowed) {
            vcp_puts("line too long" CRLF);
        } else if (len != 0U) {
            s_executing = true;
            execute(s_line);
            s_executing = false;
        }
        prompt();
        return;
    }

    s_last_was_cr = false;

    if (c == 0x08U || c == 0x7FU) {          /* BS or DEL */
        if (s_len != 0U) {
            s_len--;
            vcp_puts("\b \b");
        }
        return;
    }

    if (c == 0x03U) {                        /* Ctrl-C: abandon the line */
        vcp_puts("^C" CRLF);
        s_len      = 0U;
        s_overflow = false;
        prompt();
        return;
    }

    if (c < 0x20U || c > 0x7EU) {
        return;                              /* ignore other control bytes */
    }

    if ((uint32_t)s_len + 1U >= LUMEN_CLI_LINE_MAX) {
        s_overflow = true;                   /* keep eating until Enter */
        return;
    }

    s_line[s_len++] = (char)c;
    (void)vcp_write_all(&c, 1U);             /* echo */
}

void cli_poll(void)
{
    uint8_t c;
    while (vcp_read_byte(&c)) {
        handle_char(c);
    }
}

void cli_init(void)
{
    (void)cli_register(s_builtins,
                       (uint8_t)(sizeof s_builtins / sizeof s_builtins[0]));

    const clock_info_t *ci = clock_info();
    char                tokens[64];
    faults_format_reset(tokens, sizeof tokens);

    vcp_puts(CRLF "=== LUMEN " LUMEN_VERSION " ===" CRLF);
    vcp_printf("sysclk %lu Hz  lse %s  reset %s" CRLF,
               (unsigned long)ci->sysclk_hz,
               ci->lse_ready ? "ok" : "ABSENT",
               tokens);
    vcp_puts("type 'help'" CRLF);
    /* No prompt here — main.c finishes registering modules first, then calls
     * cli_reprompt() so the prompt is the last thing on screen. */
}
