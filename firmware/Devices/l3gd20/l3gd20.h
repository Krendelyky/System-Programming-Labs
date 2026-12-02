/* ST L3GD20 gyroscope (GY-89 module). Full scale +-250 dps. */
#ifndef L3GD20_H
#define L3GD20_H

#include "bus.h"
#include "vec3.h"

#define L3GD20_REG_WHO_AM_I 0x0FU
#define L3GD20_WHO_AM_I     0xD4U /* the stand answers 0xD4 (L3GD20H would be 0xD7) */

typedef struct {
    const i2c_bus_t *bus;
    uint8_t addr;
    uint8_t who_am_i; /* value read during init, also kept on BUS_ERR_ID */
} l3gd20_t;

/* Checks WHO_AM_I and enables all axes. */
bus_status_t l3gd20_init(l3gd20_t *dev, const i2c_bus_t *bus, uint8_t addr7);

/* Reads WHO_AM_I only. Needs dev->bus and dev->addr. */
bus_status_t l3gd20_read_id(l3gd20_t *dev, uint8_t *id);

/* Angular rate in millidegrees per second. */
bus_status_t l3gd20_read_mdps(const l3gd20_t *dev, vec3_t *out);

/* 8.75 mdps per LSB at +-250 dps (L3GD20 datasheet, table 4). */
int32_t l3gd20_raw_to_mdps(int16_t raw);

#endif /* L3GD20_H */
