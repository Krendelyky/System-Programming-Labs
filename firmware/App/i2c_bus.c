/*
 * I2cBus AO: two states. serving runs each request as one exchange of a
 * driver; fault resets the bus and answers at once until the recover time
 * event. Only the QP API and the board are used here.
 */
#include "i2c_bus.h"

#include "board.h"
#include "signals.h"

typedef struct {
    QActive super;
    QTimeEvt recover;
    const i2c_bus_t *bus;
    lsm303d_t acc;
    l3gd20_t gyro;
    uint8_t failures; /* failed exchanges in a row */
} I2cBus;

static I2cBus l_bus;

QActive * const AO_I2cBus = &l_bus.super;

static QState I2cBus_initial(I2cBus * const me, void const * const par);
static QState I2cBus_serving(I2cBus * const me, QEvt const * const e);
static QState I2cBus_fault(I2cBus * const me, QEvt const * const e);

void I2cBus_ctor(const i2c_bus_t *bus)
{
    I2cBus * const me = &l_bus;
    QActive_ctor(&me->super, Q_STATE_CAST(&I2cBus_initial));
    QTimeEvt_ctorX(&me->recover, &me->super, I2C_RECOVER_SIG, 0U);
    me->bus = bus;
    me->failures = 0U;
}

static QState I2cBus_initial(I2cBus * const me, void const * const par)
{
    Q_UNUSED_PAR(par);
    Q_UNUSED_PAR(me);
    return Q_TRAN(&I2cBus_serving);
}

/* One exchange of a driver: the RTC step of the owner (≈ 0.9 ms at 100 kHz). */
static bus_status_t exchange(I2cBus * const me, uint8_t op, I2cDoneEvt * const d)
{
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
    d->v = (vec3_t){ 0, 0, 0 };
    return d;
}

static QState I2cBus_serving(I2cBus * const me, QEvt const * const e)
{
    switch (e->sig) {
    case I2C_REQ_SIG: {
        I2cReqEvt const * const r = Q_EVT_CAST(I2cReqEvt);
        I2cDoneEvt * const d = new_done();
        const uint64_t start = board_micros();
        const bus_status_t st = exchange(me, r->op, d);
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
        reply(me, Q_EVT_CAST(I2cReqEvt), BUS_ERR_BUSY, 0U, new_done());
        return Q_HANDLED();
    case I2C_RECOVER_SIG:
        return Q_TRAN(&I2cBus_serving);
    default:
        return Q_SUPER(&QHsm_top);
    }
}
