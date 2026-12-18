/*
 * A subscriber for the tests of the active objects that publish (LR5): records
 * what Imu, Env and the camera publish, as the Controller would receive it.
 */
#ifndef QP_SPY_H
#define QP_SPY_H

#include <stdint.h>

#include "signals.h"

typedef struct {
    uint32_t imu, env, light, lost, back, incidents; /* events seen, by signal */
    uint32_t accel, gyro, mag;            /* readings in the IMU_SAMPLEs */
    ImuSampleEvt last_imu;
    EnvSampleEvt last_env;
    SensorEvt last_sensor;
    LightSampleEvt last_light;
    IncidentEvt last_incident;
} qp_spy_t;

extern qp_spy_t qp_spy;

/* Clears the record and starts the spy AO at prio (below the AOs under test). */
void qp_spy_start(uint8_t prio);

#endif /* QP_SPY_H */
