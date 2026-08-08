/**
 * LUMEN — clock tree.
 *
 * Hand-written on purpose (CLAUDE.md: no CubeMX). Order of operations here is
 * load-bearing:
 *
 *   1. Regulator to Range 1   — 80 MHz is illegal in Range 2.
 *   2. Backup domain unlocked — LSEON is in the backup domain; writes are
 *                               silently dropped without this.
 *   3. LSE started first      — MSIPLLEN has a hardware interlock and will not
 *                               set unless LSE is already ready, and the 5 s
 *                               worst-case LSE timeout is cheapest to spend
 *                               while still on MSI.
 *   4. PLL up, then switch    — with 4 wait states applied by the switch.
 *   5. MSIPLLEN               — now legal; MSI becomes LSE-accurate.
 */

#include "core/clock.h"

#include "lumen_config.h"
#include "stm32l4xx_hal.h"

/* PLL legality, checked at build time rather than discovered on hardware.
 * RM0351: VCO input must be 4..16 MHz, VCO output 64..344 MHz. */
_Static_assert((LUMEN_MSI_HZ / LUMEN_PLL_M) >= 4000000UL &&
               (LUMEN_MSI_HZ / LUMEN_PLL_M) <= 16000000UL,
               "PLL VCO input out of 4-16 MHz range");
_Static_assert((LUMEN_MSI_HZ / LUMEN_PLL_M) * LUMEN_PLL_N >= 64000000UL &&
               (LUMEN_MSI_HZ / LUMEN_PLL_M) * LUMEN_PLL_N <= 344000000UL,
               "PLL VCO output out of 64-344 MHz range");
_Static_assert((LUMEN_MSI_HZ / LUMEN_PLL_M) * LUMEN_PLL_N / LUMEN_PLL_R ==
               LUMEN_SYSCLK_HZ,
               "PLL M/N/R do not produce LUMEN_SYSCLK_HZ");

static clock_info_t s_info;

/**
 * The L4's "ART Accelerator" is not a single bit — it is prefetch plus the
 * instruction and data caches. ICEN/DCEN are already set in the ACR reset
 * value (0x600); only PRFTEN needs adding. Setting all three is idempotent.
 */
static void flash_accel_enable(void)
{
    __HAL_FLASH_PREFETCH_BUFFER_ENABLE();
    __HAL_FLASH_INSTRUCTION_CACHE_ENABLE();
    __HAL_FLASH_DATA_CACHE_ENABLE();
}

/** Best-effort LSE start. Returns false if the crystal never reports ready. */
static bool lse_start(void)
{
    RCC_OscInitTypeDef osc = {0};

    osc.OscillatorType = RCC_OSCILLATORTYPE_LSE;
    osc.LSEState       = RCC_LSE_ON;
    osc.PLL.PLLState   = RCC_PLL_NONE;   /* do not touch the PLL here */

    /* Blocks up to RCC_LSE_TIMEOUT_VALUE (5 s) if no crystal is fitted. That
     * wait relies on SysTick, so HAL_IncTick() must already be running. */
    if (HAL_RCC_OscConfig(&osc) != HAL_OK) {
        return false;
    }
    return (RCC->BDCR & RCC_BDCR_LSERDY) != 0U;
}

static bool sysclk_to_pll(void)
{
    RCC_OscInitTypeDef osc = {0};
    RCC_ClkInitTypeDef clk = {0};

    osc.OscillatorType      = RCC_OSCILLATORTYPE_MSI;
    osc.MSIState            = RCC_MSI_ON;
    osc.MSIClockRange       = RCC_MSIRANGE_6;              /* 4 MHz */
    osc.MSICalibrationValue = RCC_MSICALIBRATION_DEFAULT;
    osc.PLL.PLLState        = RCC_PLL_ON;
    osc.PLL.PLLSource       = RCC_PLLSOURCE_MSI;
    osc.PLL.PLLM            = LUMEN_PLL_M;
    osc.PLL.PLLN            = LUMEN_PLL_N;
    osc.PLL.PLLR            = LUMEN_PLL_R;
    /* PLLP/PLLQ are unused but still range-checked by the HAL asserts. */
    osc.PLL.PLLP            = RCC_PLLP_DIV7;
    osc.PLL.PLLQ            = RCC_PLLQ_DIV2;

    if (HAL_RCC_OscConfig(&osc) != HAL_OK) {
        return false;
    }

    clk.ClockType      = RCC_CLOCKTYPE_SYSCLK | RCC_CLOCKTYPE_HCLK |
                         RCC_CLOCKTYPE_PCLK1  | RCC_CLOCKTYPE_PCLK2;
    clk.SYSCLKSource   = RCC_SYSCLKSOURCE_PLLCLK;
    clk.AHBCLKDivider  = RCC_SYSCLK_DIV1;
    clk.APB1CLKDivider = RCC_HCLK_DIV1;
    clk.APB2CLKDivider = RCC_HCLK_DIV1;

    /* HAL_RCC_ClockConfig() also updates SystemCoreClock and re-bases SysTick
     * to the new frequency, so the 1 ms tick stays 1 ms across the switch. */
    return HAL_RCC_ClockConfig(&clk, FLASH_LATENCY_4) == HAL_OK;
}

static void info_snapshot(void)
{
    s_info.sysclk_hz        = HAL_RCC_GetSysClockFreq();
    s_info.hclk_hz          = HAL_RCC_GetHCLKFreq();
    s_info.pclk1_hz         = HAL_RCC_GetPCLK1Freq();
    s_info.pclk2_hz         = HAL_RCC_GetPCLK2Freq();
    s_info.mco_hz           = s_info.sysclk_hz / LUMEN_MCO_DIV;
    s_info.flash_latency_ws = FLASH->ACR & FLASH_ACR_LATENCY;
    s_info.pll_on_sysclk    = (__HAL_RCC_GET_SYSCLK_SOURCE() ==
                               RCC_SYSCLKSOURCE_STATUS_PLLCLK);
    s_info.lse_ready        = (RCC->BDCR & RCC_BDCR_LSERDY) != 0U;
    s_info.msi_pll_mode     = (RCC->CR & RCC_CR_MSIPLLEN) != 0U;
}

bool clock_init(void)
{
    /* 80 MHz needs the main regulator in Range 1. Range 1 is the reset
     * default, but Phase 9 will move this around, so never assume it. */
    __HAL_RCC_PWR_CLK_ENABLE();
    if (HAL_PWREx_ControlVoltageScaling(PWR_REGULATOR_VOLTAGE_SCALE1) != HAL_OK) {
        return false;
    }

    /* LSEON, and later the RTC and its backup registers, are all behind this. */
    HAL_PWR_EnableBkUpAccess();

    flash_accel_enable();

    const bool lse_ok = lse_start();

    if (!sysclk_to_pll()) {
        return false;
    }

    /* MSI trimmed by hardware against LSE (~20 ppm instead of ~1%). Because
     * MSI is the PLL source, this makes SYSCLK — and therefore the 1 Hz blink
     * and every future baud rate — crystal-accurate without an HSE. */
    if (lse_ok) {
        HAL_RCCEx_EnableMSIPLLMode();
    }

    /* SYSCLK/16 out on PA8. This call owns the PA8 GPIO setup (AF0). */
    HAL_RCC_MCOConfig(RCC_MCO1, RCC_MCO1SOURCE_SYSCLK, RCC_MCODIV_16);

    info_snapshot();
    return true;
}

const clock_info_t *clock_info(void)
{
    return &s_info;
}
