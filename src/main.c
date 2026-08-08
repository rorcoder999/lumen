/**
 * LUMEN — Phase 0: toolchain smoke test.
 *
 * Scope is deliberately minimal: HAL_Init(), clock GPIOA, toggle PA5 (LD2)
 * in a crude counted loop. No SysTick timing, no scheduler, no clock tree.
 * The MCU is running on its reset default (MSI @ 4 MHz) — the blink rate here
 * is approximate by design. Phase 1 owns real clocks and exact timing.
 */

#include "stm32l4xx_hal.h"

/* LD2 on the MB1136 is PA5, active high. Also TIM2_CH1 / DAC1_OUT2 — from
 * Phase 4 onwards only src/viz/pa5.c is allowed to configure this pin. */
#define LD2_PORT GPIOA
#define LD2_PIN  GPIO_PIN_5

/* Crude busy-wait. Tuned by eye for a visible blink at MSI 4 MHz; `volatile`
 * stops -Og from deleting the loop. Deleted in Phase 1. */
static void crude_delay(void)
{
    for (volatile uint32_t i = 0; i < 200000U; i++) {
        __asm__ volatile("nop");
    }
}

int main(void)
{
    HAL_Init();

    __HAL_RCC_GPIOA_CLK_ENABLE();

    GPIO_InitTypeDef gpio = {
        .Pin   = LD2_PIN,
        .Mode  = GPIO_MODE_OUTPUT_PP,
        .Pull  = GPIO_NOPULL,
        .Speed = GPIO_SPEED_FREQ_LOW,
    };
    HAL_GPIO_Init(LD2_PORT, &gpio);

    for (;;) {
        HAL_GPIO_TogglePin(LD2_PORT, LD2_PIN);
        crude_delay();
    }
}
