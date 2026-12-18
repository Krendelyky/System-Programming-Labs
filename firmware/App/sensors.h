/*
 * The GY-89 sensors as periodic tasks: each task reads one device and keeps the
 * latest sample. Detectors consume the samples; they never touch the bus.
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
#define SENSORS_BARO_PERIOD_MS  1000U

/* A device is given up after this many failed reads in a row: each attempt on a
 * dead bus costs a timeout that every other task has to sit through. It is then
 * probed once per recovery period. */
#define SENSORS_FAILURES_TO_LOSE   3U
#define SENSORS_RECOVERY_PERIOD_MS 1000U

typedef struct {
    lsm303d_t acc;
    l3gd20_t gyro;
    bmp180_t baro;
    bool acc_ok, gyro_ok, baro_ok; /* device initialised */
    /* LR5: the Imu AO owns the LSM303D and the L3GD20 and probes them itself;
     * sensors_recover() then looks after the barometer only. */
    bool imu_owned;
    uint8_t acc_failures, gyro_failures, baro_failures; /* in a row */
    const i2c_bus_t *bus;
    const sys_clock_t *clk;
    events_t *events; /* may be NULL: losses are not reported */
    vec3_t accel_mg, mag_mgauss, rate_mdps;
    bmp180_data_t air;
    /* Successful reads of each kind: a consumer sees whether a sample is new. */
    uint32_t accel_count, mag_count, rate_count, air_count;
    uint32_t errors; /* failed reads and initialisations */
} sensors_t;

/* Initialises whatever answers; a missing device only disables its tasks. */
void sensors_init(sensors_t *s, const i2c_bus_t *bus, const sys_clock_t *clk);

/* Forgets the barometer conversion in flight; the next period starts a new one.
 * Needed after anybody else has talked to the BMP180: its result register no
 * longer holds our measurement. */
void sensors_restart_baro(sensors_t *s);

/* Task: probes the devices that are not working, after resetting the bus
 * peripheral. True if there was something to probe. */
bool sensors_recover(sensors_t *s);

/* Tasks: true if the bus was used successfully. */
bool sensors_read_accel(sensors_t *s);
bool sensors_read_gyro(sensors_t *s);
bool sensors_read_mag(sensors_t *s);
/* The barometer converts for several milliseconds: one task starts a
 * measurement every period, another collects it without waiting. */
bool sensors_start_baro(sensors_t *s);
bool sensors_poll_baro(sensors_t *s);

/* LR4: a barometer measurement is in flight, and how long until its next step
 * can be collected (0: now). The barometer task sleeps that long. */
bool sensors_baro_busy(const sensors_t *s);
uint32_t sensors_baro_wait_ms(const sensors_t *s);

#endif /* APP_SENSORS_H */
