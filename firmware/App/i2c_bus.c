/*
 * I2cBus AO: starting runs the start-up of the bus (the hook of the product),
 * serving runs each request as one exchange of a driver; fault resets the bus
 * and answers at once until the recover time event. Only the QP API and the
 * board are used here.
 */
#include "i2c_bus.h"

#include <stdio.h>
#include <string.h>

#include "board.h"
#include "experiments.h"
#include "console.h"
#include "env.h"
#include "journal_ao.h"
#include "signals.h"

typedef struct {
    QActive super;
    QTimeEvt recover;
    QTimeEvt resend; /* one-shot: a reply line found no room in the Console */
    const i2c_bus_t *bus;
    lsm303d_t acc;
    l3gd20_t gyro;
    bmp180_t baro;
    ov7670_t cam;
    uint8_t failures; /* failed exchanges in a row */
    const i2c_bus_startup_t *startup;
    /* The reply of a console command, sent one line per PRINT_NEXT. */
    char reply[I2C_BUS_REPLY_LINES][I2C_BUS_LINE_MAX];
    uint8_t reply_count, reply_next;
    bool selftest;            /* the reply is the I2C part of selftest */
    selftest_count_t counts;  /* its checks, for the Journal */
} I2cBus;

static I2cBus l_bus;

QActive * const AO_I2cBus = &l_bus.super;

static QState I2cBus_initial(I2cBus * const me, void const * const par);
static QState I2cBus_starting(I2cBus * const me, QEvt const * const e);
static QState I2cBus_serving(I2cBus * const me, QEvt const * const e);
static QState I2cBus_fault(I2cBus * const me, QEvt const * const e);

void I2cBus_ctor(const i2c_bus_t *bus, const i2c_bus_startup_t *startup)
{
    I2cBus * const me = &l_bus;
    QActive_ctor(&me->super, Q_STATE_CAST(&I2cBus_initial));
    QTimeEvt_ctorX(&me->recover, &me->super, I2C_RECOVER_SIG, 0U);
    QTimeEvt_ctorX(&me->resend, &me->super, I2C_RESEND_SIG, 0U);
    me->bus = bus;
    me->cam = (ov7670_t){ .bus = bus, .addr = BOARD_ADDR_OV7670 };
    me->failures = 0U;
    me->startup = startup;
    me->reply_count = 0U;
    me->reply_next = 0U;
    me->selftest = false;
}

/* ------------------------------------------------- console commands */
/* After the I2C part of selftest: the w25q32 line and the summary come from
 * the Journal, the owner of the flash; the self-test measured the BMP180 too,
 * so the Env forgets its measurement. */
static void selftest_rest(const selftest_count_t *c)
{
    char counts[24];
    (void)snprintf(counts, sizeof counts, "%u %u", c->pass, c->fail);
    if (!journal_command(FLASH_CMD_SELFTEST, counts)) {
        console_print("journal busy, command dropped");
    }
    env_restart();
}

static void print_now(void *ctx, const char *line)
{
    (void)ctx;
    console_print(line);
}

bool i2c_bus_command(i2c_cmd_op_t op, uint8_t arg)
{
    if (l_bus.super.prio == 0U) {
        /* The I2cBus does not run (host tests): the caller owns the bus. */
        selftest_count_t c = { 0U, 0U };
        i2c_cmd_run(board_i2c_sensors(), op, arg, &c, print_now, NULL);
        if (op == I2C_CMD_SELFTEST) {
            selftest_rest(&c);
        }
        return true;
    }
    I2cCmdEvt *e = Q_NEW_X(I2cCmdEvt, 1U, I2C_CMD_SIG);
    if (e == NULL) {
        return false;
    }
    e->op = (uint8_t)op;
    e->arg = arg;
    return QACTIVE_POST_X(AO_I2cBus, &e->super, 1U, NULL);
}

/* Keeps one reply line; past I2C_BUS_REPLY_LINES the rest is dropped. */
static void keep_line(void *ctx, const char *line)
{
    I2cBus * const me = ctx;
    if (me->reply_count < I2C_BUS_REPLY_LINES) {
        (void)snprintf(me->reply[me->reply_count], I2C_BUS_LINE_MAX, "%s", line);
        me->reply_count++;
    }
}

static bool answering(I2cBus const * const me)
{
    return me->reply_next < me->reply_count;
}

/* The next reply line to the Console, with a credit; after the last one the
 * self-test goes on in the Journal. A line that cannot be posted is tried
 * again after I2C_BUS_RESEND_MS. */
static void send_line(I2cBus * const me)
{
    if (!answering(me)) {
        if (me->selftest) {
            me->selftest = false;
            selftest_rest(&me->counts);
        }
        return;
    }
    if (console_print_to(me->reply[me->reply_next], &me->super)) {
        me->reply_next++;
    } else {
        QTimeEvt_armX(&me->resend, board_ms_to_ticks(I2C_BUS_RESEND_MS), 0U);
    }
}

