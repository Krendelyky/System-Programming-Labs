/*
 * The GY-89 sensors as the detectors see them: the latest sample of each device
 * and a count that tells a new one. LR5: the Imu and Env AOs read the devices
 * through I2cBus and publish the samples; the Controller keeps its own copy of
 * this structure for the detectors. The sensors_read_* functions of LR4 stay
 * for the host tests of the table.
 */
#ifndef APP_SENSORS_H
#define APP_SENSORS_H

#include <stdbool.h>

#include "bmp180.h"
#include "events.h"
#include "l3gd20.h"
#include "lsm303d.h"

/* Task periods (docs/lab3-plan.md); magnetometer follows its 6.25 Hz data rate. */
#define SENSORS_ACCEL_PERIOD_MS 10U
#define SENSORS_GYRO_PERIOD_MS  10U
#define SENSORS_MAG_PERIOD_MS   160U

/* A device is given up after this many failed reads in a row: each attempt on a
 * dead bus costs a timeout that every other task has to sit through. It is then
 * probed once a second (Imu, Env). */
#define SENSORS_FAILURES_TO_LOSE 3U

typedef struct {
    lsm303d_t acc;
    l3gd20_t gyro;
    bool acc_ok, gyro_ok; /* device initialised */
    uint8_t acc_failures, gyro_failures; /* in a row */
    const i2c_bus_t *bus;
    const sys_clock_t *clk;
    events_t *events; /* may be NULL: losses are not reported */
    vec3_t accel_mg, mag_mgauss, rate_mdps;
    bmp180_data_t air; /* LR5: the last measurement of the Env AO */
    /* Successful reads of each kind: a consumer sees whether a sample is new. */
    uint32_t accel_count, mag_count, rate_count, air_count;
    uint32_t errors; /* failed reads and initialisations */
} sensors_t;

/* Initialises the LSM303D and the L3GD20; a missing device only disables its reads. */
void sensors_init(sensors_t *s, const i2c_bus_t *bus, const sys_clock_t *clk);

/* Tasks: true if the bus was used successfully. */
bool sensors_read_accel(sensors_t *s);
bool sensors_read_gyro(sensors_t *s);
bool sensors_read_mag(sensors_t *s);
#endif /* APP_SENSORS_H */
