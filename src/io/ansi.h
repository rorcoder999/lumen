/**
 * LUMEN — ANSI escape macros.
 *
 * Phase 3 needs only colour. Phase 7 extends this with cursor save/restore,
 * absolute positioning, clear-to-EOL and the true-black dashboard palette.
 *
 * Requires `monitor_filters = direct` in platformio.ini, otherwise PlatformIO's
 * terminal swallows the escapes and prints them as garbage.
 */
#ifndef LUMEN_IO_ANSI_H
#define LUMEN_IO_ANSI_H

#define ANSI_ESC "\x1b"

#define ANSI_RESET ANSI_ESC "[0m"
#define ANSI_BOLD  ANSI_ESC "[1m"
#define ANSI_DIM   ANSI_ESC "[2m"

/** 24-bit foreground. Args must be literals — they are stringified. */
#define ANSI_FG(r, g, b) ANSI_ESC "[38;2;" #r ";" #g ";" #b "m"

/* One accent colour and dim grey chrome, per PLAN.md Phase 7's palette rule.
 * Fixed here so Phase 7's dashboard and Phase 3's mode banner agree. */
#define ANSI_ACCENT ANSI_FG(255, 176, 0)    /* amber */
#define ANSI_CHROME ANSI_FG(110, 110, 110)  /* dim grey */
#define ANSI_ALERT  ANSI_FG(255, 85, 85)    /* red */
#define ANSI_OK     ANSI_FG(120, 220, 120)  /* green */

#endif /* LUMEN_IO_ANSI_H */
