/**
 * @file    bus.h
 * @brief   Hardware-independent bus contract between Devices/ and Platform/.
 *
 * Drivers in Devices/ talk to hardware ONLY through the structures below.
 * They never include HAL headers and never know which I2C/SPI instance or pin
 * they are attached to. Platform/ provides real implementations on top of HAL;
 * tests/ provides fakes and mocks that record every transaction.
 *
 * Rules:
 *  - This header depends only on the C standard library.
 *  - Every call is blocking and returns bus_status_t; drivers propagate errors
 *    instead of hiding them (self-test reports them).
 *  - I2C addresses are 7-bit (0x1D, 0x6B, 0x77, 0x21). Shifting for R/W is the
 *    implementation's job.
 */
#ifndef PLATFORM_BUS_H
#define PLATFORM_BUS_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ------------------------------------------------------------------ status */
typedef enum {
    BUS_OK = 0,
    BUS_ERR_NACK,     /* address or data byte not acknowledged */
    BUS_ERR_TIMEOUT,  /* transfer did not finish in time */
    BUS_ERR_BUSY,     /* bus or peripheral busy / arbitration lost */
    BUS_ERR_PARAM,    /* NULL pointer, zero length, bad address */
    BUS_ERR_IO,       /* any other peripheral error */
    /* Set by drivers (Devices/), never by the Platform bus implementation: */
    BUS_ERR_ID,       /* chip answered, but the ID register holds an unexpected value */
    BUS_ERR_DATA      /* transfer OK, but data is invalid (e.g. BMP180 calibration 0x0000/0xFFFF) */
} bus_status_t;

/* ------------------------------------------------------------------- I2C */
/**
 * One I2C bus. ctx is opaque to drivers (HAL handle on target, fake state in tests).
 *
 *  write      : START, addr+W, tx[0..n-1], STOP
 *  read       : START, addr+R, rx[0..n-1], STOP
 *  write_read : START, addr+W, tx..., repeated START, addr+R, rx..., STOP
 *               (register read for LSM303D / L3GD20 / BMP180)
 *
 * SCCB (OV7670) does not support repeated START: its driver must use
 * write() followed by read(), never write_read().
 */
typedef struct i2c_bus {
    bus_status_t (*write)(void *ctx, uint8_t addr7, const uint8_t *tx, size_t n);
    bus_status_t (*read)(void *ctx, uint8_t addr7, uint8_t *rx, size_t n);
    bus_status_t (*write_read)(void *ctx, uint8_t addr7,
                               const uint8_t *tx, size_t ntx,
                               uint8_t *rx, size_t nrx);
    void *ctx;
} i2c_bus_t;

/** Read n bytes starting at register reg (8-bit register address). */
static inline bus_status_t i2c_read_regs(const i2c_bus_t *bus, uint8_t addr7,
                                         uint8_t reg, uint8_t *rx, size_t n)
{
    return bus->write_read(bus->ctx, addr7, &reg, 1, rx, n);
}

/** Write one byte value to register reg. */
static inline bus_status_t i2c_write_reg(const i2c_bus_t *bus, uint8_t addr7,
                                         uint8_t reg, uint8_t value)
{
    const uint8_t tx[2] = { reg, value };
    return bus->write(bus->ctx, addr7, tx, sizeof tx);
}

/* ------------------------------------------------------------------- SPI */
/**
 * One segment of an SPI transaction.
 *   tx == NULL -> implementation clocks out 0xFF (dummy bytes for reads)
 *   rx == NULL -> received bytes are discarded
 */
typedef struct {
    const uint8_t *tx;
    uint8_t *rx;
    size_t len;
} spi_seg_t;

/**
 * One SPI device = bus + its own chip select.
 *
 * transaction() asserts CS (low), clocks all segments back to back WITHOUT
 * releasing CS, then deasserts CS. Example, W25Q32 JEDEC ID:
 *     { .tx = &cmd_9f, .rx = NULL, .len = 1 }, { .tx = NULL, .rx = id, .len = 3 }
 * A write-enable command (0x06) is a separate one-segment transaction, so
 * tests can check the exact sequence WREN -> PAGE PROGRAM -> READ STATUS.
 */
typedef struct spi_dev {
    bus_status_t (*transaction)(void *ctx, const spi_seg_t *segs, size_t nseg);
    void *ctx;
} spi_dev_t;

/* -------------------------------------------------------------- time base */
/**
 * Time source for drivers (BMP180 conversion wait, flash busy polling,
 * camera reset timing). Tests use a fake clock that advances instantly.
 */
typedef struct sys_clock {
    void (*delay_ms)(void *ctx, uint32_t ms);
    uint32_t (*now_ms)(void *ctx);
    void *ctx;
} sys_clock_t;

/* ------------------------------------------------------------------- GPIO */
/**
 * Single digital line used by a driver (camera RESET / PWDN, debug marker).
 * level: 0 = low, 1 = high.
 */
typedef struct gpio_line {
    void (*write)(void *ctx, int level);
    int (*read)(void *ctx);
    void *ctx;
} gpio_line_t;

/** Human-readable name of a status for self-test output:
 *  "OK", "NACK", "TIMEOUT", "BUSY", "PARAM", "IO", "ID", "DATA". */
const char *bus_status_str(bus_status_t st);

#ifdef __cplusplus
}
#endif

#endif /* PLATFORM_BUS_H */
