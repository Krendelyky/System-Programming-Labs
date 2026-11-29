/*
 * Helpers shared by the sensor drivers. No bus access, no hardware knowledge:
 * only byte order and integer scaling. Devices/common/ is the one Devices/
 * directory that other drivers may include (docs/contracts.md, section 1).
 */
#ifndef DEVICES_VEC3_H
#define DEVICES_VEC3_H

#include <stdint.h>

/* Three-axis sample of the motion sensors, already in physical units. */
typedef struct {
    int32_t x, y, z;
} vec3_t;

/* Little-endian two's complement register pair (ST sensors, OUT_X_L first). */
static inline int16_t le16s(const uint8_t *p)
{
    return (int16_t)(uint16_t)(((uint16_t)p[1] << 8) | p[0]);
}

/* Big-endian unsigned register pair (BMP180, MSB first). */
static inline uint16_t be16(const uint8_t *p)
{
    return (uint16_t)(((uint16_t)p[0] << 8) | p[1]);
}

/* raw * num / den, rounded to nearest, halves away from zero. den > 0. */
static inline int32_t scale_round(int32_t raw, int32_t num, int32_t den)
{
    int32_t v = raw * num;
    return (v >= 0 ? v + den / 2 : v - den / 2) / den;
}

#endif /* DEVICES_VEC3_H */
