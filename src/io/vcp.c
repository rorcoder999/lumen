/**
 * LUMEN — VCP transport.
 *
 * Division of labour, deliberately:
 *   - The HAL is used only for GPIO setup and HAL_UART_Init(), purely to get
 *     the BRR divisor right from PCLK1. The HAL UART *API* is never used after
 *     that, so there is no HAL state machine to fight.
 *   - The DMA channel is programmed directly. It is about twenty lines, it is
 *     unambiguous about who owns which register, and it is the pattern Phase 10
 *     will reuse for the DAC and ADC.
 *
 * The TX ring is a classic single-producer / single-consumer ring:
 *   - `s_tx_head` is written only by main context (vcp_write).
 *   - `s_tx_tail` is written only by the DMA ISR.
 * DMA is linear, so each transfer covers only the contiguous run from the tail
 * to either the head or the end of the buffer, whichever comes first. The ISR
 * then advances the tail and immediately launches the next run.
 */

#include "io/vcp.h"

#include "lumen_config.h"
#include "stm32l4xx_hal.h"

#include <stdarg.h>
#include <stdio.h>

_Static_assert((LUMEN_VCP_TX_RING_BYTES & (LUMEN_VCP_TX_RING_BYTES - 1U)) == 0U,
               "LUMEN_VCP_TX_RING_BYTES must be a power of two");
_Static_assert((LUMEN_VCP_RX_RING_BYTES & (LUMEN_VCP_RX_RING_BYTES - 1U)) == 0U,
               "LUMEN_VCP_RX_RING_BYTES must be a power of two");
_Static_assert(LUMEN_VCP_TX_RING_BYTES <= 0x8000U, "ring indices are uint16_t");
_Static_assert(LUMEN_VCP_TX_CHUNK_MAX <= LUMEN_VCP_TX_RING_BYTES,
               "TX chunk cannot exceed the ring");
/* A producer blocked on a full ring waits out the whole in-flight transfer, so
 * one chunk must take comfortably less than the write timeout. 10 bits/byte. */
_Static_assert((LUMEN_VCP_TX_CHUNK_MAX * 10000UL / LUMEN_VCP_BAUD) <
                   (LUMEN_VCP_WRITE_TIMEOUT_MS / 2U),
               "one TX chunk can stall the producer past LUMEN_VCP_WRITE_TIMEOUT_MS");

#define TX_MASK ((uint16_t)(LUMEN_VCP_TX_RING_BYTES - 1U))
#define RX_MASK ((uint16_t)(LUMEN_VCP_RX_RING_BYTES - 1U))

static UART_HandleTypeDef s_uart;

static uint8_t           s_tx[LUMEN_VCP_TX_RING_BYTES];
static volatile uint16_t s_tx_head;
static volatile uint16_t s_tx_tail;
static volatile uint16_t s_tx_inflight;   /* bytes handed to DMA; 0 == idle */
static uint16_t          s_tx_high_water;

static uint8_t           s_rx[LUMEN_VCP_RX_RING_BYTES];
static volatile uint16_t s_rx_head;
static volatile uint16_t s_rx_tail;

static volatile uint32_t s_tx_bytes;
static volatile uint32_t s_tx_dropped;
static volatile uint32_t s_rx_bytes;
static volatile uint32_t s_rx_dropped;
static volatile uint32_t s_errors;

/* ---- TX engine ---------------------------------------------------------- */

/** Launch the next contiguous run. Caller must hold off the DMA ISR. */
static void tx_start_locked(void)
{
    if (s_tx_inflight != 0U) {
        return;                       /* a transfer is already in flight */
    }

    const uint16_t used = (uint16_t)((s_tx_head - s_tx_tail) & TX_MASK);
    if (used == 0U) {
        return;                       /* nothing queued */
    }

    /* Shortest of: what is queued, the run to the end of the buffer, and the
     * latency cap (see LUMEN_VCP_TX_CHUNK_MAX — the cap is what keeps a full
     * ring from stalling the producer past its write timeout). */
    const uint16_t to_end = (uint16_t)(LUMEN_VCP_TX_RING_BYTES - s_tx_tail);
    uint16_t       n      = (used < to_end) ? used : to_end;
    if (n > LUMEN_VCP_TX_CHUNK_MAX) {
        n = (uint16_t)LUMEN_VCP_TX_CHUNK_MAX;
    }

    DMA1_Channel7->CCR &= ~DMA_CCR_EN;
    DMA1->IFCR           = DMA_IFCR_CGIF7;
    DMA1_Channel7->CMAR  = (uint32_t)&s_tx[s_tx_tail];
    DMA1_Channel7->CNDTR = n;
    s_tx_inflight        = n;
    DMA1_Channel7->CCR |= DMA_CCR_EN;
}