/* One console command in one step: the exchanges now, the reply line by line. */
static void run_command(I2cBus * const me, I2cCmdEvt const * const c)
{
    if (answering(me)) {
        console_print("i2c busy, command dropped");
        return;
    }
    me->reply_count = 0U;
    me->reply_next = 0U;
    me->counts = (selftest_count_t){ 0U, 0U };
    me->selftest = c->op == I2C_CMD_SELFTEST;
    i2c_cmd_run(me->bus, (i2c_cmd_op_t)c->op, c->arg, &me->counts, keep_line, me);
    send_line(me);
}

static QState I2cBus_initial(I2cBus * const me, void const * const par)
{
    Q_UNUSED_PAR(par);
    return me->startup != NULL ? Q_TRAN(&I2cBus_starting) : Q_TRAN(&I2cBus_serving);
}

/* BMP180: the three exchanges of a measurement. The conversion time is not
 * waited for here: the reply tells the client how long to wait (wait_ms) and
 * the client asks again with a time event, so the bus stays free meanwhile. */
static bus_status_t baro_init(I2cBus * const me)
{
    const bus_status_t st = bmp180_init(&me->baro, me->bus, BOARD_ADDR_BMP180, board_clock());
    if (st == BUS_OK) {
        /* Eight samples per measurement: about 0.25 m of noise for the 5 m of FR-04.
         * The longer conversion costs nothing, it is not waited for. */
        me->baro.oss = BMP180_OSS_8;
    }
    return st;
}

static bus_status_t baro_step(I2cBus * const me, I2cDoneEvt * const d, bus_status_t st)
{
    d->wait_ms = st == BUS_OK ? bmp180_remaining_ms(&me->baro) : 0U;
    return st;
}

/* OV7670: the exposure and the gain its automatic exposure chose; their
 * product is the darkness of the scene (FR-08). */
static bus_status_t cam_exposure(I2cBus * const me, I2cDoneEvt * const d)
{
    ov7670_exposure_t e;
    const bus_status_t st = ov7670_read_exposure(&me->cam, &e);
    if (st == BUS_OK) {
        d->darkness = (uint32_t)e.exposure * ov7670_gain_x16(e.gain);
    }
    return st;
}

static bus_status_t baro_collect(I2cBus * const me, I2cDoneEvt * const d)
{
    return baro_step(me, d, bmp180_poll(&me->baro, &d->air, &d->done));
}

/* One exchange of a driver: the RTC step of the owner (≈ 0.9 ms at 100 kHz). */
#if defined(EXP_SENSOR_FAULT)
/* 9.3.7: the LSM303D does not answer from 20 s to 40 s after the boot, as if
 * it were unplugged (without touching the stand). */
#define FAULT_FROM_MS 20000U
#define FAULT_TO_MS   40000U

static bool sensor_fault_now(uint8_t op)
{
    static bool said_on, said_off;
    const uint64_t ms = board_micros() / 1000U;
    const bool on = ms >= FAULT_FROM_MS && ms < FAULT_TO_MS;
    if (on && !said_on) {
        said_on = true;
        console_print("EXP,sensor_fault,on");
    }
    if (ms >= FAULT_TO_MS && !said_off) {
        said_off = true;
        console_print("EXP,sensor_fault,off");
    }
    return on && (op == I2C_BUS_ACC_INIT || op == I2C_BUS_ACCEL || op == I2C_BUS_MAG);
}
#endif

static bus_status_t exchange(I2cBus * const me, uint8_t op, I2cDoneEvt * const d)
{
#if defined(EXP_SENSOR_FAULT)
    if (sensor_fault_now(op)) {
        return BUS_ERR_NACK;
    }
#endif
    switch (op) {
    case I2C_BUS_ACC_INIT:
        return lsm303d_init(&me->acc, me->bus, BOARD_ADDR_LSM303D);
    case I2C_BUS_GYRO_INIT:
        return l3gd20_init(&me->gyro, me->bus, BOARD_ADDR_L3GD20);
    case I2C_BUS_ACCEL:
        return lsm303d_read_new_accel_mg(&me->acc, &d->v, &d->fresh);
    case I2C_BUS_MAG:
        return lsm303d_read_mag_mgauss(&me->acc, &d->v);
    case I2C_BUS_GYRO:
        return l3gd20_read_mdps(&me->gyro, &d->v);
    case I2C_BUS_BARO_INIT:
        return baro_init(me);
    case I2C_BUS_BARO_START:
        return baro_step(me, d, bmp180_start(&me->baro));
    case I2C_BUS_BARO_COLLECT:
        return baro_collect(me, d);
    case I2C_BUS_CAM_EXPOSURE:
        return cam_exposure(me, d);
    default:
        return BUS_ERR_PARAM;
    }
}

