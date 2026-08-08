/**
 * LUMEN — line editor and command table.
 *
 * Later phases add their own commands with cli_register() rather than editing
 * this module, so cli.c does not slowly become a dumping ground.
 */
#ifndef LUMEN_IO_CLI_H
#define LUMEN_IO_CLI_H

#include <stdbool.h>
#include <stdint.h>

/** @brief Command handler. argv[0] is the command name. Return 0 on success. */
typedef int (*cli_fn)(int argc, char **argv);

typedef struct {
    const char *name;
    const char *help;   /**< one line; `help` builds its output from these */
    cli_fn      fn;
} cli_cmd_t;

/** @brief Register the built-ins, print the boot banner and first prompt. */
void cli_init(void);

/** @brief Drain the RX ring and edit/execute lines. Call from the main loop. */
void cli_poll(void);

/**
 * @brief Add a group of commands to the table.
 * @param cmds  Must have static lifetime — the table is stored by pointer.
 * @return false if LUMEN_CLI_MAX_CMD_GROUPS is exhausted.
 */
bool cli_register(const cli_cmd_t *cmds, uint8_t count);

#endif /* LUMEN_IO_CLI_H */
