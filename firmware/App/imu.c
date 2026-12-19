/*
 * Imu AO. States: starting (waits for the start-up of the product), and the
 * superstate active with running (at least one device reads) and lost (none).
 * active handles what both share: the 10 ms period, replies of I2cBus and the
 * probe of lost devices once a second. The period keeps going in lost, as the
 * LR4 imu task kept running without its devices: each period counts a run that
 * read nothing and the detectors still run, so STAT jitter and missed stay
 * comparable through a sensor failure.
 */
#include "imu.h"

#include "board.h"
#include "i2c_bus.h"
#include "sensors.h"
#include "signals.h"

typedef struct {
    bool ok;          /* the device reads */
    bool reported;    /* its first init is over: later changes are events */
    uint8_t failures; /* failed reads in a row */
    uint8_t addr7;
} imu_device_t;

typedef struct {
    QActive super;
    QTimeEvt tick;  /* one-shot, to the next boundary of the 10 ms grid */
    QTimeEvt retry; /* periodic, probes lost devices */
    QActive *bus;
    const imu_meter_t *meter;
    ImuSampleEvt out;            /* the readings of this period so far */
    imu_device_t acc, gyro;
    uint32_t period, mag_period; /* in kernel ticks */
    uint32_t due, mag_due;       /* next boundary of each grid */
    uint64_t start_us;           /* start of the current period */
    uint8_t outstanding;         /* reads of this period not back yet (not the probes) */
} Imu;

static Imu l_imu;

QActive * const AO_Imu = &l_imu.super;

static QState Imu_initial(Imu * const me, void const * const par);
static QState Imu_starting(Imu * const me, QEvt const * const e);
static QState Imu_active(Imu * const me, QEvt const * const e);
static QState Imu_running(Imu * const me, QEvt const * const e);
static QState Imu_lost(Imu * const me, QEvt const * const e);

void Imu_ctor(QActive *bus, const imu_meter_t *meter)
{
    Imu * const me = &l_imu;
    QActive_ctor(&me->super, Q_STATE_CAST(&Imu_initial));
    QTimeEvt_ctorX(&me->tick, &me->super, IMU_TICK_SIG, 0U);
    QTimeEvt_ctorX(&me->retry, &me->super, IMU_RETRY_SIG, 0U);
    me->bus = bus;
    me->meter = meter;
    me->acc = (imu_device_t){ .addr7 = BOARD_ADDR_LSM303D };
    me->gyro = (imu_device_t){ .addr7 = BOARD_ADDR_L3GD20 };
    me->outstanding = 0U;
    me->out.have = 0U;
}

static QState Imu_initial(Imu * const me, void const * const par)
{
    Q_UNUSED_PAR(par);
    me->period = board_ms_to_ticks(IMU_PERIOD_MS);
    me->mag_period = board_ms_to_ticks(IMU_MAG_PERIOD_MS);
    return Q_TRAN(&Imu_starting);
}

static bool is_probe(uint8_t op)
{
    return op == I2C_BUS_ACC_INIT || op == I2C_BUS_GYRO_INIT;
}

static void request(Imu * const me, uint8_t op)
{
    I2cReqEvt * const r = Q_NEW(I2cReqEvt, I2C_REQ_SIG);
    r->reply_to = &me->super;
    r->op = op;
    r->req_us = board_micros();
    QACTIVE_POST(me->bus, &r->super, &me->super);
    if (!is_probe(op)) {
        me->outstanding++;
    }
}

/* Waits for the start-up (self-test, sensors_init) to finish: until then the
 * bus belongs to it. */
static QState Imu_starting(Imu * const me, QEvt const * const e)
{
    switch (e->sig) {
    case IMU_START_SIG: {
        /* one-shot, re-armed in its handler: no probes pile up in the queue
         * while the camera holds the scheduler (docs/qp-design.md) */
        QTimeEvt_armX(&me->retry, board_ms_to_ticks(IMU_RETRY_MS), 0U);
        request(me, I2C_BUS_ACC_INIT);
        request(me, I2C_BUS_GYRO_INIT);
        return Q_TRAN(&Imu_running);
    }
    default:
        return Q_SUPER(&QHsm_top);
    }
}

/* Periods since the boundary *due that are already gone; -1 if *due is still
 * ahead. Moves *due to the first boundary after now. */
static int32_t grid(uint32_t *due, uint32_t period, uint32_t now)
{
    if ((int32_t)(now - *due) < 0) {
        return -1;
    }
    const uint32_t late = (now - *due) / period;
    *due += (late + 1U) * period;
    return (int32_t)late;
}

