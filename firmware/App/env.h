/*
 * Env (LR5): the BMP180 barometer once a second (FR-04, FR-05) through
 * I2cBus. A measurement is two conversions, each started by one request and
 * collected by another; the time between them is a one-shot time event (ready),
 * not a delay, so the bus is free for Imu while the sensor converts and Env
 * keeps answering events. The period is a one-shot time event re-armed to the
 * next boundary of a 1 s grid on the kernel tick (docs/qp-design.md).
 *
 * States: active (the period) with idle, converting and lost (the BMP180 does
 * not answer: probed once a second, SENSOR_BACK when it does).
 *
 * Until the Controller AO exists (step 5 of the migration) the samples go to
 * the LR4 detectors through env_sink_t, which App/app.c provides.
 */
#ifndef APP_ENV_H
#define APP_ENV_H

#include <stdbool.h>
#include <stdint.h>

#include "bmp180.h"
#include "qpc.h"

#define ENV_PERIOD_MS 1000U /* one measurement */
#define ENV_RETRY_MS  1000U /* probe of a lost BMP180 */

typedef enum {
    ENV_START = 0,  /* the exchange that starts a measurement ("baro" row) */
    ENV_COLLECT,    /* the exchanges that collect a conversion ("baro_poll" row) */
    ENV_BUS_WAIT,   /* from I2C_REQ to I2C_DONE ("i2c_wait" row) */
    ENV_KIND_COUNT
} env_kind_t;

/* Where the work of Env goes, called from the Env task only. */
typedef struct {
    /* A period started at start_us (missed: periods gone since the last one). */
    void (*started)(void *ctx, uint64_t start_us, uint32_t missed);
    /* An exchange of kind did work and took spent_us (ENV_BUS_WAIT: the time
     * from I2C_REQ to I2C_DONE). */
    void (*spent)(void *ctx, env_kind_t kind, uint32_t spent_us);
    /* A complete measurement. */
    void (*sample)(void *ctx, const bmp180_data_t *air);
    /* The BMP180 was given up (lost) or answers again. */
    void (*sensor)(void *ctx, uint8_t addr7, bool lost);
    void *ctx;
} env_sink_t;

extern QActive * const AO_Env;

/** Constructor: call once before QActive_start(). bus is the I2cBus AO. */
void Env_ctor(QActive *bus, const env_sink_t *sink);

/**
 * Somebody else talked to the BMP180 (the self-test command): its result
 * register no longer holds our measurement. Env drops the one in flight; the
 * next period starts a new one. Does nothing while Env is not running.
 */
void env_restart(void);

#endif /* APP_ENV_H */
