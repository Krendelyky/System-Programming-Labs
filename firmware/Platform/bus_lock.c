#include "bus_lock.h"

/* ------------------------------------------------------------------- I2C */
static bus_status_t i2c_write(void *ctx, uint8_t addr7, const uint8_t *tx, size_t n)
{
    const bus_lock_i2c_t *c = ctx;
    if (!os_mutex_take(c->lock, c->timeout_ms)) {
        return BUS_ERR_BUSY;
    }
    const bus_status_t st = c->inner->write(c->inner->ctx, addr7, tx, n);
    os_mutex_give(c->lock);
    return st;
}

static bus_status_t i2c_read(void *ctx, uint8_t addr7, uint8_t *rx, size_t n)
{
    const bus_lock_i2c_t *c = ctx;
    if (!os_mutex_take(c->lock, c->timeout_ms)) {
        return BUS_ERR_BUSY;
    }
    const bus_status_t st = c->inner->read(c->inner->ctx, addr7, rx, n);
    os_mutex_give(c->lock);
    return st;
}

static bus_status_t i2c_write_read(void *ctx, uint8_t addr7, const uint8_t *tx, size_t ntx,
                                   uint8_t *rx, size_t nrx)
{
    const bus_lock_i2c_t *c = ctx;
    if (!os_mutex_take(c->lock, c->timeout_ms)) {
        return BUS_ERR_BUSY;
    }
    const bus_status_t st = c->inner->write_read(c->inner->ctx, addr7, tx, ntx, rx, nrx);
    os_mutex_give(c->lock);
    return st;
}

void bus_lock_i2c_bind(i2c_bus_t *bus, bus_lock_i2c_t *ctx)
{
    bus->write = i2c_write;
    bus->read = i2c_read;
    bus->write_read = i2c_write_read;
    bus->ctx = ctx;
}

/* ------------------------------------------------------------------- SPI */
static bus_status_t spi_transaction(void *ctx, const spi_seg_t *segs, size_t nseg)
{
    const bus_lock_spi_t *c = ctx;
    if (!os_mutex_take(c->lock, c->timeout_ms)) {
        return BUS_ERR_BUSY;
    }
    const bus_status_t st = c->inner->transaction(c->inner->ctx, segs, nseg);
    os_mutex_give(c->lock);
    return st;
}

void bus_lock_spi_bind(spi_dev_t *dev, bus_lock_spi_t *ctx)
{
    dev->transaction = spi_transaction;
    dev->ctx = ctx;
}
