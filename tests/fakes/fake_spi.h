/*
 * Fake SPI device (spi_dev_t of Platform/bus.h): records every transaction
 * with its segments, returns queued bytes to read segments and injects faults.
 * One transaction = one chip-select frame.
 */
#ifndef FAKE_SPI_H
#define FAKE_SPI_H

#include "bus.h"

#define FAKE_SPI_JOURNAL  1024
#define FAKE_SPI_MAX_SEGS 4
#define FAKE_SPI_DATA     32

typedef struct {
    size_t nseg;
    size_t seg_len[FAKE_SPI_MAX_SEGS];
    int seg_reads[FAKE_SPI_MAX_SEGS]; /* 1 if the segment had an rx buffer */
    uint8_t mosi[FAKE_SPI_DATA];      /* every byte sent, 0xFF for tx == NULL */
    uint8_t miso[FAKE_SPI_DATA];      /* every byte returned */
    size_t len;                       /* total bytes of the frame */
    bus_status_t status;
} fake_spi_txn_t;

typedef struct {
    spi_dev_t dev;
    fake_spi_txn_t journal[FAKE_SPI_JOURNAL];
    size_t count;
    uint8_t rx[FAKE_SPI_DATA]; /* returned to read segments in order, then 0xFF */
    size_t rx_len, rx_pos;
    size_t fail_index;         /* transaction that fails, counted from 0 */
    bus_status_t fail_status;
} fake_spi_t;

void fake_spi_init(fake_spi_t *fake);
void fake_spi_reply(fake_spi_t *fake, const uint8_t *data, size_t len);
void fake_spi_fail_at(fake_spi_t *fake, size_t transaction, bus_status_t status);

#endif /* FAKE_SPI_H */
