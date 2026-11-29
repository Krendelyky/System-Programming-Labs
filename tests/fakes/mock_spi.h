/*
 * Strict SPI mock: the test declares the exact sequence of transactions
 * (chip-select frames) in advance. Any other frame, segment layout or byte
 * fails the test at once. Used where the order of commands matters, e.g.
 * WREN -> PAGE PROGRAM -> READ STATUS on the W25Q32.
 */
#ifndef MOCK_SPI_H
#define MOCK_SPI_H

#include "bus.h"

const spi_dev_t *mock_spi_init(void);

/* Frame that only sends a command: one write segment. */
void mock_spi_expect_command(const uint8_t *tx, size_t tx_len);

/* Command followed by a write data segment in the same frame. */
void mock_spi_expect_write_data(const uint8_t *cmd, size_t cmd_len, const uint8_t *data,
                                size_t len);

/* Command followed by a read segment that returns reply. */
void mock_spi_expect_query(const uint8_t *cmd, size_t cmd_len, const uint8_t *reply,
                           size_t reply_len);

/* Command-only frame that the bus reports as failed. */
void mock_spi_expect_failed_command(const uint8_t *tx, size_t tx_len, bus_status_t status);

/* Fails the test unless every expectation was consumed. */
void mock_spi_verify(void);

#endif /* MOCK_SPI_H */
