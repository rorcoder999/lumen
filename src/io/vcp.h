/**
 * LUMEN — VCP: USART2 on PA2/PA3 to the ST-LINK virtual COM port.
 *
 * TX is a software ring drained by DMA1_Channel7; nothing here ever spins
 * waiting on the wire except vcp_write_all(), which is main-context only.
 * RX is per-byte interrupt into a second ring, parsed later by cli.c.
 */
#ifndef LUMEN_IO_VCP_H
#define LUMEN_IO_VCP_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint32_t tx_bytes;      /**< bytes actually clocked out by DMA */
    uint32_t tx_dropped;    /**< bytes given up on by vcp_write_all() */
    uint32_t rx_bytes;
    uint32_t rx_dropped;    /**< RX ring was full — CLI not polling fast enough */
    uint32_t errors;        /**< USART ORE/FE/NE/PE + DMA transfer errors */
    uint16_t tx_used;       /**< ring occupancy right now */
    uint16_t tx_high_water; /**< worst-case occupancy seen */
} vcp_stats_t;

/** @brief Bring up USART2 at LUMEN_VCP_BAUD with DMA TX and interrupt RX.
 *         Call after clock_init() — the baud divisor is derived from PCLK1. */
void vcp_init(void);

/**
 * @brief Queue bytes for transmission. Never blocks, never spins.
 * @return Number of bytes accepted; < len means the ring was full. Not counted
 *         as dropped — that is the caller's decision to make.
 */
uint32_t vcp_write(const void *data, uint32_t len);

/**
 * @brief Queue all bytes, retrying while the ring drains.
 * @warning Main context only. Spins (with a LUMEN_VCP_WRITE_TIMEOUT_MS
 *          backstop) and so must never be called from an ISR.
 * @return Bytes queued; a shortfall is counted in tx_dropped.
 */
uint32_t vcp_write_all(const void *data, uint32_t len);

/** @brief printf to the VCP. Main context only (see vcp_write_all). */
uint32_t vcp_printf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

/** @brief NUL-terminated string convenience wrapper. */
uint32_t vcp_puts(const char *s);

/** @brief Pop one received byte. @return false if nothing pending. */
bool vcp_read_byte(uint8_t *out);

/** @brief True once the ring is empty and DMA is idle. */
bool vcp_tx_idle(void);

void vcp_get_stats(vcp_stats_t *out);

#endif /* LUMEN_IO_VCP_H */
