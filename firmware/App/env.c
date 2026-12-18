/*
 * Env AO. States: starting (waits for the start-up of the product) and the
 * superstate active with idle (waits for the period), converting (a request or
 * a conversion in flight) and lost (the BMP180 does not answer). active owns
 * the period, so a tick in converting or lost still moves the grid.
 */
#include "env.h"

#include "board.h"
#include "i2c_bus.h"
#include "sensors.h"
#include "signals.h"

typedef struct {
    QActive super;
    QTimeEvt tick;  /* one-shot, to the next boundary of the 1 s grid */
    QTimeEvt ready; /* one-shot, the running conversion is done */
    QTimeEvt retry; /* one-shot, probe of a lost BMP180 */
    QActive *bus;
    const env_meter_t *meter;
    uint32_t period; /* in kernel ticks */
    uint32_t due;    /* next boundary of the grid */
    uint8_t failures; /* failed exchanges in a row */
    bool reported;    /* the first init is over: later changes are events */
} Env;

static Env l_env;

QActive * const AO_Env = &l_env.super;

static QState Env_initial(Env * const me, void const * const par);
static QState Env_starting(Env * const me, QEvt const * const e);
static QState Env_active(Env * const me, QEvt const * const e);
static QState Env_idle(Env * const me, QEvt const * const e);
static QState Env_converting(Env * const me, QEvt const * const e);
static QState Env_lost(Env * const me, QEvt const * const e);

void Env_ctor(QActive *bus, const env_meter_t *meter)
{
    Env * const me = &l_env;
    QActive_ctor(&me->super, Q_STATE_CAST(&Env_initial));
    QTimeEvt_ctorX(&me->tick, &me->super, ENV_TICK_SIG, 0U);
    QTimeEvt_ctorX(&me->ready, &me->super, ENV_READY_SIG, 0U);
    QTimeEvt_ctorX(&me->retry, &me->super, ENV_RETRY_SIG, 0U);
    me->bus = bus;
    me->meter = meter;
    me->failures = 0U;
    me->reported = false;
}

static QState Env_initial(Env * const me, void const * const par)
{
    Q_UNUSED_PAR(par);
    me->period = board_ms_to_ticks(ENV_PERIOD_MS);
    return Q_TRAN(&Env_starting);
}

void env_restart(void)
{
    static const QEvt restart = QEVT_INITIALIZER(ENV_RESTART_SIG);
    if (l_env.super.prio != 0U) { /* started */
        QACTIVE_POST(AO_Env, &restart, (void *)0);
    }
}

static void request(Env * const me, uint8_t op)
{
    I2cReqEvt * const r = Q_NEW(I2cReqEvt, I2C_REQ_SIG);
    r->reply_to = &me->super;
    r->op = op;
    r->req_us = board_micros();
    QACTIVE_POST(me->bus, &r->super, &me->super);
}

static void publish_sample(Env * const me, const bmp180_data_t *air)
{
    Q_UNUSED_PAR(me); /* the sender matters only with the Q_SPY trace */
    EnvSampleEvt * const e = Q_NEW(EnvSampleEvt, ENV_SAMPLE_SIG);
    e->t_us = board_micros();
    e->air = *air;
    QACTIVE_PUBLISH(&e->super, &me->super);
}

static void publish_sensor(Env * const me, QSignal sig)
{
    Q_UNUSED_PAR(me);
    SensorEvt * const e = Q_NEW(SensorEvt, sig);
    e->t_us = board_micros();
    e->addr7 = BOARD_ADDR_BMP180;
    QACTIVE_PUBLISH(&e->super, &me->super);
}

/* The conversion needs wait_ms more; a time event of 0 ticks is not allowed. */
static void arm_ready(Env * const me, uint32_t wait_ms)
{
    const uint32_t ticks = board_ms_to_ticks(wait_ms);
    QTimeEvt_armX(&me->ready, ticks != 0U ? ticks : 1U, 0U);
}

/* The period: moves the grid to the next boundary and tells the product how
 * many periods were skipped. True if this tick starts a period. */
static bool on_tick(Env * const me)
{
    const uint64_t start_us = board_micros();
    const uint32_t now = board_ticks();
    if ((int32_t)(now - me->due) < 0) {
        QTimeEvt_armX(&me->tick, me->due - now, 0U);
        return false; /* early: cannot happen with the one-shot on the grid */
    }
    const uint32_t late = (now - me->due) / me->period;
    me->due += (late + 1U) * me->period;
    QTimeEvt_armX(&me->tick, me->due - now, 0U);
    me->meter->started(me->meter->ctx, start_us, late);
    return true;
}

/* Waits for the start-up (self-test, sensors_init) to finish: until then the
 * bus belongs to it. */
