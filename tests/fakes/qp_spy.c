#include "qp_spy.h"

#include <string.h>

#include "qp_harness.h"

qp_spy_t qp_spy;

static QActive spy;

static QState Spy_initial(QActive * const me, void const * const par);
static QState Spy_running(QActive * const me, QEvt const * const e);

static QState Spy_initial(QActive * const me, void const * const par)
{
    Q_UNUSED_PAR(par);
    QActive_subscribe(me, IMU_SAMPLE_SIG);
    QActive_subscribe(me, ENV_SAMPLE_SIG);
    QActive_subscribe(me, LIGHT_SAMPLE_SIG);
    QActive_subscribe(me, SENSOR_LOST_SIG);
    QActive_subscribe(me, SENSOR_BACK_SIG);
    QActive_subscribe(me, INCIDENT_SIG);
    return Q_TRAN(&Spy_running);
}

static QState Spy_running(QActive * const me, QEvt const * const e)
{
    switch (e->sig) {
    case IMU_SAMPLE_SIG: {
        const ImuSampleEvt *s = Q_EVT_CAST(ImuSampleEvt);
        qp_spy.imu++;
        qp_spy.accel += (s->have & IMU_HAS_ACCEL) != 0U;
        qp_spy.gyro += (s->have & IMU_HAS_GYRO) != 0U;
        qp_spy.mag += (s->have & IMU_HAS_MAG) != 0U;
        qp_spy.last_imu = *s;
        return Q_HANDLED();
    }
    case ENV_SAMPLE_SIG:
        qp_spy.env++;
        qp_spy.last_env = *Q_EVT_CAST(EnvSampleEvt);
        return Q_HANDLED();
    case LIGHT_SAMPLE_SIG:
        qp_spy.light++;
        qp_spy.last_light = *Q_EVT_CAST(LightSampleEvt);
        return Q_HANDLED();
    case INCIDENT_SIG:
        qp_spy.incidents++;
        qp_spy.last_incident = *Q_EVT_CAST(IncidentEvt);
        return Q_HANDLED();
    case SENSOR_LOST_SIG:
        qp_spy.lost++;
        qp_spy.last_sensor = *Q_EVT_CAST(SensorEvt);
        return Q_HANDLED();
    case SENSOR_BACK_SIG:
        qp_spy.back++;
        qp_spy.last_sensor = *Q_EVT_CAST(SensorEvt);
        return Q_HANDLED();
    default:
        return Q_SUPER(&QHsm_top);
    }
}

void qp_spy_start(uint8_t prio)
{
    memset(&qp_spy, 0, sizeof qp_spy);
    QActive_ctor(&spy, Q_STATE_CAST(&Spy_initial));
    qp_harness_start(&spy, prio, 32U);
}
