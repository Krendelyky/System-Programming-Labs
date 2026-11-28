/* Three-axis sample shared by the motion sensors. */
#ifndef VEC3_H
#define VEC3_H

#include <stdint.h>

typedef struct {
    int32_t x, y, z;
} vec3_t;

/* Little-endian two's complement register pair. */
static inline int16_t le16s(const uint8_t *p)
{
    return (int16_t)(uint16_t)(((uint16_t)p[1] << 8) | p[0]);
}

/* raw * num / den, rounded to nearest, halves away from zero. den > 0. */
static inline int32_t scale_round(int32_t raw, int32_t num, int32_t den)
{
    int32_t v = raw * num;
    return (v >= 0 ? v + den / 2 : v - den / 2) / den;
}

#endif /* VEC3_H */