static QState Env_starting(Env * const me, QEvt const * const e)
{
    switch (e->sig) {
    case ENV_START_SIG:
        request(me, I2C_BUS_BARO_INIT);
        return Q_TRAN(&Env_lost); /* until the init is answered */
    default:
        return Q_SUPER(&QHsm_top);
    }
}

static QState Env_active(Env * const me, QEvt const * const e)
{
    switch (e->sig) {
    case Q_ENTRY_SIG:
        me->due = board_ticks() + me->period;
        QTimeEvt_armX(&me->tick, me->period, 0U);
        return Q_HANDLED();
    case Q_EXIT_SIG:
        (void)QTimeEvt_disarm(&me->tick);
        return Q_HANDLED();
    case ENV_TICK_SIG:
        (void)on_tick(me);
        return Q_HANDLED();
    default:
        return Q_SUPER(&QHsm_top);
    }
}

static QState Env_idle(Env * const me, QEvt const * const e)
{
    switch (e->sig) {
    case ENV_TICK_SIG:
        if (on_tick(me)) {
            request(me, I2C_BUS_BARO_START);
            return Q_TRAN(&Env_converting);
        }
        return Q_HANDLED();
    default:
        return Q_SUPER(&Env_active); /* ENV_RESTART, late replies: nothing to do */
    }
}

/* A failed exchange aborts the measurement; after SENSORS_FAILURES_TO_LOSE in a
 * row the BMP180 is given up, as in LR4. */
static QState failed(Env * const me)
{
    if (++me->failures >= SENSORS_FAILURES_TO_LOSE) {
        me->failures = 0U;
        publish_sensor(me, SENSOR_LOST_SIG);
        return Q_TRAN(&Env_lost);
    }
    return Q_TRAN(&Env_idle);
}

static QState Env_converting(Env * const me, QEvt const * const e)
{
    switch (e->sig) {
    case Q_EXIT_SIG:
        (void)QTimeEvt_disarm(&me->ready);
        return Q_HANDLED();
    case ENV_READY_SIG:
        request(me, I2C_BUS_BARO_COLLECT);
        return Q_HANDLED();
    case ENV_RESTART_SIG:
        return Q_TRAN(&Env_idle);
    case I2C_DONE_SIG: {
        I2cDoneEvt const * const d = Q_EVT_CAST(I2cDoneEvt);
        me->meter->spent(me->meter->ctx, ENV_BUS_WAIT, (uint32_t)(board_micros() - d->req_us));
        if (d->status != BUS_OK) {
            return failed(me);
        }
        if (d->op == I2C_BUS_BARO_START) {
            me->meter->spent(me->meter->ctx, ENV_START, d->bus_us);
            arm_ready(me, d->wait_ms);
            return Q_HANDLED();
        }
        me->meter->spent(me->meter->ctx, ENV_COLLECT, d->bus_us);
        if (!d->done) { /* the temperature is in, the pressure conversion runs */
            arm_ready(me, d->wait_ms);
            return Q_HANDLED();
        }
        me->failures = 0U;
        publish_sample(me, &d->air);
        return Q_TRAN(&Env_idle);
    }
    default:
        return Q_SUPER(&Env_active);
    }
}

/* The BMP180 does not answer: nothing is measured until a probe finds it. */
static QState Env_lost(Env * const me, QEvt const * const e)
{
    switch (e->sig) {
    case Q_ENTRY_SIG:
        QTimeEvt_armX(&me->retry, board_ms_to_ticks(ENV_RETRY_MS), 0U);
        return Q_HANDLED();
    case Q_EXIT_SIG:
        (void)QTimeEvt_disarm(&me->retry);
        return Q_HANDLED();
    case ENV_RETRY_SIG:
        request(me, I2C_BUS_BARO_INIT);
        QTimeEvt_armX(&me->retry, board_ms_to_ticks(ENV_RETRY_MS), 0U);
        return Q_HANDLED();
    case I2C_DONE_SIG: {
        I2cDoneEvt const * const d = Q_EVT_CAST(I2cDoneEvt);
        me->meter->spent(me->meter->ctx, ENV_BUS_WAIT, (uint32_t)(board_micros() - d->req_us));
        const bool first = !me->reported;
        me->reported = true; /* a device missing at boot: no event, as in LR4 */
        if (d->op != I2C_BUS_BARO_INIT || d->status != BUS_OK) {
            return Q_HANDLED();
        }
        me->failures = 0U;
        if (!first) {
            publish_sensor(me, SENSOR_BACK_SIG);
        }
        return Q_TRAN(&Env_idle);
    }
    default:
        return Q_SUPER(&Env_active);
    }
}