static void start_period(Imu * const me, imu_kind_t kind, int32_t late, imu_device_t *dev,
                         uint8_t op)
{
    if (late < 0) {
        return;
    }
    me->meter->started(me->meter->ctx, kind, me->start_us, (uint32_t)late, dev->ok);
    if (dev->ok) {
        request(me, op);
    }
}

/* A reading of this period goes into the event that is published at its end. */
static void keep(Imu * const me, imu_kind_t kind, const vec3_t *v)
{
    switch (kind) {
    case IMU_ACCEL:
        me->out.accel_mg = *v;
        me->out.have |= IMU_HAS_ACCEL;
        break;
    case IMU_GYRO:
        me->out.rate_mdps = *v;
        me->out.have |= IMU_HAS_GYRO;
        break;
    case IMU_MAG:
        me->out.mag_mgauss = *v;
        me->out.have |= IMU_HAS_MAG;
        break;
    default:
        break;
    }
}

/* The reads of the period are back: whatever is new goes to the subscribers. */
static void publish_sample(Imu * const me)
{
    if (me->out.have == 0U) {
        return;
    }
    ImuSampleEvt * const e = Q_NEW(ImuSampleEvt, IMU_SAMPLE_SIG);
    e->t_us = me->start_us;
    e->accel_mg = me->out.accel_mg;
    e->rate_mdps = me->out.rate_mdps;
    e->mag_mgauss = me->out.mag_mgauss;
    e->have = me->out.have;
    me->out.have = 0U;
    QACTIVE_PUBLISH(&e->super, &me->super);
}

static void publish_sensor(Imu * const me, QSignal sig, uint8_t addr7)
{
    Q_UNUSED_PAR(me); /* the sender matters only with the Q_SPY trace */
    SensorEvt * const e = Q_NEW(SensorEvt, sig);
    e->t_us = board_micros();
    e->addr7 = addr7;
    QACTIVE_PUBLISH(&e->super, &me->super);
}

/* One RTC step per 10 ms: the next boundary, then the reads of this period. */
static void on_tick(Imu * const me)
{
    me->start_us = board_micros();
    const uint32_t now = board_ticks();
    const int32_t late = grid(&me->due, me->period, now);
    QTimeEvt_armX(&me->tick, me->due - now, 0U);
    if (late < 0) {
        return; /* early: cannot happen with the one-shot on the grid */
    }
    if (me->outstanding != 0U) {
        /* The reads of the last period are not back: this period is lost too. */
        me->meter->started(me->meter->ctx, IMU_ACCEL, me->start_us, (uint32_t)late + 1U, false);
        me->meter->started(me->meter->ctx, IMU_GYRO, me->start_us, (uint32_t)late + 1U, false);
        return;
    }
    start_period(me, IMU_ACCEL, late, &me->acc, I2C_BUS_ACCEL);
    start_period(me, IMU_GYRO, late, &me->gyro, I2C_BUS_GYRO);
    start_period(me, IMU_MAG, grid(&me->mag_due, me->mag_period, now), &me->acc, I2C_BUS_MAG);
    if (me->outstanding == 0U) {
        publish_sample(me);
    }
}

static imu_device_t *device_of(Imu * const me, uint8_t op)
{
    return (op == I2C_BUS_GYRO || op == I2C_BUS_GYRO_INIT) ? &me->gyro : &me->acc;
}

static void on_init(Imu * const me, imu_device_t *dev, bool ok)
{
    if (ok && !dev->ok) {
        dev->ok = true;
        dev->failures = 0U;
        if (dev->reported) {
            publish_sensor(me, SENSOR_BACK_SIG, dev->addr7);
        }
    }
    dev->reported = true; /* a device missing at boot: no event, as in LR4 */
}

static void on_read(Imu * const me, imu_device_t *dev, bool ok)
{
    if (ok) {
        dev->failures = 0U;
        return;
    }
    if (dev->ok && ++dev->failures >= SENSORS_FAILURES_TO_LOSE) {
        dev->ok = false;
        dev->failures = 0U;
        publish_sensor(me, SENSOR_LOST_SIG, dev->addr7);
    }
}

static const imu_kind_t kind_of[I2C_BUS_OP_COUNT] = {
    [I2C_BUS_ACCEL] = IMU_ACCEL,
    [I2C_BUS_GYRO] = IMU_GYRO,
    [I2C_BUS_MAG] = IMU_MAG,
};

