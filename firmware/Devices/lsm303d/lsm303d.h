/* ST LSM303D accelerometer and magnetometer (GY-89 module). +-8 g, +-2 gauss. */
#ifndef LSM303D_H
#define LSM303D_H

#include <stdbool.h>

#include "bus.h"
#include "vec3.h"

#define LSM303D_REG_WHO_AM_I 0x0FU
#define LSM303D_WHO_AM_I     0x49U

typedef struct {
    const i2c_bus_t *bus;
    uint8_t addr;
    uint8_t who_am_i; /* value read during init, also kept on BUS_ERR_ID */
} lsm303d_t;

/*
 * Checks WHO_AM_I, starts continuous conversion on both sensors and reads both
 * outputs once. With block data update the chip keeps a sample latched until
 * it is read completely; after an MCU reset that may be a stale value from
 * before (seen on the stand: 5988 mg on every axis, a false shock at boot).
 */
bus_status_t lsm303d_init(lsm303d_t *dev, const i2c_bus_t *bus, uint8_t addr7);

/* Reads WHO_AM_I only. Needs dev->bus and dev->addr. */
bus_status_t lsm303d_read_id(lsm303d_t *dev, uint8_t *id);

/* Acceleration in milli-g, whatever the output registers hold. */
bus_status_t lsm303d_read_accel_mg(const lsm303d_t *dev, vec3_t *out);

/*
 * Status and acceleration in one read. *fresh = true and *out filled only if
 * the chip has converted a new sample since the last read (STATUS_A ZYXDA);
 * otherwise *out is left alone. Use this for periodic sampling.
 */
bus_status_t lsm303d_read_new_accel_mg(const lsm303d_t *dev, vec3_t *out, bool *fresh);

/* Magnetic field in milligauss. */
bus_status_t lsm303d_read_mag_mgauss(const lsm303d_t *dev, vec3_t *out);

/* 0.244 mg per LSB at +-8 g. */
int32_t lsm303d_raw_to_mg(int16_t raw);

/* 0.080 mgauss per LSB. */
int32_t lsm303d_raw_to_mgauss(int16_t raw);

#endif /* LSM303D_H */
