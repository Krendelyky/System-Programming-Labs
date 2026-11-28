/*
 * Bus interface between device drivers and the board.
 *
 * Devices/ owns this contract, Platform/ implements it over HAL and the host
 * tests implement it with fakes. Drivers must not know which one they got.
 */
#ifndef BUS_H
#define BUS_H

#include <stddef.h>
#include <stdint.h>

typedef enum {
    DEV_OK = 0,
    DEV_ERR_NACK,    /* the device did not acknowledge */
    DEV_ERR_TIMEOUT, /* bus or device did not become ready in time */
    DEV_ERR_IO,      /* any other bus failure */
    DEV_ERR_ID,      /* unexpected identification value */
    DEV_ERR_ARG,     /* invalid argument */
    DEV_ERR_DATA     /* the device returned data that cannot be valid */
} dev_status_t;

/* I2C addresses are 7-bit, not shifted. */
typedef struct {
    void *ctx;
    /* START, addr+W, data, STOP */
    dev_status_t (*write)(void *ctx, uint8_t addr, const uint8_t *data, size_t len);
    /* START, addr+R, data, STOP */
    dev_status_t (*read)(void *ctx, uint8_t addr, uint8_t *data, size_t len);
    /* START, addr+W, reg, repeated START, addr+R, data, STOP */
    dev_status_t (*read_reg)(void *ctx, uint8_t addr, uint8_t reg, uint8_t *data, size_t len);
} i2c_bus_t;

/* One SPI device with a software-controlled chip select. */
typedef struct {
    void *ctx;
    void (*select)(void *ctx);   /* CS low */
    void (*deselect)(void *ctx); /* CS high */
    dev_status_t (*write)(void *ctx, const uint8_t *data, size_t len);
    dev_status_t (*read)(void *ctx, uint8_t *data, size_t len);
} spi_bus_t;

typedef struct {
    void *ctx;
    void (*delay_ms)(void *ctx, uint32_t ms);
} delay_if_t;

const char *dev_status_str(dev_status_t status);

#endif /* BUS_H */
