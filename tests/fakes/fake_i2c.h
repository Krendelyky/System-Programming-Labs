/*
 * Fake I2C bus: a set of devices with 256 registers each, a journal of every
 * transaction and fault injection. Implements i2c_bus_t of Platform/bus.h.
 */
#ifndef FAKE_I2C_H
#define FAKE_I2C_H

#include <stdbool.h>

#include "bus.h"

#define FAKE_I2C_MAX_DEVICES 8
#define FAKE_I2C_JOURNAL     256
#define FAKE_I2C_DATA        32

typedef enum { I2C_OP_WRITE, I2C_OP_READ, I2C_OP_WRITE_READ } fake_i2c_op_t;

typedef struct {
    fake_i2c_op_t op;
    uint8_t addr;
    uint8_t reg;                 /* I2C_OP_WRITE_READ: register address sent */
    size_t len;                  /* bytes written (WRITE) or read */
    uint8_t data[FAKE_I2C_DATA]; /* bytes written or returned */
    bus_status_t status;
} fake_i2c_entry_t;

typedef struct {
    uint8_t addr;
    uint8_t regs[256];
    /* Bit 7 of the sub-address means auto-increment (ST sensors). */
    bool st_auto_increment;
    uint8_t pointer; /* last register address written */
} fake_i2c_device_t;

typedef struct fake_i2c {
    i2c_bus_t bus;
    fake_i2c_device_t devices[FAKE_I2C_MAX_DEVICES];
    size_t device_count;
    fake_i2c_entry_t journal[FAKE_I2C_JOURNAL];
    size_t count;
    size_t fail_index; /* transaction that fails, counted from 0 */
    bus_status_t fail_status;
    /* Called after a successful write, e.g. to publish a conversion result. */
    void (*on_write)(struct fake_i2c *bus, fake_i2c_device_t *dev, const uint8_t *data,
                     size_t len);
} fake_i2c_t;

void fake_i2c_init(fake_i2c_t *fake);

/* Addresses without a device answer with NACK. */
fake_i2c_device_t *fake_i2c_add(fake_i2c_t *fake, uint8_t addr);

void fake_i2c_set(fake_i2c_device_t *dev, uint8_t reg, const uint8_t *data, size_t len);

void fake_i2c_fail_at(fake_i2c_t *fake, size_t index, bus_status_t status);

#endif /* FAKE_I2C_H */
