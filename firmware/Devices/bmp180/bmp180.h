/* Bosch BMP180 pressure and temperature sensor (BST-BMP180-DS000). */
#ifndef BMP180_H
#define BMP180_H

#include "bus.h"

#define BMP180_REG_ID  0xD0U
#define BMP180_CHIP_ID 0x55U

/* Oversampling setting. */
typedef enum {
    BMP180_OSS_SINGLE = 0,
    BMP180_OSS_2 = 1,
    BMP180_OSS_4 = 2,
    BMP180_OSS_8 = 3
} bmp180_oss_t;

typedef struct {
    int16_t ac1, ac2, ac3;
    uint16_t ac4, ac5, ac6;
    int16_t b1, b2, mb, mc, md;
} bmp180_calib_t;

typedef struct {
    const i2c_bus_t *bus;
    uint8_t addr;
    const sys_clock_t *clk;
    bmp180_oss_t oss;   /* BMP180_OSS_SINGLE after init, may be changed later */
    uint8_t chip_id;    /* value read during init, also kept on BUS_ERR_ID */
    bmp180_calib_t calib;
} bmp180_t;

typedef struct {
    int32_t temperature_dc; /* 0.1 degC */
    int32_t pressure_pa;    /* Pa */
} bmp180_data_t;

/* Checks the chip ID and reads the factory calibration. */
bus_status_t bmp180_init(bmp180_t *dev, const i2c_bus_t *bus, uint8_t addr7,
                         const sys_clock_t *clk);

/* Reads the ID register only. Needs dev->bus and dev->addr. */
bus_status_t bmp180_read_id(bmp180_t *dev, uint8_t *id);

/* Runs one temperature and one pressure conversion. */
bus_status_t bmp180_measure(bmp180_t *dev, bmp180_data_t *out);

/* Pure datasheet compensation of raw values ut and up (section 3.5). */
bus_status_t bmp180_compensate(const bmp180_calib_t *calib, bmp180_oss_t oss, int32_t ut,
                               int32_t up, bmp180_data_t *out);

#endif /* BMP180_H */
