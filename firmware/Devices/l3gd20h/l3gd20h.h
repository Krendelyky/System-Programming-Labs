/* ST L3GD20H / L3GD20 gyroscope (GY-89 module). Full scale +-245 dps. */
#ifndef L3GD20H_H
#define L3GD20H_H

#include "bus.h"
#include "vec3.h"

#define L3GD20H_I2C_ADDR   0x6BU /* SA0 high; 0x6A when SA0 is low */
#define L3GD20H_WHO_AM_I   0xD7U
#define L3GD20_WHO_AM_I    0xD4U /* older part found on some modules */

typedef struct {
    const i2c_bus_t *i2c;
    uint8_t addr;
    uint8_t who_am_i;
} l3gd20h_t;

/* Checks WHO_AM_I and enables all axes. */
dev_status_t l3gd20h_init(l3gd20h_t *dev, const i2c_bus_t *i2c, uint8_t addr);

/* Angular rate in millidegrees per second. */
dev_status_t l3gd20h_read_mdps(const l3gd20h_t *dev, vec3_t *out);

/* 8.75 mdps per LSB at +-245 dps. */
int32_t l3gd20h_raw_to_mdps(int16_t raw);

#endif /* L3GD20H_H */
