/*
 * A bus shared by several tasks (LR4): the same bus.h contract, with a mutex
 * held for one whole transaction. Drivers see no difference, except that a bus
 * another task keeps longer than timeout_ms answers BUS_ERR_BUSY, which they
 * already handle like any failed transfer.
 *
 * HAL-free (bus.h and os.h only), so the host tests check it with the fake OS.
 */
#ifndef PLATFORM_BUS_LOCK_H
#define PLATFORM_BUS_LOCK_H

#include "bus.h"
#include "os.h"

typedef struct {
    const i2c_bus_t *inner;
    os_mutex_t lock;
    uint32_t timeout_ms;
} bus_lock_i2c_t;

typedef struct {
    const spi_dev_t *inner;
    os_mutex_t lock;
    uint32_t timeout_ms;
} bus_lock_spi_t;

/* bus / dev forward every call to ctx->inner under ctx->lock. */
void bus_lock_i2c_bind(i2c_bus_t *bus, bus_lock_i2c_t *ctx);
void bus_lock_spi_bind(spi_dev_t *dev, bus_lock_spi_t *ctx);

#endif /* PLATFORM_BUS_LOCK_H */
