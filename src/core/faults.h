/**
 * LUMEN — reset-cause capture and decode.
 *
 * Phase 11 adds the HardFault frame dumper to this module. For now it exists
 * only to answer "why did we just boot?", which Phase 9 (low-power exits) and
 * Phase 11 (IWDG) both depend on.
 */
#ifndef LUMEN_CORE_FAULTS_H
#define LUMEN_CORE_FAULTS_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint32_t rcc_csr;   /**< raw RCC->CSR as latched at boot */
    uint32_t pwr_sr1;   /**< raw PWR->SR1 as latched at boot */
} reset_cause_t;

/**
 * @brief Latch RCC->CSR and PWR->SR1, then clear both sets of flags.
 *
 * Must be called once, early, before anything else can clear them. The flags
 * are sticky across resets, so leaving them set would make the *next* boot
 * report this boot's cause as well.
 */
void faults_init(void);

/** @brief The snapshot taken by faults_init(). */
const reset_cause_t *faults_reset_cause(void);

/**
 * @brief Render the reset cause as a short space-separated list of tokens
 *        (e.g. "PIN", "IWDG", "LPWR STANDBY WKUP1"), or "NONE".
 */
void faults_format_reset(char *buf, size_t buf_len);

#endif /* LUMEN_CORE_FAULTS_H */