static void tx_kick(void)
{
    const uint32_t primask = __get_PRIMASK();
    __disable_irq();
    tx_start_locked();
    __set_PRIMASK(primask);
}

void DMA1_Channel7_IRQHandler(void)
{
    const uint32_t isr = DMA1->ISR;

    if ((isr & DMA_ISR_TEIF7) != 0U) {
        /* Transfer error: drop the run rather than wedge the ring forever. */
        DMA1->IFCR = DMA_IFCR_CTEIF7 | DMA_IFCR_CGIF7;
        DMA1_Channel7->CCR &= ~DMA_CCR_EN;
        s_errors++;
        s_tx_tail     = (uint16_t)((s_tx_tail + s_tx_inflight) & TX_MASK);
        s_tx_inflight = 0U;
        tx_start_locked();
        return;
    }

    if ((isr & DMA_ISR_TCIF7) != 0U) {
        DMA1->IFCR = DMA_IFCR_CTCIF7 | DMA_IFCR_CGIF7;
        DMA1_Channel7->CCR &= ~DMA_CCR_EN;
        s_tx_bytes   += s_tx_inflight;
        s_tx_tail     = (uint16_t)((s_tx_tail + s_tx_inflight) & TX_MASK);
        s_tx_inflight = 0U;
        tx_start_locked();            /* chain straight into the next run */
    }
}

/* ---- RX ---------------------------------------------------------------- */

void USART2_IRQHandler(void)
{
    const uint32_t isr = USART2->ISR;

    /* ORE must be cleared explicitly or RXNE never fires again. */
    if ((isr & (USART_ISR_ORE | USART_ISR_FE | USART_ISR_NE | USART_ISR_PE)) != 0U) {
        USART2->ICR = USART_ICR_ORECF | USART_ICR_FECF |
                      USART_ICR_NECF  | USART_ICR_PECF;
        s_errors++;
    }

    if ((isr & USART_ISR_RXNE) != 0U) {
        const uint8_t  b    = (uint8_t)(USART2->RDR & 0xFFU);
        const uint16_t next = (uint16_t)((s_rx_head + 1U) & RX_MASK);

        if (next != s_rx_tail) {
            s_rx[s_rx_head] = b;
            s_rx_head       = next;
            s_rx_bytes++;
        } else {
            s_rx_dropped++;           /* CLI is not polling often enough */
        }
    }
}

bool vcp_read_byte(uint8_t *out)
{
    if (s_rx_tail == s_rx_head) {
        return false;
    }
    *out      = s_rx[s_rx_tail];
    s_rx_tail = (uint16_t)((s_rx_tail + 1U) & RX_MASK);
    return true;
}

/* ---- Public write path -------------------------------------------------- */

uint32_t vcp_write(const void *data, uint32_t len)
{
    const uint8_t *p = (const uint8_t *)data;
    uint32_t       n = 0U;

    while (n < len) {
        const uint16_t head = s_tx_head;
        const uint16_t next = (uint16_t)((head + 1U) & TX_MASK);

        if (next == s_tx_tail) {
            break;                    /* full; one slot always left empty */
        }
        s_tx[head] = p[n++];
        s_tx_head  = next;            /* publish per byte so DMA can start */
    }

    if (n != 0U) {
        const uint16_t used = (uint16_t)((s_tx_head - s_tx_tail) & TX_MASK);
        if (used > s_tx_high_water) {
            s_tx_high_water = used;
        }
        tx_kick();
    }
    return n;
}

uint32_t vcp_write_all(const void *data, uint32_t len)
{
    const uint8_t *p        = (const uint8_t *)data;
    uint32_t       done     = 0U;
    uint32_t       deadline = HAL_GetTick() + LUMEN_VCP_WRITE_TIMEOUT_MS;

    while (done < len) {
        const uint32_t n = vcp_write(p + done, len - done);
        if (n != 0U) {
            done    += n;
            deadline = HAL_GetTick() + LUMEN_VCP_WRITE_TIMEOUT_MS;
        } else if ((int32_t)(HAL_GetTick() - deadline) >= 0) {
            s_tx_dropped += (len - done);
            break;                    /* wire is wedged; stop pretending */
        }
    }
    return done;
}

uint32_t vcp_puts(const char *s)
{
    uint32_t len = 0U;
    while (s[len] != '\0') {
        len++;
    }
    return vcp_write_all(s, len);
}

