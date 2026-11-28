/*
 * Strict SPI mock: the test declares the exact sequence of bus operations in
 * advance. Any other call, order or byte fails the test at once.
 */
#ifndef MOCK_SPI_H
#define MOCK_SPI_H

#include "bus.h"

const spi_bus_t *mock_spi_init(void);

/* One chip-select frame that only writes: select, write(tx), deselect. */
void mock_spi_expect_command(const uint8_t *tx, size_t tx_len);

/* Command followed by a data phase inside the same frame. */
void mock_spi_expect_write_data(const uint8_t *cmd, size_t cmd_len, const uint8_t *data,
                                size_t len);

/* Command followed by a read that returns reply. */
void mock_spi_expect_query(const uint8_t *cmd, size_t cmd_len, const uint8_t *reply,
                           size_t reply_len);

/* Frame in which writing the command fails; the driver must still deselect. */
void mock_spi_expect_failed_command(const uint8_t *tx, size_t tx_len, dev_status_t status);

/* Fails the test unless every expectation was consumed. */
void mock_spi_verify(void);

#endif /* MOCK_SPI_H */
