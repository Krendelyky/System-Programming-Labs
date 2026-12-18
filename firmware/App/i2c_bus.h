/*
 * I2cBus (LR5): the one owner of I2C1. Every exchange with the GY-89 goes
 * through it: a client posts I2C_REQ with the operation and replyTo, and gets
 * I2C_DONE with the status and the data. Requests are served one per RTC step,
 * in the order they came, so no mutex is needed. The owner runs above all its
 * clients (docs/qp-design.md): a request is served as soon as it arrives.
 *
 * After I2C_BUS_FAILURES failed exchanges in a row the bus goes to fault: it
 * resets the I2C peripheral and answers every request at once with
 * BUS_ERR_BUSY, so nobody waits for a dead bus, then serves again.
 *
 * LR5 step 6: the bus starts in starting. I2C_START (StartEvt) runs the
 * start-up hook of the product in one step: camera reset, bus release, scan,
 * the I2C part of the self-test. The result goes back as I2C_READY (ReadyEvt)
 * and the bus serves from then on. Without a hook (host tests) it serves at
 * once.
 */
#ifndef APP_I2C_BUS_H
#define APP_I2C_BUS_H

#include <stdbool.h>
#include <stdint.h>

#include "bmp180.h"
#include "bus.h"
#include "l3gd20.h"
#include "lsm303d.h"
#include "ov7670.h"
#include "qpc.h"
#include "selftest.h"
#include "vec3.h"

#define I2C_BUS_FAILURES   3U  /* failed exchanges in a row before fault */
#define I2C_BUS_RECOVER_MS 10U /* time in fault after the reset */

typedef enum {
    I2C_BUS_ACC_INIT = 0, /* LSM303D: ID check and configuration */
    I2C_BUS_GYRO_INIT,    /* L3GD20: ID check and configuration  */
    I2C_BUS_ACCEL,        /* LSM303D accelerometer, mg, only a new sample */
    I2C_BUS_MAG,          /* LSM303D magnetometer, mgauss              */
    I2C_BUS_GYRO,         /* L3GD20 angular rate, mdps                 */
    I2C_BUS_BARO_INIT,    /* BMP180: ID check, calibration, 8 samples  */
    I2C_BUS_BARO_START,   /* BMP180: start the temperature conversion  */
    I2C_BUS_BARO_COLLECT, /* BMP180: collect the finished step         */
    I2C_BUS_CAM_EXPOSURE, /* OV7670 (SCCB): exposure and gain, FR-08    */
    I2C_BUS_OP_COUNT
} i2c_bus_op_t;

typedef struct {
    QEvt super;
    QActive *reply_to;
    uint8_t op;      /* i2c_bus_op_t */
    uint64_t req_us; /* when the client posted it; echoed in the reply */
} I2cReqEvt;

typedef struct {
    QEvt super;
    uint8_t op;     /* i2c_bus_op_t of the request */
    uint8_t status; /* bus_status_t */
    bool fresh;     /* I2C_BUS_ACCEL: the sample is new */
    vec3_t v;       /* the sample of a read */
    bool done;      /* I2C_BUS_BARO_COLLECT: the measurement is complete, air is valid */
    uint32_t wait_ms; /* BMP180: time until the next collect can succeed (0: now) */
    bmp180_data_t air;
    uint32_t darkness; /* I2C_BUS_CAM_EXPOSURE: exposure x gain (x16) */
    uint32_t bus_us; /* time of the exchange itself */
    uint64_t req_us; /* copied from the request */
} I2cDoneEvt;

extern QActive * const AO_I2cBus;

/* The start-up of the bus; it adds its self-test checks to c. */
typedef struct {
    void (*run)(void *ctx, selftest_count_t *c);
    void *ctx;
} i2c_bus_startup_t;

/** Constructor: call once before QActive_start(). bus is I2C1 with the GY-89;
 *  startup NULL: no start-up, the bus serves at once. */
void I2cBus_ctor(const i2c_bus_t *bus, const i2c_bus_startup_t *startup);

#endif /* APP_I2C_BUS_H */