uint32_t vcp_printf(const char *fmt, ...)
{
    char    buf[LUMEN_VCP_PRINTF_BUF];
    va_list ap;

    va_start(ap, fmt);
    const int n = vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);

    if (n <= 0) {
        return 0U;
    }
    /* vsnprintf returns what it *would* have written; clamp to what it did. */
    const uint32_t len = ((uint32_t)n < sizeof buf) ? (uint32_t)n
                                                    : (sizeof buf - 1U);
    return vcp_write_all(buf, len);
}

bool vcp_tx_idle(void)
{
    return (s_tx_head == s_tx_tail) && (s_tx_inflight == 0U);
}

void vcp_get_stats(vcp_stats_t *out)
{
    out->tx_bytes      = s_tx_bytes;
    out->tx_dropped    = s_tx_dropped;
    out->rx_bytes      = s_rx_bytes;
    out->rx_dropped    = s_rx_dropped;
    out->errors        = s_errors;
    out->tx_used       = (uint16_t)((s_tx_head - s_tx_tail) & TX_MASK);
    out->tx_high_water = s_tx_high_water;
}

/* ---- Bring-up ---------------------------------------------------------- */

static void vcp_gpio_init(void)
{
    __HAL_RCC_GPIOA_CLK_ENABLE();

    GPIO_InitTypeDef gpio = {
        .Pin       = GPIO_PIN_2 | GPIO_PIN_3,   /* PA2 = TX, PA3 = RX */
        .Mode      = GPIO_MODE_AF_PP,
        .Pull      = GPIO_PULLUP,               /* keep RX idle-high if unwired */
        .Speed     = GPIO_SPEED_FREQ_VERY_HIGH,
        .Alternate = GPIO_AF7_USART2,
    };
    HAL_GPIO_Init(GPIOA, &gpio);
}

static void vcp_dma_init(void)
{
    __HAL_RCC_DMA1_CLK_ENABLE();

    /* DMA1 Channel 7, request 2 = USART2_TX (RM0351 DMA request mapping). */
    DMA1_CSELR->CSELR = (DMA1_CSELR->CSELR & ~DMA_CSELR_C7S) |
                        ((uint32_t)DMA_REQUEST_2 << DMA_CSELR_C7S_Pos);

    DMA1_Channel7->CCR = 0U;                    /* disabled while configuring */
    DMA1_Channel7->CPAR = (uint32_t)&USART2->TDR;

    /* Memory -> peripheral, 8-bit both ends, increment memory only, medium
     * priority, interrupt on complete and on error. Not CIRC: each transfer is
     * one contiguous run of the software ring. */
    DMA1_Channel7->CCR = DMA_CCR_DIR | DMA_CCR_MINC |
                         DMA_CCR_PL_0 | DMA_CCR_TCIE | DMA_CCR_TEIE;

    DMA1->IFCR = DMA_IFCR_CGIF7;
}

void vcp_init(void)
{
    vcp_gpio_init();
    vcp_dma_init();

    __HAL_RCC_USART2_CLK_ENABLE();

    s_uart.Instance                    = USART2;
    s_uart.Init.BaudRate               = LUMEN_VCP_BAUD;
    s_uart.Init.WordLength             = UART_WORDLENGTH_8B;
    s_uart.Init.StopBits               = UART_STOPBITS_1;
    s_uart.Init.Parity                 = UART_PARITY_NONE;
    s_uart.Init.Mode                   = UART_MODE_TX_RX;
    s_uart.Init.HwFlowCtl              = UART_HWCONTROL_NONE;
    s_uart.Init.OverSampling           = UART_OVERSAMPLING_16;
    s_uart.Init.OneBitSampling         = UART_ONE_BIT_SAMPLE_DISABLE;
    s_uart.AdvancedInit.AdvFeatureInit = UART_ADVFEATURE_NO_INIT;
    (void)HAL_UART_Init(&s_uart);

    /* From here on the peripheral is driven directly, not through the HAL. */
    USART2->CR3 |= USART_CR3_DMAT;
    USART2->CR1 |= USART_CR1_RXNEIE;

    /* Both below SysTick (priority 0) so the 1 ms tick is never delayed. */
    HAL_NVIC_SetPriority(USART2_IRQn, 5, 0);
    HAL_NVIC_EnableIRQ(USART2_IRQn);
    HAL_NVIC_SetPriority(DMA1_Channel7_IRQn, 6, 0);
    HAL_NVIC_EnableIRQ(DMA1_Channel7_IRQn);
}
