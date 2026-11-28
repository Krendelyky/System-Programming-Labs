/*
 * Fake SPI device: records chip-select edges and transferred bytes, returns
 * queued bytes on read and injects faults.
 */
#ifndef FAKE_SPI_H
#define FAKE_SPI_H

#include "bus.h"

#define FAKE_SPI_JOURNAL 64
#define FAKE_SPI_DATA    32

typedef enum { SPI_OP_SELECT, SPI_OP_DESELECT, SPI_OP_WRITE, SPI_OP_READ } fake_spi_op_t;

typedef struct {
    fake_spi_op_t op;
    size_t len;
    uint8_t data[FAKE_SPI_DATA];
} fake_spi_entry_t;

typedef struct {
    spi_bus_t bus;
    fake_spi_entry_t journal[FAKE_SPI_JOURNAL];
    size_t count;
    uint8_t rx[FAKE_SPI_DATA]; /* returned by reads in order, then 0xFF */
    size_t rx_len, rx_pos;
    size_t transfers;          /* writes and reads so far */
    size_t fail_index;         /* transfer that fails, counted from 0 */
    dev_status_t fail_status;
} fake_spi_t;

void fake_spi_init(fake_spi_t *fake);
void fake_spi_reply(fake_spi_t *fake, const uint8_t *data, size_t len);
void fake_spi_fail_at(fake_spi_t *fake, size_t transfer, dev_status_t status);

#endif /* FAKE_SPI_H */
