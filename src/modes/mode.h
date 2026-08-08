/**
 * LUMEN — mode vtable and registry.
 *
 * Every visible feature is a mode. The table in mode.c is the only place a
 * feature gets registered, which is what stops main.c growing into a monolith.
 */
#ifndef LUMEN_MODES_MODE_H
#define LUMEN_MODES_MODE_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    const char *name;
    const char *help;
    void (*enter)(void);              /**< claim peripherals here */
    void (*tick)(uint32_t dt_ms);     /**< called from the mode task */
    void (*exit)(void);               /**< release peripherals here */
} mode_t;

/** @brief Called on every mode change with the count-out flash count (n+1). */
typedef void (*mode_flash_hook_t)(uint8_t flashes);

/** @brief Register the `mode` CLI command and enter mode 0. */
void modes_init(void);

/** @brief Scheduler task: drives the current mode's tick(). */
void modes_tick(uint32_t dt_ms);

/** @brief Switch modes, printing the banner and requesting the count-out.
 *  @return false if `index` is out of range. */
bool modes_switch(uint8_t index);

/** @brief BTN_SHORT action: advance one mode, wrapping. */
void modes_next(void);

/** @brief Install the LD2 count-out hook. Owned by whoever drives the LED. */
void modes_set_flash_hook(mode_flash_hook_t hook);

uint8_t     modes_current(void);
uint8_t     modes_count(void);
const char *modes_name(uint8_t index);

#endif /* LUMEN_MODES_MODE_H */
