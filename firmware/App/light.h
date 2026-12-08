/*
 * Camera as a light sensor (FR-08): a periodic task reads the exposure and the
 * gain the OV7670 chose and keeps their product as the latest "darkness"
 * sample. The detector (detect_light.h) never touches the bus.
 */
#ifndef APP_LIGHT_H
#define APP_LIGHT_H

#include <stdbool.h>
#include <stdint.h>

#include "ov7670.h"

/* The automatic exposure follows a change within a few frames (0.4 s each). */
#define LIGHT_PERIOD_MS 1000U

typedef struct {
    ov7670_t cam;
    uint32_t darkness; /* exposure x gain (x16) of the last good read */
    uint32_t count;    /* good reads: a consumer sees a new sample    */
    uint32_t errors;   /* failed reads                                 */
} light_sensor_t;

void light_sensor_init(light_sensor_t *l, const i2c_bus_t *bus, uint8_t addr7);

/* Task: true if a sample was read. A failed read keeps the previous one. */
bool light_sensor_read(light_sensor_t *l);

#endif /* APP_LIGHT_H */
