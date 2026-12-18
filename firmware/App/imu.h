/*
 * Imu (LR5): accelerometer and gyro every 10 ms, magnetometer every 160 ms
 * (FR-01..03), through I2cBus. The period is a one-shot time event re-armed in
 * every TICK to the next boundary of a 10 ms grid on the kernel tick: while the
 * camera holds the scheduler (0.39 s) the tick hook keeps counting, and a
 * periodic event would fill the queue with ~39 TICKs (docs/qp-design.md). The
 * periods that passed without a run are counted as missed, as in LR4.
 *
 * A device is given up after SENSORS_FAILURES_TO_LOSE failed reads in a row
 * (SENSOR_LOST) and probed again once a second (SENSOR_BACK).
 *
 * Until the Controller AO exists (step 5 of the migration) the samples go to
 * the LR4 detectors through imu_sink_t, which App/app.c provides.
 */
#ifndef APP_IMU_H
#define APP_IMU_H

#include <stdbool.h>
#include <stdint.h>

#include "qpc.h"
#include "vec3.h"

#define IMU_PERIOD_MS     10U   /* accel and gyro */
#define IMU_MAG_PERIOD_MS 160U  /* magnetometer, its 6.25 Hz data rate */
#define IMU_RETRY_MS      1000U /* probe of a lost device */

typedef enum { IMU_ACCEL = 0, IMU_GYRO, IMU_MAG, IMU_BUS_WAIT, IMU_KIND_COUNT } imu_kind_t;

/* Where the work of Imu goes, called from the Imu task only. */
typedef struct {
    /* A period of kind started at start_us (missed: periods gone since the last
     * one); ran is false if the device is lost and nothing was read. */
    void (*started)(void *ctx, imu_kind_t kind, uint64_t start_us, uint32_t missed, bool ran);
    /* The read of kind did work and took spent_us (IMU_BUS_WAIT: the time from
     * I2C_REQ to I2C_DONE). */
    void (*spent)(void *ctx, imu_kind_t kind, uint32_t spent_us);
    /* A new sample. */
    void (*sample)(void *ctx, imu_kind_t kind, const vec3_t *v);
    /* All reads of one period are back: the detectors may run. */
    void (*cycle)(void *ctx);
    /* A device was given up (lost) or answers again. */
    void (*sensor)(void *ctx, uint8_t addr7, bool lost);
    void *ctx;
} imu_sink_t;

extern QActive * const AO_Imu;

/** Constructor: call once before QActive_start(). bus is the I2cBus AO. */
void Imu_ctor(QActive *bus, const imu_sink_t *sink);

#endif /* APP_IMU_H */