/* A reply of I2cBus, in whatever state it comes back. True if the period has
 * all its reads back. */
static bool on_done(Imu * const me, I2cDoneEvt const * const d)
{
    me->meter->spent(me->meter->ctx, IMU_BUS_WAIT, (uint32_t)(board_micros() - d->req_us));
    imu_device_t * const dev = device_of(me, d->op);
    const bool ok = d->status == BUS_OK;
    if (is_probe(d->op)) {
        on_init(me, dev, ok);
        return false;
    } else {
        on_read(me, dev, ok);
        /* A stale accelerometer sample is no work and no sample, as in LR4. */
        if (ok && (d->op != I2C_BUS_ACCEL || d->fresh)) {
            const imu_kind_t kind = kind_of[d->op];
            me->meter->spent(me->meter->ctx, kind, d->bus_us);
            keep(me, kind, &d->v);
        }
    }
    if (me->outstanding != 0U) {
        me->outstanding--;
    }
    return me->outstanding == 0U;
}

static bool any_ok(Imu const * const me)
{
    return me->acc.ok || me->gyro.ok;
}

#if defined(EXP_AO_STARVE)
/* 9.2, starvation: from 20 s on, 3 s of every 10 s Imu posts itself an event
 * after every step, so its task never blocks; below priority 8 only the
 * idle time is left to the others. */
#include "console.h"
#define STARVE_FROM_MS  20000U
#define STARVE_EVERY_MS 10000U
#define STARVE_FOR_MS   3000U

static bool spinning;

static bool starving_now(void)
{
    const uint64_t ms = board_micros() / 1000U;
    return ms >= STARVE_FROM_MS && (ms - STARVE_FROM_MS) % STARVE_EVERY_MS < STARVE_FOR_MS;
}

static void spin(Imu * const me)
{
    static QEvt const ev = QEVT_INITIALIZER(IMU_SPIN_SIG);
    QACTIVE_POST(&me->super, &ev, &me->super);
}
#endif

static QState Imu_active(Imu * const me, QEvt const * const e)
{
    switch (e->sig) {
    case Q_ENTRY_SIG: {
        const uint32_t now = board_ticks();
        me->due = now + me->period;
        me->mag_due = me->due;
        QTimeEvt_armX(&me->tick, me->period, 0U);
        return Q_HANDLED();
    }
    case Q_EXIT_SIG:
        (void)QTimeEvt_disarm(&me->tick);
        return Q_HANDLED();
    case IMU_TICK_SIG:
        on_tick(me);
#if defined(EXP_AO_STARVE)
        if (!spinning && starving_now()) {
            spinning = true;
            console_print("EXP,ao_starve,spin=on");
            spin(me);
        }
#endif
        return Q_HANDLED();
#if defined(EXP_AO_STARVE)
    case IMU_SPIN_SIG:
        if (starving_now()) {
            spin(me);
        } else {
            spinning = false;
            console_print("EXP,ao_starve,spin=off");
        }
        return Q_HANDLED();
#endif
    case IMU_RETRY_SIG:
        QTimeEvt_armX(&me->retry, board_ms_to_ticks(IMU_RETRY_MS), 0U);
        if (!me->acc.ok) {
            request(me, I2C_BUS_ACC_INIT);
        }
        if (!me->gyro.ok) {
            request(me, I2C_BUS_GYRO_INIT);
        }
        return Q_HANDLED();
    default:
        return Q_SUPER(&QHsm_top);
    }
}

static QState Imu_running(Imu * const me, QEvt const * const e)
{
    switch (e->sig) {
    case I2C_DONE_SIG: {
        const bool cycle = on_done(me, Q_EVT_CAST(I2cDoneEvt));
        if (cycle) {
            publish_sample(me);
        }
        if (me->outstanding == 0U && !any_ok(me)) {
            return Q_TRAN(&Imu_lost);
        }
        return Q_HANDLED();
    }
    default:
        return Q_SUPER(&Imu_active);
    }
}

/* Neither device reads: the periods go on without reads (TICK in active), the
 * probes run once a second until one device answers. */
static QState Imu_lost(Imu * const me, QEvt const * const e)
{
    switch (e->sig) {
    case I2C_DONE_SIG:
        if (on_done(me, Q_EVT_CAST(I2cDoneEvt))) {
            publish_sample(me);
        }
        if (any_ok(me)) {
            return Q_TRAN(&Imu_running);
        }
        return Q_HANDLED();
    default:
        return Q_SUPER(&Imu_active);
    }
}
