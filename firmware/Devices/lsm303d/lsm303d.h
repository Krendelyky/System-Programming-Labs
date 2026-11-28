/* ST LSM303D accelerometer and magnetometer (GY-89 module). +-2 g, +-2 gauss. */
#ifndef LSM303D_H
#define LSM303D_H

#include "bus.h"
#include "vec3.h"

#define LSM303D_I2C_ADDR 0x1DU /* SA0 high; 0x1E when SA0 is low */
#define LSM303D_WHO_AM_I 0x49U

typedef struct {
    const i2c_bus_t *i2c;
    uint8_t addr;
    uint8_t who_am_i;
} lsm303d_t;

/* Checks WHO_AM_I and starts continuous conversion on both sensors. */
dev_status_t lsm303d_init(lsm303d_t *dev, const i2c_bus_t *i2c, uint8_t addr);

/* Acceleration in milli-g. */
dev_status_t lsm303d_read_accel_mg(const lsm303d_t *dev, vec3_t *out);

/* Magnetic field in milligauss. */
dev_status_t lsm303d_read_mag_mgauss(const lsm303d_t *dev, vec3_t *out);

/* 0.061 mg per LSB. */
int32_t lsm303d_raw_to_mg(int16_t raw);

/* 0.080 mgauss per LSB. */
int32_t lsm303d_raw_to_mgauss(int16_t raw);

#endif /* LSM303D_H */