static void reply(I2cBus * const me, I2cReqEvt const * const r, bus_status_t st, uint32_t bus_us,
                  I2cDoneEvt * const d)
{
    Q_UNUSED_PAR(me); /* the sender, used only with QS tracing */
    d->op = r->op;
    d->status = (uint8_t)st;
    d->bus_us = bus_us;
    d->req_us = r->req_us;
    QACTIVE_POST(r->reply_to, &d->super, &me->super);
}

static I2cDoneEvt *new_done(void)
{
    I2cDoneEvt * const d = Q_NEW(I2cDoneEvt, I2C_DONE_SIG);
    d->fresh = false;
    d->done = false;
    d->wait_ms = 0U;
    d->v = (vec3_t){ 0, 0, 0 };
    d->air = (bmp180_data_t){ 0, 0 };
    d->darkness = 0U;
    return d;
}

/* Answers a request at once with st and no exchange. */
static void refuse(I2cBus * const me, QEvt const * const e, bus_status_t st)
{
    reply(me, Q_EVT_CAST(I2cReqEvt), st, 0U, new_done());
}

/* The start-up of the product: one step that resets the camera and the bus,
 * scans it and runs the self-test of its devices (seconds; the documented
 * exception of the start, docs/qp-design.md), then I2C_READY to who asked. */
static QState I2cBus_starting(I2cBus * const me, QEvt const * const e)
{
    switch (e->sig) {
    case I2C_START_SIG: {
        selftest_count_t c = { 0U, 0U };
        me->startup->run(me->startup->ctx, &c);
        ReadyEvt * const r = Q_NEW(ReadyEvt, I2C_READY_SIG);
        r->pass = (uint16_t)c.pass;
        r->fail = (uint16_t)c.fail;
        r->boot = 0U;
        r->cfg = config_default();
        QACTIVE_POST(Q_EVT_CAST(StartEvt)->reply_to, &r->super, &me->super);
        return Q_TRAN(&I2cBus_serving);
    }
    case I2C_REQ_SIG: /* nobody asks before the start-up is over */
        refuse(me, e, BUS_ERR_BUSY);
        return Q_HANDLED();
    case I2C_CMD_SIG:
        console_print("i2c busy, command dropped");
        return Q_HANDLED();
    default:
        return Q_SUPER(&QHsm_top);
    }
}

static QState I2cBus_serving(I2cBus * const me, QEvt const * const e)
{
    switch (e->sig) {
    case I2C_REQ_SIG: {
        I2cReqEvt const * const r = Q_EVT_CAST(I2cReqEvt);
        I2cDoneEvt * const d = new_done();
        const uint64_t start = board_micros();
        const bus_status_t st = exchange(me, r->op, d);
#if defined(EXP_BLOCK_BUS)
        if (r->op == I2C_BUS_ACCEL) {
            /* 9.3.2: 5 ms waited for in the owner on every accelerometer read
             * (as if it waited for a sample): the gyro and the magnetometer of
             * the same period wait behind it. */
            exp_block_ms(5U);
        }
#endif
        reply(me, r, st, (uint32_t)(board_micros() - start), d);
        if (st == BUS_OK) {
            me->failures = 0U;
            return Q_HANDLED();
        }
        if (++me->failures >= I2C_BUS_FAILURES) {
            return Q_TRAN(&I2cBus_fault);
        }
        return Q_HANDLED();
    }
    case I2C_CMD_SIG:
        run_command(me, Q_EVT_CAST(I2cCmdEvt));
        return Q_HANDLED();
    case PRINT_NEXT_SIG:
    case I2C_RESEND_SIG:
        send_line(me);
        return Q_HANDLED();
    default:
        return Q_SUPER(&QHsm_top);
    }
}

static QState I2cBus_fault(I2cBus * const me, QEvt const * const e)
{
    switch (e->sig) {
    case Q_ENTRY_SIG:
        /* A slave may hold SDA, and the peripheral may be stuck in "busy". */
        (void)board_i2c_sensors_reset();
        me->failures = 0U;
        QTimeEvt_armX(&me->recover, board_ms_to_ticks(I2C_BUS_RECOVER_MS), 0U);
        return Q_HANDLED();
    case Q_EXIT_SIG:
        (void)QTimeEvt_disarm(&me->recover);
        return Q_HANDLED();
    case I2C_REQ_SIG: /* nobody waits for a dead bus */
        refuse(me, e, BUS_ERR_BUSY);
        return Q_HANDLED();
    case I2C_CMD_SIG:
        console_print("i2c busy, command dropped");
        return Q_HANDLED();
    case PRINT_NEXT_SIG: /* a reply started before the fault still goes out */
    case I2C_RESEND_SIG:
        send_line(me);
        return Q_HANDLED();
    case I2C_RECOVER_SIG:
        return Q_TRAN(&I2cBus_serving);
    default:
        return Q_SUPER(&QHsm_top);
    }
}
