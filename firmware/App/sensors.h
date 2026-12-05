/*
 * The GY-89 sensors as periodic tasks: each task reads one device and keeps the
 * latest sample. Detectors consume the samples; they never touch the bus.
 */
#ifndef APP_SENSORS_H
#define APP_SENSORS_H

#include <stdbool.h>

#include "bmp180.h"
#include "l3gd20.h"
#include "lsm303d.h"

/* Task periods (docs/lab3-plan.md); magnetometer follows its 6.25 Hz data rate. */
#define SENSORS_ACCEL_PERIOD_MS 10U
#define SENSORS_GYRO_PERIOD_MS  10U
#define SENSORS_MAG_PERIOD_MS   160U
#define SENSORS_BARO_PERIOD_MS  1000U

typedef struct {
    lsm303d_t acc;
    l3gd20_t gyro;
    bmp180_t baro;
    bool acc_ok, gyro_ok, baro_ok; /* device initialised */
    vec3_t accel_mg, mag_mgauss, rate_mdps;
    bmp180_data_t air;
    /* Successful reads of each kind: a consumer sees whether a sample is new. */
    uint32_t accel_count, mag_count, rate_count, air_count;
    uint32_t errors; /* failed reads and initialisations */
} sensors_t;

/* Initialises whatever answers; a missing device only disables its tasks. */
void sensors_init(sensors_t *s, const i2c_bus_t *bus, const sys_clock_t *clk);

/* Tasks: true if the bus was used successfully. */
bool sensors_read_accel(sensors_t *s);
bool sensors_read_gyro(sensors_t *s);
bool sensors_read_mag(sensors_t *s);
/* The barometer converts for several milliseconds: one task starts a
 * measurement every period, another collects it without waiting. */
bool sensors_start_baro(sensors_t *s);
bool sensors_poll_baro(sensors_t *s);

#endif /* APP_SENSORS_H */
