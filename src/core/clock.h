/**
 * LUMEN — clock tree: MSI + PLL to 80 MHz, LSE, MSI PLL-mode autotrim, MCO.
 */
#ifndef LUMEN_CORE_CLOCK_H
#define LUMEN_CORE_CLOCK_H

#include <stdbool.h>
#include <stdint.h>

/** What the clock tree actually ended up as — read back from the hardware,
 *  not from what we asked for. Phase 2's `clocks` command prints this. */
typedef struct {
    uint32_t sysclk_hz;
    uint32_t hclk_hz;
    uint32_t pclk1_hz;
    uint32_t pclk2_hz;
    uint32_t mco_hz;           /**< 0 if MCO not routed */
    uint32_t flash_latency_ws;
    bool     pll_on_sysclk;    /**< SWS actually reports PLL */
    bool     lse_ready;        /**< LSE crystal started */
    bool     msi_pll_mode;     /**< MSI hardware-trimmed against LSE */
} clock_info_t;

/**
 * @brief Bring SYSCLK to 80 MHz (MSI+PLL), start LSE, enable MSI PLL-mode,
 *        route SYSCLK/16 to MCO on PA8, and enable the flash accelerators.
 *
 * LSE is best-effort: if the crystal does not start, the 80 MHz core still
 * comes up and this returns true with `lse_ready == false`. Check clock_info().
 *
 * @return false only if the 80 MHz core clock could not be established.
 */
bool clock_init(void);

/** @brief Snapshot taken at the end of clock_init(). */
const clock_info_t *clock_info(void);

#endif /* LUMEN_CORE_CLOCK_H */
